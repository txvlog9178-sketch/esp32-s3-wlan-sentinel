"""
DeepSeek 大模型 AI 智能诊断模块
=====================
独立模块，不依赖 Streamlit。
用法:
    from tools.ai_diagnosis import create_engine
    engine = create_engine()
    result = engine.diagnose(scan_data, scan_round=1)

默认演示模式（无 API Key），填入 api_config.json 后自动切换在线模式。
"""

import json
import os
import re
import time
from collections import deque
from dataclasses import dataclass, field
from pathlib import Path
from typing import Optional, Union

import requests


# ═══════════════════════════════════════════════════════
#  数据模型
# ═══════════════════════════════════════════════════════

@dataclass
class AIDiagnosisResult:
    """AI 诊断结果（不可变）"""
    success: bool = False
    timestamp: float = 0.0
    scan_round: int = 0
    raw_response: str = ""
    structured: dict = field(default_factory=lambda: {
        "summary": "",
        "root_causes": [],
        "suggestions": [],
        "priority_table": "",
    })
    error: str = ""
    model_used: str = ""
    tokens_used: int = 0


# ═══════════════════════════════════════════════════════
#  配置管理
# ═══════════════════════════════════════════════════════

class AIConfig:
    """AI 诊断配置，加载优先级: 环境变量 > ai_config.json > 默认值"""

    _DEFAULTS = {
        "base_url": "https://api.deepseek.com",
        "model": "deepseek-v4-pro",
        "max_tokens": 2048,
        "temperature": 0.3,
        "timeout": 30,
        "auto_trigger_enabled": False,
        "auto_trigger_interval": 5,
        "max_history_rounds": 3,
    }

    def __init__(self, config_dir: Optional[str] = None):
        self._data = dict(self._DEFAULTS)

        # 1. 从 JSON 文件加载
        if config_dir:
            json_path = Path(config_dir) / "ai_config.json"
        else:
            # 自动定位 tools/ 目录
            json_path = Path(__file__).parent / "ai_config.json"

        if json_path.exists():
            try:
                with open(json_path, "r", encoding="utf-8") as f:
                    file_data = json.load(f)
                for k, v in file_data.items():
                    if not k.startswith("_"):
                        self._data[k] = v
            except (json.JSONDecodeError, IOError) as e:
                print(f"[AI] 配置文件读取失败: {e}，使用默认值")

        # 2. 环境变量覆盖（兼容新旧命名）
        env_key = os.getenv("DEEPSEEK_API_KEY") or os.getenv("DOUBAO_API_KEY")
        if env_key:
            self._data["api_key"] = env_key
            print("[AI] 使用环境变量 API_KEY")

        env_model = os.getenv("DEEPSEEK_MODEL") or os.getenv("DOUBAO_MODEL")
        if env_model:
            self._data["model"] = env_model

        # 3. 安全校验：无 API Key 强制演示模式
        api_key = self._data.get("api_key", "")
        if not api_key or api_key.startswith("your-") or len(api_key) < 10:
            self._data["enabled"] = False

    # ── 属性访问 ──
    @property
    def enabled(self) -> bool:
        return bool(self._data.get("enabled", False))

    @property
    def api_key(self) -> str:
        return self._data.get("api_key", "")

    @property
    def base_url(self) -> str:
        return self._data.get("base_url", self._DEFAULTS["base_url"])

    @property
    def model(self) -> str:
        return self._data.get("model", self._DEFAULTS["model"])

    @property
    def max_tokens(self) -> int:
        return self._data.get("max_tokens", self._DEFAULTS["max_tokens"])

    @property
    def temperature(self) -> float:
        return self._data.get("temperature", self._DEFAULTS["temperature"])

    @property
    def timeout(self) -> int:
        return self._data.get("timeout", self._DEFAULTS["timeout"])

    @property
    def auto_trigger_enabled(self) -> bool:
        return bool(self._data.get("auto_trigger_enabled", False))

    @property
    def auto_trigger_interval(self) -> int:
        return self._data.get("auto_trigger_interval", 5)

    @property
    def max_history_rounds(self) -> int:
        return self._data.get("max_history_rounds", 3)


# ═══════════════════════════════════════════════════════
#  提示词构建
# ═══════════════════════════════════════════════════════

