# ESP32-S3 WLAN Sentinel

> 低成本（BOM ~¥82）、端云协同的 **2.4GHz WLAN 故障智能诊断与覆盖优化系统**  
> **ESP32-S3 (ESP-IDF v5.5.4 + FreeRTOS)** · **MQTT / Serial 双通道** · **Streamlit + Plotly 可视化** · **DeepSeek AI 结构化诊断**

![ESP-IDF](https://img.shields.io/badge/ESP--IDF-v5.5.4-blue)
![MCU](https://img.shields.io/badge/MCU-ESP32--S3%20(2.4GHz)-0ea5e9)
![Python](https://img.shields.io/badge/Python-3.11%2B-3776ab)
![License](https://img.shields.io/badge/License-MIT-green)

<!-- 补充 docs/demo.gif 后取消注释，可极大提升 README 首屏效果：
![Demo](docs/demo.gif)
-->

---

## 核心亮点

- **真硬件端到端闭环**：`C / ESP-IDF` 端侧固件 → `MQTT (QoS 1)` / 串口双通道（实测端到端延迟 `<3s`）→ `Streamlit + Plotly` 实时运维看板 → `DeepSeek API` 四段式结构化诊断。
- **有物理依据的边缘诊断引擎**：`wifi_scanner.c`（~900 行）在端侧完成 3 轮主动扫描、基于 BSSID 的 RSSI 均值聚合（最多 64 AP）、**0–100 拥挤度评分**，并结合 IEEE 802.11 CCA 物理特性实现 **BFS 同频干扰聚类**（RSSI 差 `<10dB`）。
- **Ping 闭环连通性验证**：离线模式下每 3 轮自动保存原 WiFi 配置 → 连接最强目标 AP → 发送 4×ICMP Echo Request 统计丢包率与 RTT → 自动恢复原连接。
- **工程级容错与降级**：
  - `SHT30`（I²C + CRC-8 校验）异常自动降级为无传感器模式，不阻塞主循环；
  - `WiFi / MQTT` 连接失败或超时自动转离线本地诊断；
  - `ai_diagnosis.py` 无 API Key 或请求失败时自动切换 `DemoDiagnosisEngine`，确保完整演示体验。
- **极低部署成本**：单节点硬件 BOM 约 **¥82**，不绑定特定品牌 AP。

---

## 系统架构

```text
┌───────────────────────────────────┐        MQTT (QoS 1) / USB Serial        ┌──────────────────────────────┐
│  ESP32-S3 Edge Node (~¥82 BOM)    │ ──────────────────────────────────────► │  Cloud / Local Workbench     │
│                                   │                                         │                              │
│  • 3-Round Active Scan (2.4GHz)   │ ◄────────────────────────────────────── │  • tools/dashboard.py        │
│  • BSSID RSSI Avg + 0-100 Score   │        wlan-monitor/cmd (scan/page)     │    Streamlit + Plotly UI     │
│  • BFS Co-Channel Clustering      │                                         │    One-click Offline Demo    │
│  • 4-Rule Diag + Ping Verify      │                                         │                              │
│  • SHT30 (I2C/CRC-8)              │                                         │  • tools/ai_diagnosis.py     │
│  • GC9A01 LCD (60MHz SPI DMA)     │                                         │    DeepSeek Chat API / Demo  │
│  • 3x Keys (1ms FreeRTOS Timer)   │                                         │    4-Section Markdown Parser │
└───────────────────────────────────┘                                         └──────────────────────────────┘
```

> **射频硬件说明**：ESP32-S3 射频硬件**仅支持 2.4GHz（802.11 b/g/n，CH1–CH13）**。代码中信道统计数组长度预留至 166，用于未来平滑迁移至支持 2.4GHz/5GHz 双频的 **ESP32-C5**。

---

## 30 秒无硬件体验（推荐）

无需购买开发板、无需配置 API Key，即可完整体验可视化看板与结构化诊断报告：

```bash
git clone https://github.com/txvlog9178-sketch/esp32-s3-wlan-sentinel.git
cd esp32-s3-wlan-sentinel
pip install -r tools/requirements.txt
streamlit run tools/dashboard.py
```

浏览器打开后，点击左侧边栏 **「🧪 加载演示数据（无硬件体验）」**，即可查看：
- 3 轮真实结构脱敏扫描数据（含 2.4GHz CH1/CH6/CH11 拥挤度演进）
- 5 个核心 KPI、AP 信号排序表、信道拥挤度热力图与 RSSI 趋势折线图
- **「🔮 AI 智能诊断」** 自动生成问题总结 / 根因分析 / 优化建议 / 优先级表格

---

## 硬件清单（BOM 约 ¥82）

| 组件 | 型号 / 规格 | 接口 | 默认引脚 | 参考单价 |
|------|-------------|------|----------|----------|
| 主控 | ESP32-S3-DevKitC-1 (Xtensa LX7 双核 240MHz) | — | — | ~¥40 |
| 显示屏 | GC9A01 240×240 / 240×320 SPI TFT LCD | SPI2 (60MHz DMA) | MOSI=11, SCLK=12, MISO=13, CS=48, DC=47, RST=21, BLK=40 | ~¥18 |
| 温湿度 | SHT30（CRC-8 校验） | I²C (`0x44`) | SDA=4, SCL=5 | ~¥8 |
| 按键 | 3× 轻触开关（1ms 定时器消抖） | GPIO | K1=38, K2=36, K3=35 | ~¥1 |
| 线材/底板 | 面包板 + 杜邦线 + USB 数据线 | — | — | ~¥15 |

---

## 固件编译与烧录（ESP-IDF v5.5.4）

### 1. 配置本地密钥（必须，严禁提交真实密码）

```bash
cp main/secrets.example.h main/secrets.h
```

编辑 `main/secrets.h` 填入你的 WiFi SSID、密码和 MQTT Broker（`main/secrets.h` 已加入 `.gitignore`）。

### 2. 编译与烧录

```bash
idf.py set-target esp32s3
idf.py build
idf.py -p COM5 flash -b 115200 monitor
```

### 3. 可选：启用 DeepSeek 在线诊断

```bash
cp tools/ai_config.example.json tools/ai_config.json
# 或者仅使用环境变量（更安全）：
export DEEPSEEK_API_KEY="your-api-key"
```

---

## MQTT 主题与远程控制

> ⚠️ **安全提醒**：默认 `mqtt://broker-cn.emqx.io:1883` 为公共测试 Broker（明文通信，仅供开发联调）。生产环境请替换为私有 Broker 并启用 TLS 与鉴权。

| 主题 | 方向 | 说明 |
|------|------|------|
| `wlan-monitor/report` | 设备 → 云端 | 每轮扫描与规则诊断完整 JSON（QoS 1） |
| `wlan-monitor/status` | 设备 → 云端 | 上下线状态通知 |
| `wlan-monitor/cmd` | 云端 → 设备 | 支持 `scan` / `sleep` / `page:0` / `page:1` / `page:2` |

---

## 诊断算法规则

| 维度 | 触发条件 |
|------|----------|
| **弱覆盖 (`DIAG_WEAK_COVERAGE`)** | 目标 AP 中 RSSI `< -70dBm` 占比 > 2/3（警告）/ > 1/3（关注） |
| **信道拥挤 (`DIAG_CHANNEL_CONGESTION`)** | 单信道目标 AP ≥ 6 个（警告）/ ≥ 4 个（关注） |
| **同频干扰 (`DIAG_COCHANNEL_INTERFERENCE`)** | 同信道 AP 基于 RSSI 差 `< 10dB` 进行 **BFS 聚类**（参照 802.11 CCA 物理特性） |
| **负载不均 (`DIAG_IMBALANCE`)** | 活跃信道中目标 AP 数 `max - min >= 3` |

---

## 项目结构

```text
esp32-s3-wlan-sentinel/
├── CMakeLists.txt
├── partitions.csv
├── sdkconfig.defaults
├── main/                       # ESP-IDF v5.5.4 C 固件
│   ├── main.c                  # 主诊断循环、Ping 闭环调度、MQTT 指令处理
│   ├── wifi_scanner.{h,c}      # 多轮扫描、信道分析、BFS 聚类与四维规则引擎
│   ├── mqtt_handler.{h,c}      # WiFi STA + MQTT 客户端与离线降级
│   ├── secrets.example.h       # 本地密钥模板（复制为 secrets.h，已 gitignore）
│   ├── lcd.{h,c} / spi.{h,c}   # GC9A01 SPI DMA 显示驱动与三页面渲染
│   ├── sht3x.{h,c} / i2c_init.{h,c}
│   └── key.{h,c} / led.{h,c}
├── tools/                      # Python 看板与 AI 诊断引擎
│   ├── dashboard.py            # Streamlit + Plotly 可视化看板（支持无硬件演示数据）
│   ├── ai_diagnosis.py         # 解耦的 DeepSeek / Demo 诊断引擎
│   ├── mqtt_subscriber.py      # 命令行 MQTT 订阅工具
│   ├── ai_config.example.json
│   └── requirements.txt
├── data/sample_scan.json       # 脱敏 3 轮演示扫描数据
├── tests/test_ai_diagnosis.py  # pytest 单元测试
├── docs/                       # 硬件图片、原理图与 GIF（见 docs/README.md）
├── .github/workflows/ci.yml    # GitHub Actions 语法检查与单元测试
└── LICENSE                     # MIT
```

---

## 单元测试

```bash
pip install requests pytest
pytest -v
```

---

## 已知限制与演进计划（Roadmap）

- [ ] **事件循环重构**：将 `wifi_disconnect_handler` 中的 `vTaskDelay` 迁移为 `esp_timer` / 任务通知，避免阻塞 `sys_evt` 系统事件循环任务。
- [ ] **看板刷新与持久化**：将 `dashboard.py` 的 `time.sleep(3) + st.rerun()` 升级为 `@st.fragment`，并接入 SQLite 时序存储支持历史回溯。
- [ ] **远程复测闭环**：打通 `wlan-monitor/cmd` 下发定向 AP Ping 验证并回传结果。
- [ ] **双频支持**：迁移至 **ESP32-C5** 解锁真实 2.4GHz / 5GHz 双频扫描分析。
- [ ] **视觉素材**：补齐高清原理图/PCB、实物照与 15 秒实操 GIF（见 `docs/README.md`）。

---

## License

[MIT License](LICENSE)
