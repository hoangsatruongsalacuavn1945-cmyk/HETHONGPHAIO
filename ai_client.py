#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
ChemStation AI Multi-Model Client (0-Token Local & Free Cloud)
Hỗ trợ chuyển đổi linh hoạt:
1. Local 0-Token (Ollama): qwen2.5-coder:1.5b, deepseek-r1:1.5b (Offline 100%, 0 đồng)
2. Free Cloud (OpenRouter): google/gemma-4-31b-it:free, nvidia/nemotron-3-nano-omni-30b-a3b-reasoning:free, cohere/north-mini-code:free
3. An toàn tuyệt đối: Không lưu cứng API Key bí mật trong mã nguồn (Tuân thủ CWE-798).
"""

import json
import math
import os
import sys
import urllib.error
import urllib.parse
import urllib.request

if sys.platform == "win32":
    try:
        sys.stdout.reconfigure(encoding="utf-8")
        sys.stderr.reconfigure(encoding="utf-8")
    except Exception:
        pass

# Cấu hình OpenRouter & Ollama (Đọc động an toàn từ biến môi trường)
OLLAMA_URL = os.environ.get("OLLAMA_URL", "http://127.0.0.1:11434/api/generate")
OPENROUTER_URL = "https://openrouter.ai/api/v1/chat/completions"
OPENROUTER_API_KEY = os.environ.get("OPENROUTER_API_KEY", "")


def _get_ollama_url() -> str:
    return os.environ.get("OLLAMA_URL", OLLAMA_URL).strip() or "http://127.0.0.1:11434/api/generate"


def _get_openrouter_key() -> str:
    return os.environ.get("OPENROUTER_API_KEY", OPENROUTER_API_KEY).strip()


# Danh sách model miễn phí chất lượng cao nhất hiện tại trên OpenRouter
FREE_MODELS = {
    "gemma-4-31b": "google/gemma-4-31b-it:free",
    "gemma-31b": "google/gemma-4-31b-it:free",
    "gemma-9b": "google/gemma-2-9b-it:free",
    "nemotron-30b": "nvidia/nemotron-3-nano-30b-a3b:free",
    "llama-70b": "meta-llama/llama-3.3-70b-instruct:free",
    "deepseek-r1": "deepseek/deepseek-r1:free",
    "qwen-coder": "qwen/qwen-2.5-coder-32b-instruct:free",
    "mistral-7b": "mistralai/mistral-7b-instruct:free"
}


def _find_installed_ollama_model():
    """Tìm mô hình Ollama đầu tiên đang có sẵn trên máy nếu model mặc định chưa tải."""
    try:
        parts = urllib.parse.urlsplit(_get_ollama_url())
        base_path = parts.path.rsplit("/api/", 1)[0] if "/api/" in parts.path else parts.path.rstrip("/")
        tags_url = urllib.parse.urlunsplit((parts.scheme, parts.netloc, f"{base_path}/api/tags", "", ""))
        with urllib.request.urlopen(tags_url, timeout=4) as resp:
            info = json.loads(resp.read().decode("utf-8"))
            models = info.get("models") or []
            if models:
                return models[0].get("name")
    except Exception:
        pass
    return None


def chat_local(prompt: str, model: str = "qwen2.5-coder:1.5b") -> str:
    """Gọi mô hình AI Local qua Ollama (Hoàn toàn 0 token, miễn phí 100%)."""
    ollama_url = _get_ollama_url()

    def _invoke(target_model: str) -> str:
        payload = {
            "model": target_model,
            "prompt": prompt,
            "stream": False
        }
        req = urllib.request.Request(
            ollama_url,
            data=json.dumps(payload).encode("utf-8"),
            headers={"Content-Type": "application/json"}
        )
        with urllib.request.urlopen(req, timeout=20) as resp:
            data = json.loads(resp.read().decode("utf-8"))
            return (data.get("response") or "").strip()

    try:
        return _invoke(model)
    except urllib.error.HTTPError as he:
        if he.code == 404:
            alt_model = _find_installed_ollama_model()
            if alt_model and alt_model != model:
                try:
                    return _invoke(alt_model)
                except Exception as e2:
                    return f"[Lỗi Local Ollama]: {e2}. Hãy đảm bảo Ollama đang chạy tại {ollama_url}."
        return f"[Lỗi Local Ollama]: {he}. Hãy đảm bảo Ollama đang chạy tại {ollama_url}."
    except Exception as e:
        return f"[Lỗi Local Ollama]: {e}. Hãy đảm bảo Ollama đang chạy tại {ollama_url}."


def chat_openrouter(prompt: str, model: str = "google/gemma-4-31b-it:free", api_key: str = None) -> str:
    """Gọi mô hình AI đám mây miễn phí qua OpenRouter Free Tier."""
    key = (api_key if api_key is not None else _get_openrouter_key()).strip()
    if not key:
        return "[Lỗi OpenRouter]: Chưa cấu hình OPENROUTER_API_KEY. Vui lòng thiết lập biến môi trường hoặc dùng Local Ollama."
    payload = {
        "model": model,
        "messages": [{"role": "user", "content": prompt}]
    }
    req = urllib.request.Request(
        OPENROUTER_URL,
        data=json.dumps(payload).encode("utf-8"),
        headers={
            "Authorization": f"Bearer {key}",
            "HTTP-Referer": "http://localhost:8080",
            "X-Title": "ChemStation AI",
            "Content-Type": "application/json"
        }
    )
    try:
        with urllib.request.urlopen(req, timeout=25) as resp:
            data = json.loads(resp.read().decode("utf-8"))
            choices = data.get("choices") or []
            msg = choices[0].get("message") if choices and isinstance(choices[0], dict) else {}
            if not isinstance(msg, dict):
                msg = {}
            content = (msg.get("content") or "").strip()
            if not content:
                return "[Lỗi OpenRouter]: Phản hồi rỗng từ mô hình."
            return content
    except Exception as e:
        return f"[Lỗi OpenRouter]: {e}"


def ask_ai(prompt: str, mode: str = "auto", model_alias: str = "gemma-4-31b") -> str:
    """Chuyển đổi thông minh theo mode ('cloud', 'local', hoặc 'auto')."""
    if mode == "cloud":
        target_model = FREE_MODELS.get(model_alias, model_alias)
        return chat_openrouter(prompt, model=target_model)

    if mode == "local":
        local_model = model_alias if (model_alias and model_alias not in FREE_MODELS) else "qwen2.5-coder:1.5b"
        return chat_local(prompt, model=local_model)

    if _get_openrouter_key():
        target_model = FREE_MODELS.get(model_alias, model_alias)
        res = chat_openrouter(prompt, model=target_model)
        if not res.startswith("[Lỗi"):
            return res
        print(f"[Cảnh báo] Cloud gặp lỗi hoặc chưa cấu hình ({res}), tự động chuyển về Local AI (Ollama)...")

    return chat_local(prompt, model="qwen2.5-coder:1.5b")


def analyze_water_data(ph: float, tds: float, ntu: float, temp: float, do_val: float, mode: str = "auto") -> str:
    """Tự động phân tích chất lượng nước phao quan trắc USV theo chuẩn QCVN 08:2023/BTNMT."""
    vals = []
    for raw in (ph, tds, ntu, temp, do_val):
        try:
            f = float(raw)
        except (TypeError, ValueError):
            return "[Lỗi Dữ Liệu]: Chỉ số nước đầu vào không hợp lệ (không phải số hữu hạn)."
        if not math.isfinite(f):
            return "[Lỗi Dữ Liệu]: Chỉ số nước đầu vào chứa NaN/Inf."
        vals.append(f)
    ph_f, tds_f, ntu_f, temp_f, do_f = vals

    prompt = f"""Bạn là chuyên gia thủy văn và môi trường nước. Hãy phân tích các chỉ số nguồn nước sau từ phao quan trắc USV ChemStation:
- Độ pH: {ph_f:.2f}
- Độ đục NTU: {ntu_f:.0f}
- Tổng chất rắn hòa tan TDS: {tds_f:.0f} ppm
- Nhiệt độ nước: {temp_f:.1f} °C
- Oxy hòa tan DO: {do_f:.2f} mg/L

Hãy đưa ra nhận định ngắn gọn:
1. Đánh giá chất lượng nước theo quy chuẩn QCVN 08:2023/BTNMT Việt Nam (nước mặt, nước sinh hoạt, tưới tiêu).
2. Đưa ra 2-3 khuyến nghị tác vụ vận hành phao cụ thể (sục rửa đầu dò, lấy mẫu nước, thu tời về Home)."""
    return ask_ai(prompt, mode=mode, model_alias="gemma-4-31b")

if __name__ == "__main__":
    print("=" * 65)
    print("  CHEMSTATION AI — MULTI-MODEL ZERO-TRUST TEST")
    print("=" * 65)
    print("[*] Đang gửi mẫu nước phân tích thử nghiệm...")
    report = analyze_water_data(ph=6.8, tds=195, ntu=18, temp=28.2, do_val=5.8, mode="auto")
    print("\n[KẾT QUẢ TỪ AI]:\n")
    print(report)
    print("\n" + "=" * 65)