_SYSTEM_PROMPT = """你是一位资深的校园WLAN网络优化专家，精通WiFi射频规划、信道分配、干扰分析和网络运维。
你的任务是分析ESP32-S3采集的WiFi扫描数据，给出专业、可落地的网络优化建议。

## 分析维度
1. **信号覆盖**: 评估校园网AP信号强度分布，识别弱覆盖区域
2. **信道拥挤**: 分析各信道的AP负载和拥挤程度
3. **同频干扰**: 识别同信道AP之间的干扰风险
4. **负载均衡**: 评估AP在各信道的分布是否均匀

## 输出格式（严格遵守）
请按以下 Markdown 结构输出，不要添加额外章节：

## 问题总结
[用2-4句话概括当前网络状态，指出最突出的1-2个问题。如果状态良好，直接说明。]

## 根因分析
1. [根因1，含数据分析]
2. [根因2]
...（至少2条，最多5条）

## 优化建议
1. [优先级: 高/中/低] [具体建议，含可执行的措施和预期效果]
2. [优先级: 高/中/低] [建议]
...（至少3条，含不同优先级）

## 优先级排序
| 优先级 | 问题 | 建议措施 | 预期效果 |
|--------|------|----------|----------|
| 🔴 高 / 🟡 中 / 🟢 低 | ... | ... | ... |

## 注意事项
- 基于实际数据说话，不要编造SSID名称
- 建议必须具体可执行（如"将CH6的3个AP迁移至CH1"）
- 如果数据不足以判断，明确说明需要补充哪些数据
- 关注校园网AP（NCIST/IDP前缀），非校园网AP仅供参考"""


def build_system_prompt() -> str:
    """返回系统提示词"""
    return _SYSTEM_PROMPT


def build_user_prompt(scan_data: dict) -> str:
    """将 ESP32 扫描 JSON 格式化为可读的中文分析文本"""

    total_ap = scan_data.get("total_ap", 0)
    campus_ap = scan_data.get("campus_ap", 0)
    timestamp = scan_data.get("timestamp", 0)
    aps = scan_data.get("aps", [])
    channels = scan_data.get("channels", [])
    diagnosis = scan_data.get("diagnosis", [])

    lines = [
        "## 当前WiFi环境数据",
        "",
        f"- 采集时间戳: {timestamp} ms",
        f"- 总AP数: {total_ap}",
        f"- 校园网AP数 (NCIST/IDP): {campus_ap}",
        "",
    ]

    # ── 校园网 AP 列表 ──
    campus_aps = [ap for ap in aps if ap.get("campus")]
    if campus_aps:
        lines.append("### 校园网 AP 信号")
        lines.append("| SSID | 信道 | RSSI | 信号等级 |")
        lines.append("|------|------|------|----------|")
        for ap in campus_aps[:30]:  # 最多30行
            ssid = ap.get("ssid", "?")[:28]
            ch = ap.get("channel", "?")
            rssi = ap.get("rssi", 0)
            level = ap.get("level", "?")
            lines.append(f"| {ssid} | {ch} | {rssi} dBm | {level} |")
        lines.append("")

        # 弱覆盖统计
        weak_aps = [ap for ap in campus_aps if ap.get("rssi", 0) < -70]
        if weak_aps:
            lines.append(f"⚠️ 弱覆盖AP ({len(weak_aps)}个 RSSI < -70dBm):")
            for ap in weak_aps[:8]:
                lines.append(f"  - {ap.get('ssid', '?')} CH{ap.get('channel','?')} "
                             f"RSSI={ap.get('rssi',0)}dBm")
        lines.append("")

    # ── 信道统计 ──
    if channels:
        lines.append("### 信道拥挤度")
        lines.append("| 信道 | AP数 | 拥挤度 |")
        lines.append("|------|------|--------|")
        for ch in channels[:8]:
            cnum = ch.get("channel", "?")
            cnt = ch.get("ap_count", 0)
            cong = ch.get("congestion", 0)
            icon = "🔴" if cong >= 70 else "🟠" if cong >= 40 else "🟡" if cong >= 20 else "🟢"
            lines.append(f"| {cnum} | {cnt} | {icon} {cong}/100 |")
        lines.append("")

    # ── 规则引擎诊断结果 ──
    if diagnosis:
        lines.append("### 规则引擎初步诊断（供参考）")
        for diag in diagnosis[:8]:
            sev = diag.get("severity", "?")
            typ = diag.get("type", "?")
            msg = diag.get("message", "")
            lines.append(f"- [{sev}] {typ}: {msg}")
        lines.append("")
    else:
        lines.append("### 规则引擎初步诊断")
        lines.append("未检测到明显问题")
        lines.append("")

    lines.append("请基于以上数据，按照指定格式输出你的专业分析。")

    return "\n".join(lines)


