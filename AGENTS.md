# ChemStation AI — Workspace Agent & Token Guide

## 1. Project Core & Hard Invariants
- **System**: USV Buoy (`ESP32-S3`) + Ground Station (`ESP32` + TFT) + ESP32-CAM (`TinyML`) + Python GCS/Cloud DB/AI/Sheets Bridge + Three.js 3D/LiDAR Maps + Firebase PWA.
- **Data Integrity Rule**: NEVER fabricate or default missing sensor values (must show `CHUA CAM` / `THIEU` / `0`, never fake `7.0 pH`, `28 °C`, or mock GPS).
- **LoRa / OTA Safety**: Keep LoRa Ra-02 packets `< 250 B` with keyed CRC-8; preserve `min_spiffs.csv` dual-slot OTA (`0xE9` + MD5) and Demo/Live isolation in 3D/web dashboards.

## 2. Large-File Token Guardrails (Mandatory)
| File | Size | Read Rule |
|---|---|---|
| `src/ground_station/main.cpp` | ~176 KB | Search symbol first; `read_file` <= 150 lines only |
| `src/usv_buoy/main.cpp` | ~148 KB | Search symbol first; `read_file` <= 150 lines only |
| `src/ground_station/web_3d_map.h` | ~127 KB | Search target block; never dump full header |
| `*.html` (`index.html`, `water_map_3d.html`, `test_3d.html`, `public/*.html`) | 119–132 KB | Locate `<script>`/`<style>` lines first; read <= 150 lines |

## 3. Domain -> Subagent -> Skill -> Verification Matrix
| Domain | Primary Subagent (Model) | Workspace Skills (`.agents/skills/`) | Mandatory Verification |
|---|---|---|---|
| ESP32 Firmware & Hardware | `firmware-iot-specialist` (`inherit`) | `cpp-pro`, `c-pro`, `firmware-analyst` | `pio run -e esp32-s3-devkitc-1` / `esp32dev_gcs` / `esp32cam` |
| Python GCS, Cloud DB, AI & Sheets | `python-cloud-specialist` (`flash`) | `python-pro`, `google-sheets-automation`, `xlsx-official` | `python -m py_compile <file>` / `pytest tests/test_all_suite.py` |
| 3D WebGL, LiDAR, Dashboards & PWA | `ui-3d-specialist` (`flash`) | `threejs-skills`, `3d-web-experience`, `frontend-design`, `progressive-web-app`, `firebase` | JS syntax check (`node --check`) |
| Architecture & Security | `system-architect` / `security-auditor` (`inherit`) | Global core (`architecture-patterns`, `security-audit`) | Spec & threat review |
| QA, Diff Review & Debug | `test-engineer` / `code-reviewer` (`flash`), `debugger` (`inherit`) | Global core (`systematic-debugging`, `verification-before-completion`) | Re-run exact failing/target checks |

## 4. On-Demand Skill Archive Loader
Keep `.agents\skills\` locked to the 12 active project skills. To search or temporarily load any skill from the 1,867-skill cold archive without bloating prompts:
```powershell
powershell -ExecutionPolicy Bypass -File tools\setup_agent_skills.ps1 -Status
powershell -ExecutionPolicy Bypass -File tools\setup_agent_skills.ps1 -Search "<keyword>"
powershell -ExecutionPolicy Bypass -File tools\setup_agent_skills.ps1 -Add "<skill-name>"
```
