"""AI 诊断模块与离线演示数据单元测试（无硬件、无 API Key 可直接运行）。"""

import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))

from tools.ai_diagnosis import (
    AIConfig,
    DemoDiagnosisEngine,
    build_user_prompt,
    create_engine,
    parse_structured_response,
)


def _load_sample_rounds():
    sample_path = ROOT / "data" / "sample_scan.json"
    assert sample_path.exists(), "缺少 data/sample_scan.json"
    data = json.loads(sample_path.read_text(encoding="utf-8"))
    assert isinstance(data, list) and len(data) >= 1
    return data


def test_sample_scan_schema():
    rounds = _load_sample_rounds()
    for item in rounds:
        assert "total_ap" in item
        assert "campus_ap" in item
        assert "aps" in item and isinstance(item["aps"], list)
        assert "channels" in item and isinstance(item["channels"], list)
        assert "diagnosis" in item and isinstance(item["diagnosis"], list)


def test_ai_config_forces_demo_without_key(monkeypatch, tmp_path):
    monkeypatch.delenv("DEEPSEEK_API_KEY", raising=False)
    monkeypatch.delenv("DOUBAO_API_KEY", raising=False)
    cfg = AIConfig(config_dir=str(tmp_path))
    assert cfg.enabled is False

    engine = create_engine(config_dir=str(tmp_path))
    assert isinstance(engine, DemoDiagnosisEngine)


def test_build_user_prompt_includes_scan_context():
    latest = _load_sample_rounds()[-1]
    prompt = build_user_prompt(latest)
    assert "Campus-Teach-A1" in prompt
    assert "CH6" in prompt or "信道" in prompt
    assert "84" in prompt


def test_demo_diagnosis_engine_structured_output(monkeypatch, tmp_path):
    monkeypatch.delenv("DEEPSEEK_API_KEY", raising=False)
    monkeypatch.delenv("DOUBAO_API_KEY", raising=False)
    latest = _load_sample_rounds()[-1]
    engine = create_engine(config_dir=str(tmp_path))
    res = engine.diagnose(latest, scan_round=3)

    assert res.success is True
    assert res.scan_round == 3
    assert res.model_used.startswith("Demo/")
    assert res.structured["summary"]
    assert len(res.structured["root_causes"]) >= 1
    assert len(res.structured["suggestions"]) >= 1
    assert "|" in res.structured["priority_table"]


def test_parse_structured_response():
    raw = (
        "## 问题总结\n信道 6 拥挤度较高。\n\n"
        "## 根因分析\n1. AP 部署密度过高\n2. 同频干扰显著\n\n"
        "## 优化建议\n1. 迁移 2 个 AP 至 CH11\n2. 定期复测覆盖\n\n"
        "## 优先级排序\n| 优先级 | 问题 |\n|--------|------|\n| 高 | CH6 拥挤 |\n"
    )
    parsed = parse_structured_response(raw)
    assert "信道 6 拥挤度较高" in parsed["summary"]
    assert len(parsed["root_causes"]) == 2
    assert len(parsed["suggestions"]) == 2
    assert "CH6 拥挤" in parsed["priority_table"]