# ═══════════════════════════════════════════════════════
#  API 调用
# ═══════════════════════════════════════════════════════

def call_llm_api(messages: list, config: AIConfig) -> AIDiagnosisResult:
    """调用 DeepSeek Chat Completions API"""

    url = f"{config.base_url.rstrip('/')}/chat/completions"
    headers = {
        "Authorization": f"Bearer {config.api_key}",
        "Content-Type": "application/json",
    }
    payload = {
        "model": config.model,
        "messages": messages,
        "max_tokens": config.max_tokens,
        "temperature": config.temperature,
        "stream": False,
    }

    result = AIDiagnosisResult()
    result.timestamp = time.time()

    try:
        resp = requests.post(
            url, json=payload, headers=headers,
            timeout=config.timeout,
        )

        if resp.status_code == 200:
            body = resp.json()
            choices = body.get("choices", [])
            if not choices:
                result.error = "AI 返回空响应"
                return result

            content = choices[0].get("message", {}).get("content", "")
            usage = body.get("usage", {})

            # 兼容不同 API 返回的 usage 字段名
            total_tokens = (
                usage.get("total_tokens", 0)
                or usage.get("totalTokens", 0)
                or (usage.get("prompt_tokens", 0) + usage.get("completion_tokens", 0))
                or (usage.get("input_tokens", 0) + usage.get("output_tokens", 0))
            )

            result.success = True
            result.raw_response = content
            result.model_used = body.get("model", config.model)
            result.tokens_used = total_tokens
            return result

        # ── 错误映射 ──
        error_map = {
            401: "API Key 无效，请检查 tools/ai_config.json 中的 api_key",
            403: "API 访问被拒绝，请检查 DeepSeek API Key 是否有效",
            429: "API 调用频率超限，请等待后重试",
            500: "AI服务内部错误，请稍后重试",
            503: "AI服务暂时不可用，请稍后重试",
        }
        result.error = error_map.get(
            resp.status_code,
            f"AI API 返回错误 HTTP {resp.status_code}: {resp.text[:200]}",
        )
        return result

    except requests.Timeout:
        result.error = f"AI 分析超时 ({config.timeout}秒)，请检查网络后重试"
        return result
    except requests.ConnectionError:
        result.error = "无法连接AI API，请检查网络连接"
        return result
    except Exception as e:
        result.error = f"AI 调用异常: {type(e).__name__}: {e}"
        return result


# ═══════════════════════════════════════════════════════
#  响应解析
# ═══════════════════════════════════════════════════════

def parse_structured_response(raw: str) -> dict:
    """从 AI 回复中提取结构化内容"""

    result: dict = {
        "summary": "",
        "root_causes": [],
        "suggestions": [],
        "priority_table": "",
    }

    # ── 问题总结 ──
    m = re.search(r"##\s*问题总结\s*\n(.*?)(?=\n##\s|\Z)", raw, re.DOTALL)
    if m:
        result["summary"] = m.group(1).strip()

    # ── 根因分析（编号列表） ──
    m = re.search(r"##\s*根因分析\s*\n(.*?)(?=\n##\s|\Z)", raw, re.DOTALL)
    if m:
        items = re.findall(r"\d+\.\s*(.+)", m.group(1))
        result["root_causes"] = [item.strip() for item in items] or [m.group(1).strip()]

    # ── 优化建议（编号列表） ──
    m = re.search(r"##\s*优化建议\s*\n(.*?)(?=\n##\s|\Z)", raw, re.DOTALL)
    if m:
        items = re.findall(r"\d+\.\s*(.+)", m.group(1))
        result["suggestions"] = [item.strip() for item in items] or [m.group(1).strip()]

    # ── 优先级排序（Markdown 表格） ──
    m = re.search(r"##\s*优先级排序\s*\n(.*?)(?=\n##\s|\Z)", raw, re.DOTALL)
    if m:
        result["priority_table"] = m.group(1).strip()

    return result


# ═══════════════════════════════════════════════════════
#  在线诊断引擎
# ═══════════════════════════════════════════════════════

class AIDiagnosisEngine:
    """DeepSeek 在线 AI 诊断引擎"""

    def __init__(self, config: AIConfig):
        self.config = config
        self.history: deque = deque(maxlen=config.max_history_rounds)
        self.diagnosis_count = 0

    def diagnose(self, scan_data: dict, scan_round: int = 0) -> AIDiagnosisResult:
        """执行完整 AI 诊断流水线"""

        # 1. 数据校验
        if not scan_data or scan_data.get("total_ap", 0) == 0:
            return AIDiagnosisResult(
                success=False, error="当前无扫描数据，等待设备上报", scan_round=scan_round)

        # 2. 构建消息
        messages = [
            {"role": "system", "content": build_system_prompt()},
            {"role": "user", "content": build_user_prompt(scan_data)},
        ]

        # 可选：附加上一轮分析作为上下文
        if self.history:
            prev = self.history[-1]
            if prev.success:
                context = (f"[上轮AI分析摘要] 轮次#{prev.scan_round}\n"
                           f"{prev.structured.get('summary', '')[:500]}")
                messages.append({"role": "assistant", "content": context})

        # 3. 调用 API
        result = call_llm_api(messages, self.config)
        result.scan_round = scan_round

        # 4. 解析结构化输出
        if result.success and result.raw_response:
            result.structured = parse_structured_response(result.raw_response)

        # 5. 记录历史
        self.history.append(result)
        self.diagnosis_count += 1

        return result

    def get_history_summary(self) -> str:
        """返回历史分析摘要"""
        if not self.history:
            return "暂无历史分析"
        lines = [f"共 {len(self.history)} 轮分析记录:"]
        for h in self.history:
            status = "✅" if h.success else "❌"
            lines.append(f"  {status} 轮次#{h.scan_round} | "
                         f"模型: {h.model_used or 'N/A'} | "
                         f"Tokens: {h.tokens_used}")
        return "\n".join(lines)


# ═══════════════════════════════════════════════════════
#  演示模式引擎（无 API Key 时使用）
# ═══════════════════════════════════════════════════════

class DemoDiagnosisEngine:
    """演示模式 AI 诊断引擎 — 基于实际扫描数据生成模板分析"""

    def __init__(self, config: AIConfig):
        self.config = config
        self.diagnosis_count = 0

    def diagnose(self, scan_data: dict, scan_round: int = 0) -> AIDiagnosisResult:
        """基于实际数据生成上下文感知的演示分析"""

        if not scan_data or scan_data.get("total_ap", 0) == 0:
            return AIDiagnosisResult(
                success=False, error="当前无扫描数据，等待设备上报", scan_round=scan_round)

        total_ap = scan_data.get("total_ap", 0)
        campus_ap = scan_data.get("campus_ap", 0)
        aps = scan_data.get("aps", [])
        channels = scan_data.get("channels", [])
        diags = scan_data.get("diagnosis", [])

        # ── 提取关键数据 ──
        campus_aps = [ap for ap in aps if ap.get("campus")]
        weak_aps = [ap for ap in campus_aps if ap.get("rssi", 0) < -70]
        worst_ch = max(channels, key=lambda c: c.get("congestion", 0)) if channels else {}
        best_ch = min(channels, key=lambda c: c.get("congestion", 100)) if channels else {}

        # ── 生成演示分析 ──
        now_ts = time.strftime("%Y-%m-%d %H:%M:%S")

        # 问题总结
        if not campus_aps:
            summary = (f"[演示模式] 当前未扫描到校园网(NCIST/IDP)AP，共发现 {total_ap} 个非校园网AP。"
                       f"请确认设备位置是否在校园范围内。")
        elif weak_aps and len(weak_aps) > len(campus_aps) // 3:
            summary = (f"[演示模式] 扫描到 {campus_ap} 个校园网AP，其中 {len(weak_aps)} 个信号较弱(RSSI<-70dBm)。"
                       f"信道 {worst_ch.get('channel','?')} 拥挤度 {worst_ch.get('congestion','?')}/100。"
                       f"建议优先排查弱覆盖区域，优化信道分配。")
        elif worst_ch.get("congestion", 0) >= 70:
            summary = (f"[演示模式] 校园网整体信号尚可，但信道 {worst_ch.get('channel','?')} "
                       f"拥挤度达 {worst_ch.get('congestion','?')}/100，存在性能瓶颈。"
                       f"建议进行信道迁移以缓解同频干扰。")
        else:
            summary = (f"[演示模式] 当前校园网状态良好，{campus_ap} 个AP信号正常，各信道负载均衡。"
                       f"建议持续监控以保持网络质量。")

        # 根因分析
        root_causes = []
        if weak_aps:
            weak_list = ", ".join(
                f"{ap.get('ssid','?')}(RSSI={ap.get('rssi',0)}dBm)" for ap in weak_aps[:5])
            root_causes.append(
                f"弱覆盖: {len(weak_aps)}/{campus_ap} 个校园网AP信号 < -70dBm ({weak_list})，"
                f"可能由于AP间距过大、墙体遮挡或发射功率不足导致")
        if worst_ch.get("congestion", 0) >= 40:
            root_causes.append(
                f"信道拥挤: CH{worst_ch.get('channel','?')} 承载 {worst_ch.get('ap_count',0)} 个AP，"
                f"拥挤度 {worst_ch.get('congestion','?')}/100，同信道竞争加剧碰撞和重传")
        if len(campus_aps) >= 4 and worst_ch.get("ap_count", 0) > best_ch.get("ap_count", 0) + 3:
            root_causes.append(
                f"负载不均: CH{worst_ch.get('channel','?')}({worst_ch.get('ap_count',0)}AP) vs "
                f"CH{best_ch.get('channel','?')}({best_ch.get('ap_count',0)}AP)，"
                f"热门信道承载过多连接，空闲信道资源浪费")
        if not root_causes:
            root_causes.append("当前无明显问题，各信道负载在可接受范围内")
        if len(root_causes) < 2:
            root_causes.append(
                "建议增加监测点位，从多个位置采集数据以获得更全面的覆盖评估")

        # 优化建议
        suggestions = []
        if weak_aps:
            suggestions.append(
                f"[优先级: 高] 排查 {len(weak_aps)} 个弱覆盖AP的实际部署位置，"
                f"检查是否有新增墙体遮挡或AP故障。必要时调整AP位置或增加AP密度。")
        if worst_ch.get("congestion", 0) >= 70:
            suggestions.append(
                f"[优先级: 高] 将信道 {worst_ch.get('channel','?')} 上的部分AP（建议2-3个）"
                f"迁移至较空闲的信道（如CH{best_ch.get('channel','?')}），"
                f"预期可降低拥挤度至40以下，提升吞吐量30%+")
        elif worst_ch.get("congestion", 0) >= 40:
            suggestions.append(
                f"[优先级: 中] 关注信道 {worst_ch.get('channel','?')} 的拥挤趋势，"
                f"当拥挤度超过70时执行信道迁移。可预先规划备用信道方案。")
        suggestions.append(
            "[优先级: 中] 在多栋建筑的出入口和走廊交汇处部署移动监测节点，"
            "收集不同时段、不同位置的信号数据，建立全覆盖热力图。")
        suggestions.append(
            "[优先级: 低] 将WiFi扫描频次从30秒调整为60秒，"
            "减少对正常通信的干扰，同时满足运维监控需求。")
        if len(suggestions) < 4:
            suggestions.append(
                "[优先级: 低] 定期(如每周)生成网络质量报告，"
                "跟踪AP信号劣化趋势，提前预警潜在故障。")

        # 优先级排序表
        wc = worst_ch.get("channel", "?")
        bc = best_ch.get("channel", "?")
        priority_table = (
            "| 优先级 | 问题 | 建议措施 | 预期效果 |\n"
            "|--------|------|----------|----------|\n"
        )
        if weak_aps:
            priority_table += (
                f"| 🔴 高 | {len(weak_aps)}个AP弱覆盖 | 排查AP位置/增加AP | 覆盖盲区消除 |\n")
        if worst_ch.get("congestion", 0) >= 40:
            priority_table += (
                f"| 🔴 高 | CH{wc}拥挤度{worst_ch.get('congestion','?')}/100 | "
                f"迁移AP至CH{bc} | 拥挤度降至40以下 |\n")
        priority_table += (
            "| 🟡 中 | 缺少多点监测数据 | 部署移动监测节点 | 建立全区域覆盖热力图 |\n"
            "| 🟢 低 | 扫描间隔可优化 | 调整为60秒 | 减少通信开销 |\n"
        )

        # ── 组装结果 ──
        raw = (
            f"## 问题总结\n{summary}\n\n"
            "## 根因分析\n" +
            "\n".join(f"{i+1}. {c}" for i, c in enumerate(root_causes)) +
            "\n\n## 优化建议\n" +
            "\n".join(f"{i+1}. {s}" for i, s in enumerate(suggestions)) +
            "\n\n## 优先级排序\n" + priority_table
        )

        result = AIDiagnosisResult(
            success=True,
            timestamp=time.time(),
            scan_round=scan_round,
            raw_response=raw,
            structured={
                "summary": summary,
                "root_causes": root_causes,
                "suggestions": suggestions,
                "priority_table": priority_table,
            },
            model_used=f"Demo/{self.config.model}",
            tokens_used=0,
        )
        self.diagnosis_count += 1
        return result

    @property
    def history(self):
        return deque(maxlen=0)  # Demo模式不存储历史


# ═══════════════════════════════════════════════════════
#  工厂函数
# ═══════════════════════════════════════════════════════

def create_engine(config_dir: Optional[str] = None) -> Union[AIDiagnosisEngine, DemoDiagnosisEngine]:
    """创建 AI 诊断引擎实例（自动选择在线/演示模式）"""
    config = AIConfig(config_dir)

    if config.enabled and config.api_key:
        print(f"[AI] 在线模式: {config.model}")
        return AIDiagnosisEngine(config)
    else:
        print(f"[AI] 演示模式 (配置API Key后自动切换在线模式)")
        return DemoDiagnosisEngine(config)


# ═══════════════════════════════════════════════════════
#  独立测试入口
# ═══════════════════════════════════════════════════════

if __name__ == "__main__":
    # 模拟 ESP32 扫描数据
    mock_data = {
        "total_ap": 35,
        "campus_ap": 10,
        "timestamp": 391574,
        "aps": [
            {"ssid": "NCIST-Teach-01", "rssi": -45, "channel": 1, "level": "优秀", "campus": True},
            {"ssid": "NCIST-Teach-02", "rssi": -52, "channel": 6, "level": "良好", "campus": True},
            {"ssid": "NCIST-Dorm-01", "rssi": -75, "channel": 6, "level": "较弱", "campus": True},
            {"ssid": "NCIST-Dorm-02", "rssi": -78, "channel": 11, "level": "较弱", "campus": True},
            {"ssid": "IDP-Lib-01", "rssi": -55, "channel": 1, "level": "良好", "campus": True},
            {"ssid": "IDP-Lab-01", "rssi": -60, "channel": 6, "level": "一般", "campus": True},
            {"ssid": "NCIST-Office-01", "rssi": -48, "channel": 11, "level": "优秀", "campus": True},
            {"ssid": "CMCC-xxx", "rssi": -82, "channel": 6, "level": "较弱", "campus": False},
            {"ssid": "TP-LINK-5G", "rssi": -70, "channel": 1, "level": "一般", "campus": False},
        ],
        "channels": [
            {"channel": 1, "ap_count": 7, "congestion": 45},
            {"channel": 6, "ap_count": 12, "congestion": 82},
            {"channel": 11, "ap_count": 5, "congestion": 30},
        ],
        "diagnosis": [
            {"type": "弱覆盖", "severity": "关注", "message": "校园网 2/10 个 AP 信号偏弱", "channel": 0},
            {"type": "信道拥挤", "severity": "警告", "message": "信道 6 校园网AP=3 个，持续关注", "channel": 6},
        ],
    }

    print("=" * 60)
    print("  DeepSeek AI 诊断模块 — 独立测试")
    print("=" * 60)
    print()

    # 测试用户提示词
    print("── 用户提示词 ──")
    user_prompt = build_user_prompt(mock_data)
    print(user_prompt[:1200])
    print(f"... 共 {len(user_prompt)} 字符")
    print()

    # 测试演示模式
    print("── 演示模式诊断 ──")
    engine = create_engine()
    result = engine.diagnose(mock_data, scan_round=1)

    print(f"成功: {result.success}")
    print(f"模型: {result.model_used}")
    print(f"错误: {result.error or '无'}")
    print()
    print("问题总结:", result.structured["summary"][:200])
    print()
    print("根因分析:", len(result.structured["root_causes"]), "条")
    for c in result.structured["root_causes"]:
        print(f"  - {c[:100]}")
    print()
    print("优化建议:", len(result.structured["suggestions"]), "条")
    for s in result.structured["suggestions"]:
        print(f"  - {s[:100]}")
    print()
    print("优先级排序:")
    print(result.structured["priority_table"])
    print()
    print("✅ 独立测试完成 — 演示模式正常")
