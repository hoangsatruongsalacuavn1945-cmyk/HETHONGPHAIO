#include "gcs_config.h"
#include "web_3d_map.h"
#include "web_vision_js.h"

const char WEB_DASHBOARD_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="vi">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1,user-scalable=no,viewport-fit=cover">
<title>USV AQUA-TACTICAL v5.0 | Trạm Điều Khiển Trung Tâm</title>
<style>
:root{
  --bg:#020617;--bg-card:rgba(15,23,42,0.88);--border:rgba(0,245,212,0.22);
  --cyan:#00f5d4;--blue:#00bbf9;--green:#06d6a0;--amber:#ffd166;--red:#ff4757;
  --text:#f8fafc;--sub:#94a3b8;--dark:#0b1329;
}
*{box-sizing:border-box;margin:0;padding:0;-webkit-tap-highlight-color:transparent}
body{background:var(--bg);color:var(--text);font-family:system-ui,-apple-system,sans-serif;padding:10px;min-height:100vh;background-image:radial-gradient(ellipse at top,rgba(0,187,249,0.12) 0%,transparent 65%),radial-gradient(circle at bottom right,rgba(6,214,160,0.06) 0%,transparent 55%)}
.hdr{background:linear-gradient(135deg,rgba(10,21,46,0.95),rgba(17,35,71,0.92));border:1px solid var(--border);border-radius:14px;padding:10px 14px;margin-bottom:8px;display:flex;justify-content:space-between;align-items:center;flex-wrap:wrap;gap:8px;box-shadow:0 10px 28px rgba(0,0,0,0.55)}
.hdr-left{display:flex;align-items:center;gap:10px}
.pulse{width:11px;height:11px;border-radius:50%;background:var(--green);box-shadow:0 0 12px var(--green);animation:pulse 1.8s infinite}
@keyframes pulse{0%{opacity:0.4;transform:scale(0.85)}50%{opacity:1;transform:scale(1.25)}100%{opacity:0.4;transform:scale(0.85)}}
.title{font-size:1.05rem;font-weight:900;letter-spacing:1px;background:linear-gradient(90deg,var(--cyan),var(--blue));-webkit-background-clip:text;-webkit-text-fill-color:transparent}
.badges{display:flex;gap:5px;flex-wrap:wrap;align-items:center}
.badge{padding:4px 8px;border-radius:7px;font-size:0.73rem;font-weight:700;font-family:monospace;background:rgba(255,255,255,0.06);border:1px solid rgba(255,255,255,0.14);display:inline-flex;align-items:center;gap:4px}
.badge.green{background:rgba(6,214,160,0.15);color:var(--green);border-color:var(--green)}
.badge.cyan{background:rgba(0,245,212,0.15);color:var(--cyan);border-color:var(--cyan)}
.badge.amber{background:rgba(255,209,102,0.15);color:var(--amber);border-color:var(--amber)}
.badge.red{background:rgba(255,71,87,0.18);color:var(--red);border-color:var(--red)}

.alert-bar{display:none;padding:8px 12px;margin-bottom:8px;border-radius:10px;background:rgba(255,71,87,0.16);border:1px solid var(--red);color:#fecdd3;font-size:0.78rem;font-weight:700;font-family:monospace;justify-content:space-between;align-items:center}
.alert-bar.show{display:flex}
.toast{position:fixed;top:14px;right:14px;z-index:9999;padding:10px 14px;border-radius:10px;background:#0f172a;border:1px solid var(--cyan);color:#fff;font-size:0.8rem;font-weight:700;font-family:monospace;box-shadow:0 12px 30px rgba(0,0,0,0.6);opacity:0;pointer-events:none;transform:translateY(-8px);transition:all 0.2s}
.toast.show{opacity:1;transform:translateY(0)}

.tabs{display:grid;grid-template-columns:repeat(5,1fr);gap:6px;margin-bottom:10px}
@media(max-width:820px){.tabs{grid-template-columns:repeat(2,1fr)}}
.tbl{width:100%;border-collapse:collapse;font-size:0.76rem;font-family:monospace;margin-top:6px}
.tbl th{background:rgba(0,245,212,0.12);color:var(--cyan);padding:7px 6px;text-align:left;border:1px solid rgba(0,245,212,0.22)}
.tbl td{padding:6px;border:1px solid rgba(255,255,255,0.08)}
.tbl tr:hover{background:rgba(255,255,255,0.04)}
.strat-box{margin-top:10px;padding:10px;border-radius:8px;background:rgba(0,187,249,0.08);border:1px solid rgba(0,187,249,0.3);font-size:0.78rem;line-height:1.5}
.tab-btn{padding:9px 6px;border-radius:9px;font-size:0.79rem;font-weight:800;background:rgba(255,255,255,0.04);border:1px solid rgba(255,255,255,0.1);color:var(--sub);cursor:pointer;transition:all 0.18s;text-align:center;user-select:none}
.tab-btn.active{background:linear-gradient(90deg,rgba(0,245,212,0.24),rgba(0,187,249,0.24));border-color:var(--cyan);color:var(--cyan);box-shadow:0 0 18px rgba(0,245,212,0.25)}

.card{background:var(--bg-card);border:1px solid var(--border);border-radius:13px;padding:12px;margin-bottom:10px;box-shadow:0 8px 24px rgba(0,0,0,0.45);backdrop-filter:blur(14px);-webkit-backdrop-filter:blur(14px)}
.card-title{font-size:0.8rem;font-weight:800;color:var(--cyan);text-transform:uppercase;letter-spacing:0.8px;margin-bottom:8px;display:flex;justify-content:space-between;align-items:center;flex-wrap:wrap;gap:6px}
.grid-2{display:grid;grid-template-columns:repeat(auto-fit,minmax(320px,1fr));gap:10px}
.grid-3{display:grid;grid-template-columns:repeat(auto-fit,minmax(220px,1fr));gap:10px}
.grid-4{display:grid;grid-template-columns:repeat(auto-fit,minmax(130px,1fr));gap:8px}

.m-pill{background:rgba(255,255,255,0.03);border:1px solid rgba(255,255,255,0.08);border-radius:9px;padding:8px 10px;transition:border-color 0.2s}
.m-pill:hover{border-color:rgba(0,245,212,0.35)}
.m-lbl{font-size:0.68rem;color:var(--sub);text-transform:uppercase;letter-spacing:0.5px;font-weight:700}
.m-val{font-size:1.38rem;font-weight:900;color:#fff;margin:2px 0;font-family:monospace;letter-spacing:-0.5px}
.m-sub{font-size:0.71rem;color:var(--sub)}

.adc-row{margin-bottom:8px;font-family:monospace;font-size:0.76rem}
.adc-top{display:flex;justify-content:space-between;margin-bottom:3px}
.adc-bg{height:8px;border-radius:99px;background:rgba(255,255,255,0.08);overflow:hidden}
.adc-fill{height:100%;border-radius:99px;background:linear-gradient(90deg,var(--cyan),var(--green));transition:width 0.25s}

.btns{display:grid;gap:6px;margin-top:6px}
button{padding:8px 10px;border-radius:8px;border:1px solid rgba(255,255,255,0.12);background:rgba(255,255,255,0.06);color:#fff;font-weight:800;font-size:0.75rem;cursor:pointer;transition:all 0.14s;user-select:none}
button:hover{filter:brightness(1.18);transform:translateY(-1px)}
button:active{transform:translateY(0)}
.btn-cyan{background:var(--cyan)!important;color:#040714!important;border-color:var(--cyan)!important}
.btn-green{background:var(--green)!important;color:#040714!important;border-color:var(--green)!important}
.btn-blue{background:var(--blue)!important;color:#040714!important;border-color:var(--blue)!important}
.btn-amber{background:var(--amber)!important;color:#040714!important;border-color:var(--amber)!important}
.btn-red{background:var(--red)!important;color:#fff!important;border-color:var(--red)!important}
.btn-act{box-shadow:0 0 12px rgba(6,214,160,0.45);border-color:var(--green)!important}

input,select{width:100%;box-sizing:border-box;margin-top:4px;padding:8px 10px;border-radius:6px;border:1px solid rgba(0,245,212,0.3);background:#070d1e;color:#fff;font-size:0.8rem;font-family:monospace}
canvas{display:block;border-radius:8px}
.tab-content{display:none}
.tab-content.active{display:block}

.hw-grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(160px,1fr));gap:6px;margin-top:6px}
.hw-node{padding:7px 9px;border-radius:7px;font-size:0.74rem;font-family:monospace;display:flex;justify-content:space-between;align-items:center;background:rgba(255,255,255,0.03);border:1px solid rgba(255,255,255,0.08)}
.hw-node.ok{border-color:var(--green);color:var(--green);background:rgba(6,214,160,0.08)}
.hw-node.warn{border-color:var(--amber);color:var(--amber);background:rgba(255,209,102,0.08)}
.hw-node.err{border-color:var(--red);color:var(--red);background:rgba(255,71,87,0.08)}
.gear-btn.act{background:var(--cyan)!important;color:#040714!important;border-color:var(--cyan)!important}
.kv-list{font-family:monospace;font-size:0.76rem;line-height:1.7}
.kv-row{display:flex;justify-content:space-between;border-bottom:1px dashed rgba(255,255,255,0.07);padding:2px 0}
</style>
</head>
<body>

<div id="toast" class="toast">OK</div>

<!-- Header Bar -->
<div class="hdr">
  <div class="hdr-left">
    <div id="pulseDot" class="pulse"></div>
    <div>
      <div class="title">USV AQUA-TACTICAL v5.0</div>
      <div style="font-size:0.72rem;color:var(--sub)" id="header_status">Đang đồng bộ trạm phao USV...</div>
    </div>
  </div>
  <div class="badges">
    <span class="badge green" id="badge_lora">📡 LORA: --</span>
    <span class="badge cyan" id="badge_wifi">📶 STA: --</span>
    <span class="badge amber" id="badge_bat">🔋 PIN: --</span>
    <span class="badge cyan" id="badge_temp" title="Nhiệt độ Chip ESP32 Trạm Bờ, CPU & LoRa PA">🌡️ GCS: --°C</span>
    <span class="badge" id="badge_gps">🛰️ GPS: 0 SV</span>
    <button onclick="openGcsCamModal()" style="padding:4px 8px;font-size:0.71rem;border-color:var(--cyan);color:var(--cyan)">📷 CAM AI</button>
    <button onclick="location.href='/diag'" style="padding:4px 8px;font-size:0.71rem;border-color:var(--green);color:var(--green)">🔬 X-RAY</button>
    <button id="btnAudio" onclick="toggleAudio()" style="padding:4px 8px;font-size:0.71rem">🔇 ÂM: TẮT</button>
    <button onclick="setTokenPrompt()" style="padding:4px 8px;font-size:0.71rem" title="Đặt mã xác thực Web">🔐 TOKEN</button>
  </div>
</div>

<div id="alertBanner" class="alert-bar">
  <span id="alertText">⚠️ CẢNH BÁO HỆ THỐNG</span>
  <button onclick="sp('siren_off')" class="btn-amber" style="padding:4px 8px;font-size:0.7rem">TẮT CÒI</button>
</div>

<!-- Navigation Tabs -->
<div class="tabs">
  <div class="tab-btn active" onclick="switchTab('cockpit')" id="tab_cockpit">🕹️ BUỒNG LÁI</div>
  <div class="tab-btn" onclick="switchTab('board')" id="tab_board">🎛️ BO MẠCH &amp; ADC</div>
  <div class="tab-btn" onclick="switchTab('map3d')" id="tab_map3d">🌐 BẢN ĐỒ 3D</div>
  <div class="tab-btn" onclick="switchTab('data')" id="tab_data">📊 NHẬT KÝ &amp; 3 TẦNG</div>
  <div class="tab-btn" onclick="switchTab('config')" id="tab_config">⚙️ CẤU HÌNH &amp; OTA</div>
</div>

<!-- TAB 1: COCKPIT HUD -->
<div id="view_cockpit" class="tab-content active">
  <div class="grid-2">
    <!-- Cột trái -->
    <div>
      <!-- Attitude Horizon -->
      <div class="card">
        <div class="card-title">
          <span>GÓC NGHIÊNG &amp; LA BÀN (ATTITUDE HUD)</span>
          <span id="txt_gyro" style="font-family:monospace;font-size:0.74rem">Roll: 0.0° | Pitch: 0.0°</span>
        </div>
        <canvas id="horizonCanvas" style="width:100%;height:135px;background:#030712"></canvas>
        <div style="display:flex;justify-content:space-between;margin-top:6px;font-size:0.73rem;color:var(--sub);font-family:monospace;flex-wrap:wrap;gap:6px">
          <span>La Bàn: <b id="txt_hdg" style="color:var(--cyan)">--°</b></span>
          <span>Mục Tiêu: <b id="txt_tgthdg" style="color:var(--amber)">--°</b></span>
          <span>Tốc Độ: <b id="txt_spd" style="color:#fff">0.0 km/h</b></span>
          <span>Về Home: <b id="txt_homed" style="color:var(--green)">-- m</b></span>
        </div>
      </div>

      <!-- 3-Direction Sonar & Autopilot Radar Canvas -->
      <div class="card">
        <div class="card-title">
          <span>RADAR 3x SONAR HC-SR04 &amp; AUTOPILOT</span>
          <span id="txt_radar_mode" class="badge cyan">TAY</span>
        </div>
        <canvas id="radarCanvas" style="width:100%;height:185px;background:#030712"></canvas>
        <div style="display:flex;justify-content:space-between;margin-top:6px;font-size:0.73rem;color:var(--sub);font-family:monospace">
          <span>Trước (G36): <b id="rad_f" style="color:#fff">--</b></span>
          <span>Trái (G37): <b id="rad_l" style="color:#fff">--</b></span>
          <span>Phải (G47): <b id="rad_r" style="color:#fff">--</b></span>
        </div>
      </div>

      <!-- Water Matrix & AI Advice -->
      <div class="card">
        <div class="card-title">
          <span>CHẤT LƯỢNG NƯỚC &amp; QCVN 08:2023</span>
          <span id="qcvn_badge" class="badge green">VN-WQI: --</span>
        </div>
        <div class="grid-4">
          <div class="m-pill">
            <div class="m-lbl">Độ pH</div>
            <div class="m-val" id="val_ph" style="color:var(--green)">--</div>
            <div class="m-sub" id="sub_ph">DO: -- mg/L</div>
          </div>
          <div class="m-pill">
            <div class="m-lbl">Khoáng TDS</div>
            <div class="m-val" id="val_tds" style="color:var(--cyan)">--</div>
            <div class="m-sub" id="sub_ec">EC: -- µS/cm</div>
          </div>
          <div class="m-pill">
            <div class="m-lbl">Độ đục NTU</div>
            <div class="m-val" id="val_ntu" style="color:var(--amber)">--</div>
            <div class="m-sub" id="sub_ntu">Nước: --</div>
          </div>
          <div class="m-pill">
            <div class="m-lbl">Nhiệt độ</div>
            <div class="m-val" id="val_temp" style="color:#fff">--°C</div>
            <div class="m-sub" id="sub_temp">S3: --° | GCS: --°</div>
          </div>
        </div>
        <div id="qcvn_banner" style="margin-top:8px;padding:7px 10px;border-radius:7px;background:rgba(6,214,160,0.12);border:1px solid rgba(6,214,160,0.3);font-size:0.74rem;color:var(--green)">
          Đang đánh giá QCVN 08:2023/BTNMT...
        </div>
        <div id="ai_advice" style="margin-top:6px;padding:6px 10px;border-radius:7px;background:rgba(0,187,249,0.08);border:1px solid rgba(0,187,249,0.25);font-size:0.73rem;color:#cbd5e1">
          🤖 Tư vấn AI: Đang phân tích dữ liệu quan trắc...
        </div>
      </div>

      <!-- Waveform Chart -->
      <div class="card">
        <div class="card-title">
          <span>SÓNG TELEMETRY (pH · NHIỆT · PIN · SONAR)</span>
          <button onclick="dlCsv()" class="btn-green" style="padding:3px 8px;font-size:0.7rem">TẢI CSV</button>
        </div>
        <canvas id="chartCanvas" style="width:100%;height:105px;background:#030712"></canvas>
        <div style="display:flex;gap:12px;margin-top:5px;font-size:0.68rem;font-family:monospace;color:var(--sub)">
          <span style="color:#06d6a0">━ pH</span>
          <span style="color:#00bbf9">━ Nhiệt °C</span>
          <span style="color:#ffd166">━ Pin V</span>
          <span style="color:#ff4757">━ Sonar cm</span>
        </div>
      </div>
    </div>

    <!-- Cột phải -->
    <div>
      <!-- Winch & 3-Tier Depth Column -->
      <div class="card">
        <div class="card-title">
          <span>TỜI ĐO SÂU &amp; KHẢO SÁT 3 TẦNG NƯỚC</span>
          <span id="txt_stage" style="color:var(--amber);font-family:monospace;font-size:0.74rem">Độ sâu: 0.00m</span>
        </div>
        <canvas id="depthCanvas" style="width:100%;height:88px;background:#030712"></canvas>
        <div class="btns" style="grid-template-columns:repeat(4,1fr);margin-top:8px">
          <button onclick="sp('winch_down')" class="btn-amber">HẠ TỜI</button>
          <button onclick="sp('winch_stop')">DỪNG TỜI</button>
          <button onclick="sp('inch_dn')" class="btn-blue">HẠ 10CM</button>
          <button onclick="sp('inch_up')" class="btn-blue">THU 10CM</button>
        </div>
        <div class="btns" style="grid-template-columns:repeat(4,1fr);margin-top:6px">
          <button onclick="cmd(0,90,3)" id="btn_auto3" class="btn-green">AUTO 3 TẦNG</button>
          <button onclick="cmd(0,90,2)" class="btn-amber">THU TỜI 0m</button>
          <button onclick="sp('clean')" class="btn-cyan">SỤC RỬA</button>
          <button onclick="sp('sample')" class="btn-blue">LẤY MẪU</button>
        </div>
      </div>

      <!-- Power, Solar, Boost, Sonar -->
      <div class="card">
        <div class="card-title">
          <span>NĂNG LƯỢNG PIN · SOLAR MPPT · BOOST · LORA</span>
          <span id="txt_power_mode" class="badge cyan">Sẵn Sàng</span>
        </div>
        <div class="grid-4">
          <div class="m-pill">
            <div class="m-lbl">Pin LiPo</div>
            <div class="m-val" id="val_bat" style="color:var(--green)">-- V</div>
            <div class="m-sub" id="sub_bat">Dung lượng: --%</div>
          </div>
          <div class="m-pill">
            <div class="m-lbl">Dòng &amp; Boost</div>
            <div class="m-val" id="val_amp" style="color:var(--amber)">-- A</div>
            <div class="m-sub" id="sub_bst">Boost: -- V</div>
          </div>
          <div class="m-pill">
            <div class="m-lbl">Solar PV</div>
            <div class="m-val" id="val_sol" style="color:var(--cyan)">-- W</div>
            <div class="m-sub" id="sub_sol">V_sol: -- V</div>
          </div>
          <div class="m-pill">
            <div class="m-lbl">Vật cản min</div>
            <div class="m-val" id="val_dist" style="color:#fff">--</div>
            <div class="m-sub" id="sub_dist">Sonar: --</div>
          </div>
        </div>
        <div style="display:flex;justify-content:space-between;margin-top:6px;font-size:0.72rem;color:var(--sub);font-family:monospace;flex-wrap:wrap;gap:4px">
          <span>Tải: <b id="val_watt" style="color:#fff">-- W</b></span>
          <span>LoRa RTT: <b id="val_rtt" style="color:var(--cyan)">-- ms</b></span>
          <span id="sub_wh">Cân bằng: --</span>
          <span id="sub_age">Tuổi gói: --ms</span>
        </div>
      </div>

      <!-- Joystick & Tactical Controls -->
      <div class="card">
        <div class="card-title">
          <span>BUỒNG LÁI JOYSTICK &amp; ĐIỀU KHIỂN CHIẾN THUẬT</span>
          <span id="joy_src" style="font-size:0.74rem;font-family:monospace">Nguồn: IDLE</span>
        </div>
        <div style="display:flex;justify-content:center;margin:6px 0">
          <canvas id="joyCanvas" width="176" height="176" style="touch-action:none;cursor:crosshair;background:#030712;border:1px solid rgba(0,245,212,0.35)"></canvas>
        </div>
        <div style="text-align:center;font-size:0.74rem;color:var(--sub);margin-bottom:6px;font-family:monospace" id="joy_text">
          Chạm hoặc kéo chuột để lái thuyền USV
        </div>
        <div class="btns" style="grid-template-columns:repeat(3,1fr)">
          <button onclick="setGear(0)" id="g0" class="gear-btn">ECO 60%</button>
          <button onclick="setGear(1)" id="g1" class="gear-btn act">CRUISE 82%</button>
          <button onclick="setGear(2)" id="g2" class="gear-btn">TURBO 100%</button>
        </div>
        <div class="btns" style="grid-template-columns:repeat(4,1fr);margin-top:6px">
          <button onclick="sp('anchor_on')" id="btn_anc" class="btn-cyan">NEO ẢO</button>
          <button onclick="sp('anchor_off')">TẮT NEO</button>
          <button onclick="sp('home')" class="btn-blue">LƯU HOME</button>
          <button onclick="sp('goto')" id="btn_rth" class="btn-green">VỀ HOME</button>
        </div>
        <div class="btns" style="grid-template-columns:repeat(4,1fr);margin-top:6px">
          <button onclick="sp('hdg_on')" id="btn_hdg" class="btn-blue">KHÓA HƯỚNG</button>
          <button onclick="sp('hdg_off')">TẮT HƯỚNG</button>
          <button onclick="sp('emerg')" class="btn-red">PHANH KHẨN</button>
          <button onclick="sp('stopall')" class="btn-red">DỪNG HẾT</button>
        </div>
        <div class="btns" style="grid-template-columns:repeat(4,1fr);margin-top:6px">
          <button onclick="sp('obs_on')" id="btn_obs" class="btn-cyan">NÉ CẢN:BẬT</button>
          <button onclick="sp('obs_off')">NÉ CẢN:TẮT</button>
          <button onclick="sp('siren_off')" class="btn-amber">TẮT CÒI</button>
          <button onclick="sp('ping')" class="btn-blue">PING LORA</button>
        </div>
        <div class="btns" style="grid-template-columns:repeat(4,1fr);margin-top:6px">
          <button onclick="fbtn(1,0)" class="btn-cyan" title="BTN1 GPIO 32: Ngắn = Đổi trang LCD (1..7)">B1:ĐỔI TRANG</button>
          <button onclick="fbtn(2,0)" class="btn-green" title="BTN2 GPIO 33: Ngắn = Auto 3 Tầng">B2:AUTO 3T</button>
          <button onclick="fbtn(3,0)" class="btn-blue" title="BTN3 GPIO 25: Ngắn = Tự hành về Home RTH">B3:RTH HOME</button>
          <button onclick="fbtn(4,0)" class="btn-red" title="BTN4 GPIO 26: Ngắn = Dừng khẩn E-STOP">B4:E-STOP</button>
        </div>
        <div class="btns" style="grid-template-columns:repeat(4,1fr);margin-top:4px">
          <button onclick="fbtn(1,1)" style="font-size:0.69rem" title="BTN1 GPIO 32 giữ 0.8s">B1 L:TRG1/OK</button>
          <button onclick="fbtn(2,1)" style="font-size:0.69rem" title="BTN2 GPIO 33 giữ 1s">B2 L:THU TỜI</button>
          <button onclick="fbtn(3,1)" style="font-size:0.69rem" title="BTN3 GPIO 25 giữ 1s">B3 L:NEO ẢO</button>
          <button onclick="fbtn(4,1)" style="font-size:0.69rem" title="BTN4 GPIO 26 giữ 1s">B4 L:NÉ CẢN</button>
        </div>
        <div class="btns" style="grid-template-columns:repeat(5,1fr);margin-top:6px">
          <button onclick="callCmd('siren=1','Đang phát còi Beacon Tìm Phao!')" class="btn-cyan" style="font-size:0.68rem">📢 TÌM PHAO</button>
          <button onclick="callCmd('siren=2','Đang phát tín hiệu SOS Morse!')" class="btn-red" style="font-size:0.68rem">🆘 CÒI SOS</button>
          <button onclick="callCmd('siren=6','Bíp xác nhận!')" class="btn-green" style="font-size:0.68rem">🔔 BÍP OK</button>
          <button onclick="callCmd('siren=9','Còi báo Hoàn Tất Nhiệm Vụ!')" class="btn-green" style="font-size:0.68rem">🏁 XONG NV</button>
          <button onclick="callCmd('siren=10','Còi cảnh báo ô nhiễm nguồn nước QCVN D!')" class="btn-amber" style="font-size:0.68rem">☣️ BÁO NƯỚC</button>
          <button onclick="callCmd('siren=11','Còi báo Mất Sóng / Quay Về Home!')" class="btn-red" style="font-size:0.68rem">📡 MẤT SÓNG</button>
          <button onclick="callCmd('siren=98','Chế độ Stealth: Im lặng Auto')" style="font-size:0.68rem">🤫 IM AUTO</button>
          <button onclick="callCmd('siren=99','Bật lại còi tự động')" style="font-size:0.68rem">🔊 ÂM AUTO</button>
          <button onclick="callCmd('wp_abort=1','Đã hủy nhiệm vụ Lưới Grid!')" class="btn-amber" style="font-size:0.68rem">✖ HỦY GRID</button>
        </div>
        <div class="btns" style="grid-template-columns:repeat(5,1fr);margin-top:4px">
          <button onclick="callCmd('lora_prof=0','LoRa TURBO SF7/500kHz (Tốc độ tối đa ~6Hz!)')" class="btn-cyan" style="font-size:0.64rem">⚡MAX 500k</button>
          <button onclick="callCmd('lora_prof=1','LoRa FAST SF7/250kHz (~3Hz)')" style="font-size:0.64rem">📡 SF7 250k</button>
          <button onclick="callCmd('lora_prof=2','LoRa SF8/125kHz (Cân bằng tầm xa)')" style="font-size:0.64rem">📡 SF8 125k</button>
          <button onclick="callCmd('lora_prof=3','LoRa SF9/125kHz (Xuyên vật cản xa)')" style="font-size:0.64rem">📡 SF9 XA</button>
          <button onclick="callCmd('lora_prof=4','LoRa SF10/125kHz (Cực xa chống nhiễu)')" style="font-size:0.64rem">📡 SF10 MAX</button>
        </div>
        <div class="btns" style="grid-template-columns:repeat(4,1fr);margin-top:4px">
          <button onclick="callCmd('lora_pwr=14','LoRa 14 dBm (Tiết kiệm)')" style="font-size:0.66rem">⚡ 14dBm</button>
          <button onclick="callCmd('lora_pwr=17','LoRa 17 dBm (Chuẩn)')" style="font-size:0.66rem">⚡ 17dBm</button>
          <button onclick="callCmd('lora_pwr=20','LoRa 20 dBm PA_BOOST Xa Nhất!')" class="btn-cyan" style="font-size:0.66rem">⚡ 20dBm</button>
          <button onclick="callCmd('cpu_mhz=80','Hạ xung ESP32 Trạm Bờ 80MHz giảm nhiệt!')" class="btn-green" style="font-size:0.66rem">❄️ MÁT 80M</button>
        </div>
        <div class="btns" style="grid-template-columns:repeat(4,1fr);margin-top:6px">
          <button onclick="setTftPage(0)" style="font-size:0.65rem">P1:LÁI</button>
          <button onclick="setTftPage(1)" style="font-size:0.65rem">P2:3T</button>
          <button onclick="setTftPage(2)" style="font-size:0.65rem">P3:RF</button>
          <button onclick="setTftPage(3)" style="font-size:0.65rem">P4:3D</button>
          <button onclick="setTftPage(4)" style="font-size:0.65rem">P5:RD</button>
          <button onclick="setTftPage(5)" class="btn-cyan" style="font-size:0.65rem">P6:IO</button>
          <button onclick="setTftPage(6)" class="btn-green" style="font-size:0.65rem">P7:MN</button>
          <button onclick="setTftPage(7)" class="btn-amber" style="font-size:0.65rem">P8:CM</button>
        </div>
        <div class="btns" style="grid-template-columns:repeat(5,1fr);margin-top:4px">
          <button onclick="callCmd('lidar_pwm=0','Tắt quay Radar LiDAR (0 PWM)')" class="btn-red" style="font-size:0.63rem">LD:OFF</button>
          <button onclick="callCmd('lidar_pwm=110','Radar LiDAR 110 PWM (Chậm)')" style="font-size:0.63rem">LD:110</button>
          <button onclick="callCmd('lidar_pwm=180','Radar LiDAR 180 PWM (Chuẩn)')" class="btn-cyan" style="font-size:0.63rem">LD:180</button>
          <button onclick="callCmd('lidar_pwm=225','Radar LiDAR 225 PWM (Nhanh)')" class="btn-green" style="font-size:0.63rem">LD:225</button>
          <button onclick="callCmd('lidar_pwm=255','Radar LiDAR 255 PWM (Tối đa)')" class="btn-amber" style="font-size:0.63rem">LD:MAX</button>
        </div>
      </div>
    </div>
  </div>
</div>

<!-- TAB 2: BO MACH & CHAN DOAN ADC -->
<div id="view_board" class="tab-content">
  <div class="card">
    <div class="card-title">
      <span>MA TRẬN 16 LINH KIỆN PHẦN CỨNG THỰC TẾ (USV S3)</span>
      <span id="hw_summary" style="color:var(--green)">--/16 OK</span>
    </div>
    <div class="hw-grid" id="hw_nodes"></div>
  </div>

  <div class="grid-2">
    <!-- ESP32-S3 Raw ADC mV Bars -->
    <div class="card">
      <div class="card-title">
        <span>ĐIỆN ÁP ADC THÔ TRÊN ESP32-S3 (mV REALTIME)</span>
        <span id="adc_fault_badge" class="badge green">ADC OK</span>
      </div>
      <div id="adc_bars"></div>
    </div>

    <!-- Dual MCU Health & Pins -->
    <div class="card">
      <div class="card-title">
        <span>THÔNG SỐ HỆ THỐNG KÉP (ESP32-S3 PHAO &amp; ESP32 TRẠM BỜ)</span>
        <span id="fw_badge" class="badge cyan">v5.0</span>
      </div>
      <div id="board_diag" class="kv-list">Đang chờ dữ liệu bo mạch...</div>
    </div>
  </div>
</div>

<!-- TAB 3: BAN DO 3D WEBGL -->
<div id="view_map3d" class="tab-content">
  <div class="card" style="padding:6px">
    <div class="card-title" style="padding:6px 8px;display:flex;justify-content:space-between;align-items:center;flex-wrap:wrap;gap:6px">
      <span>BẢN ĐỒ 3D WEBGL KHÔNG GIAN HỒ NƯỚC &amp; PHAO USV THỜI GIAN THỰC</span>
      <div style="display:flex;gap:6px">
        <button onclick="document.getElementById('frame3D').src='/3d'" class="btn-blue" style="padding:4px 10px;font-size:0.75rem">🔄 TẢI LẠI 3D</button>
        <button onclick="window.open('/3d','_blank')" class="btn-cyan" style="padding:4px 10px;font-size:0.75rem">⛶ MỞ TAB TOÀN MÀN HÌNH</button>
      </div>
    </div>
    <iframe id="frame3D" data-src="/3d" style="width:100%;height:calc(100vh - 165px);min-height:560px;border:none;border-radius:8px;background:#030712"></iframe>
  </div>
</div>

<!-- TAB 4: NHAT KY TELEMETRY & 3 TANG -->
<div id="view_data" class="tab-content">
  <div class="card">
    <div class="card-title">
      <span>KHẢO SÁT CHẤT LƯỢNG NƯỚC 3 TẦNG ĐỘ SÂU (HYDROGRAPHIC PROFILE)</span>
      <div style="display:flex;gap:6px">
        <button onclick="cmd(0,90,3)" class="btn-green" style="padding:4px 9px;font-size:0.73rem">⚡ TỰ ĐỘNG ĐO 3 TẦNG</button>
        <button onclick="spPush('profile')" class="btn-blue" style="padding:4px 9px;font-size:0.73rem">📤 ĐẨY 3 TẦNG LÊN SHEETS</button>
      </div>
    </div>
    <div style="overflow-x:auto">
      <table class="tbl">
        <thead>
          <tr><th>TẦNG ĐO</th><th>ĐỘ SÂU</th><th>TRẠNG THÁI</th><th>pH</th><th>TDS</th><th>NTU</th><th>NHIỆT</th><th>DO</th><th>ĐÁNH GIÁ</th></tr>
        </thead>
        <tbody>
          <tr><td style="font-weight:700;color:var(--cyan)">🌊 TẦNG MẶT</td><td>0.30 m</td><td id="prf_s_st">--</td><td id="prf_s_ph" style="font-weight:700">--</td><td id="prf_s_tds">--</td><td id="prf_s_ntu">--</td><td id="prf_s_temp">--</td><td id="prf_s_do">--</td><td id="prf_s_eval">--</td></tr>
          <tr><td style="font-weight:700;color:var(--green)">💧 TẦNG GIỮA</td><td>1.00 m</td><td id="prf_m_st">--</td><td id="prf_m_ph" style="font-weight:700">--</td><td id="prf_m_tds">--</td><td id="prf_m_ntu">--</td><td id="prf_m_temp">--</td><td id="prf_m_do">--</td><td id="prf_m_eval">--</td></tr>
          <tr><td style="font-weight:700;color:var(--amber)">⚓ TẦNG ĐÁY</td><td>1.80 m</td><td id="prf_b_st">--</td><td id="prf_b_ph" style="font-weight:700">--</td><td id="prf_b_tds">--</td><td id="prf_b_ntu">--</td><td id="prf_b_temp">--</td><td id="prf_b_do">--</td><td id="prf_b_eval">--</td></tr>
        </tbody>
      </table>
    </div>
    <div class="strat-box" id="strat_analysis">
      <div style="font-weight:800;color:var(--cyan);margin-bottom:4px">🔬 ĐÁNH GIÁ PHÂN TẦNG SINH THÁI HỒ NƯỚC:</div>
      <div id="strat_detail">Đang đợi hoàn tất chu kỳ đo 3 tầng...</div>
    </div>
  </div>

  <div class="card">
    <div class="card-title">
      <div style="display:flex;align-items:center;gap:8px">
        <span>NHẬT KÝ TELEMETRY TRỰC TIẾP (LIVE STREAM)</span>
        <span class="pulse" style="width:7px;height:7px"></span>
      </div>
      <div style="display:flex;gap:6px;flex-wrap:wrap">
        <button onclick="dlCsv()" class="btn-green" style="padding:4px 9px;font-size:0.73rem">📥 TẢI CSV</button>
        <button onclick="window.open('https://docs.google.com/spreadsheets/d/1IVcoOZhhrgMh_IOLvDm1-ssyUtHGmMhFSyZD3fYICDY','_blank')" class="btn-cyan" style="padding:4px 9px;font-size:0.73rem">📊 GOOGLE SHEETS</button>
        <button onclick="clearLogTable()" style="padding:4px 9px;font-size:0.73rem">🗑️ XÓA BẢNG</button>
      </div>
    </div>
    <div style="max-height:360px;overflow-y:auto;overflow-x:auto">
      <table class="tbl">
        <thead>
          <tr><th>GIỜ</th><th>GÓI #</th><th>pH</th><th>DO</th><th>TDS</th><th>NTU</th><th>NHIỆT</th><th>PIN</th><th>SONAR</th><th>TỜI</th><th>GPS</th><th>QCVN 08</th></tr>
        </thead>
        <tbody id="live_log_body"></tbody>
      </table>
    </div>
  </div>
</div>

<!-- TAB 5: CAU HINH, HIEU CHUAN & OTA -->
<div id="view_config" class="tab-content">
  <div class="grid-2">
    <!-- Cloud & Wi-Fi -->
    <div class="card">
      <div class="card-title">ĐỒNG BỘ CLOUD GOOGLE SHEETS, DISCORD &amp; WI-FI</div>
      <div style="font-size:0.74rem;color:var(--sub);margin-bottom:8px;font-family:monospace" id="cloud_info">Trạng thái: Đang kết nối...</div>
      <label style="font-size:0.74rem;color:var(--cyan);font-weight:700">Google Apps Script Web App URL</label>
      <input id="cfg_url" placeholder="https://script.google.com/macros/s/.../exec">
      <div class="btns" style="grid-template-columns:repeat(3,1fr);margin-top:6px">
        <button onclick="spPush('tele')" class="btn-green">PUSH TELE</button>
        <button onclick="spPush('profile')" class="btn-blue">PUSH 3 TẦNG</button>
        <button onclick="sp('sync')" class="btn-amber">SYNC XUỐNG PHAO</button>
      </div>

      <label style="font-size:0.74rem;color:var(--cyan);font-weight:700;margin-top:10px;display:block">Discord Webhook URL</label>
      <input id="cfg_discord" placeholder="https://discord.com/api/webhooks/...">
      <label style="font-size:0.74rem;color:var(--cyan);font-weight:700;margin-top:10px;display:block">Cloud/Local Server Tự đẩy (/api/ingest)</label>
      <input id="cfg_srv_url" placeholder="http://192.168.x.x:8080/api/ingest hoặc https://...">
      <input id="cfg_srv_key" type="password" placeholder="X-USV-Key (để trống nếu giữ nguyên)">
      <div class="btns" style="grid-template-columns:repeat(2,1fr);margin-top:6px">
        <button onclick="testDiscord()" class="btn-cyan">GỬI TEST DISCORD</button>
        <button onclick="saveCfg()" class="btn-green">LƯU CLOUD</button>
      </div>

      <div style="margin-top:12px;padding-top:10px;border-top:1px solid rgba(255,255,255,0.1)">
        <div style="display:flex;justify-content:space-between;align-items:center">
          <label style="font-size:0.74rem;color:var(--cyan);font-weight:700">Wi-Fi Trạm Bờ &amp; Phao (SSID 2.4GHz)</label>
          <button onclick="scanWifi()" id="btn_scan_wifi" style="padding:3px 8px;font-size:0.7rem;background:var(--blue)">🔍 QUÉT WI-FI</button>
        </div>
        <select id="wifi_select" onchange="onSelectWifi(this.value)" style="display:none"></select>
        <input id="cfg_ssid" placeholder="VD: Mang Bao Tri">
        <input id="cfg_pass" type="password" placeholder="Mật khẩu Wi-Fi (để trống nếu giữ nguyên)">
        <label style="font-size:0.74rem;color:var(--cyan);font-weight:700;margin-top:8px;display:block">Bảo Mật Trạm Bờ (AP Wi-Fi &amp; Admin Token)</label>
        <input id="cfg_ap_pass" type="password" placeholder="Mật khẩu AP mới (>=8 ký tự, để trống nếu giữ)">
        <input id="cfg_adm_tok" type="password" placeholder="Admin Token mới (>=4 ký tự, để trống nếu giữ)">
        <button onclick="saveCfg()" class="btn-blue" style="width:100%;margin-top:6px">LƯU &amp; ĐỒNG BỘ CẤU HÌNH</button>
      </div>
    </div>

    <!-- Calibration, Autopilot Tuning & OTA -->
    <div class="card">
      <div class="card-title">HIỆU CHUẨN CẢM BIẾN, TỰ HÀNH &amp; NẠP OTA</div>

      <div style="font-size:0.74rem;color:var(--cyan);font-weight:700;margin-bottom:4px">1. Pin LiPo &amp; Cảm Biến pH / IMU / Tay Cầm</div>
      <div style="display:flex;gap:6px">
        <input id="vbat_cal" placeholder="V thực tế trên VOM (VD: 12.60)" style="margin-top:0">
        <button onclick="calBat()" class="btn-amber" style="white-space:nowrap">LƯU PIN</button>
      </div>
      <div class="btns" style="grid-template-columns:repeat(4,1fr);margin-top:6px">
        <button onclick="callCmd('cal_ph=7','Đã gửi chuẩn pH 7.00')" class="btn-green">CHUẨN pH 7</button>
        <button onclick="callCmd('cal_ph=4','Đã gửi chuẩn pH 4.00')" class="btn-amber">CHUẨN pH 4</button>
        <button onclick="calJoy()">TÂM JOY</button>
        <button onclick="sp('tare')" class="btn-cyan">TARE IMU</button>
      </div>
      <div class="btns" style="grid-template-columns:repeat(4,1fr);margin-top:6px">
        <button onclick="sp('eco_on')" class="btn-green">ECO: BẬT</button>
        <button onclick="sp('eco_off')">ECO: TẮT</button>
        <button onclick="setCells()">CELL PIN</button>
        <button onclick="sp('report')" class="btn-blue">BÁO CÁO ĐỦ</button>
      </div>
      <div style="display:flex;gap:4px;margin-top:6px;flex-wrap:wrap;align-items:center">
        <select id="mag_mount_sel" onchange="callCmd('mag_mount='+this.value,'Kiểu đặt la bàn GY-271: '+this.options[this.selectedIndex].text)" style="flex:1;margin-top:0;min-width:150px">
          <option value="1">🧭 La bàn Đặt Dọc (Mũi/Đuôi - Mặc định)</option>
          <option value="2">🧭 La bàn Đặt Dọc (Mạn Trái/Phải)</option>
          <option value="3">🧭 La bàn Dọc Xoay Cạnh 90° (Mũi)</option>
          <option value="4">🧭 La bàn Dọc Xoay Cạnh 90° (Mạn)</option>
          <option value="0">🧭 La bàn Nằm Ngang</option>
        </select>
        <button onclick="callCmd('mag_north=1','Đã chuẩn Bắc 0° theo Mũi Phao!')" class="btn-cyan" style="white-space:nowrap">BẮC 0°</button>
        <button onclick="callCmd('mag_spin=1','Quay Phao 360° trong 12s để tự hiệu chuẩn la bàn dọc!')" class="btn-amber" style="white-space:nowrap">QUÉT 360°</button>
        <button onclick="callCmd('mag_mount=10','Đã đảo ±180° chiều la bàn dọc!')" style="white-space:nowrap" title="Đảo ngược chiều xoay CW/CCW khi cắm đứng ngược chân">ĐẢO ±180°</button>
      </div>

      <div style="margin-top:12px;padding-top:10px;border-top:1px solid rgba(255,255,255,0.1)">
        <div style="font-size:0.74rem;color:var(--cyan);font-weight:700;margin-bottom:4px">2. Tinh Chỉnh Tự Hành &amp; Chu Kỳ Sóng LoRa</div>
        <div class="grid-2" style="gap:6px">
          <div style="display:flex;gap:4px">
            <input id="inp_hdg" type="number" min="0" max="359" placeholder="Hướng 0..359°" style="margin-top:0">
            <button onclick="setTargetHdg()" class="btn-blue" style="white-space:nowrap">ĐẶT HƯỚNG</button>
          </div>
          <div style="display:flex;gap:4px">
            <input id="inp_rad" type="number" min="5" max="100" value="20" placeholder="Bán kính Neo (dm)" style="margin-top:0">
            <button onclick="setDpRadius()" class="btn-cyan" style="white-space:nowrap">B.KÍNH NEO</button>
          </div>
        </div>
        <div class="btns" style="grid-template-columns:repeat(3,1fr);margin-top:6px">
          <button onclick="callCmd('tx_int=500','LoRa TX 500ms (Nhanh)')">TX 500ms</button>
          <button onclick="callCmd('tx_int=1000','LoRa TX 1000ms (Chuẩn)')" class="btn-green">TX 1000ms</button>
          <button onclick="callCmd('tx_int=2000','LoRa TX 2000ms (Tiết kiệm)')">TX 2000ms</button>
        </div>
      </div>

      <div style="margin-top:12px;padding-top:10px;border-top:1px solid rgba(255,255,255,0.1)">
        <div style="font-size:0.74rem;color:var(--cyan);font-weight:700;margin-bottom:4px">3. Nạp Firmware Qua Wi-Fi (OTA) &amp; Hệ Thống</div>
        <div class="btns" style="grid-template-columns:repeat(2,1fr)">
          <button onclick="location.href='/update'" class="btn-cyan">📡 NẠP OTA TRẠM BỜ</button>
          <button onclick="window.open('http://usv-buoy.local/update','_blank')" class="btn-blue">🌐 NẠP OTA PHAO</button>
        </div>
        <div class="btns" style="grid-template-columns:repeat(2,1fr);margin-top:6px">
          <button onclick="sp('ota_on')" class="btn-green">📶 BẬT WI-FI OTA PHAO</button>
          <button onclick="sp('ota_off')" class="btn-amber">🔇 TẮT WI-FI OTA PHAO</button>
        </div>
        <div class="btns" style="grid-template-columns:repeat(3,1fr);margin-top:8px">
          <button onclick="setTokenPrompt()">🔐 ĐẶT TOKEN</button>
          <button onclick="rebootGcs()">🔄 REBOOT GCS</button>
          <button onclick="factoryResetGcs()" class="btn-red">⚠️ RESET GỐC</button>
        </div>
      </div>
    </div>
  </div>
</div>

<script>
let toastTimer=null;
function showToast(msg,col){
  const t=document.getElementById('toast');
  if(!t)return;
  t.innerText=msg;
  t.style.borderColor=col||'var(--cyan)';
  t.className='toast show';
  clearTimeout(toastTimer);
  toastTimer=setTimeout(()=>{t.className='toast';},2200);
}

// --- Tab Switching ---
function switchTab(t){
  ['cockpit','board','map3d','data','config'].forEach(k=>{
    const v=document.getElementById('view_'+k);
    const b=document.getElementById('tab_'+k);
    if(v) v.className='tab-content'+(k===t?' active':'');
    if(b) b.className='tab-btn'+(k===t?' active':'');
  });
  if(t==='cockpit'){
    requestAnimationFrame(()=>{
      drawHorizon(curRoll,curPitch,curHdg);
      drawRadar(curDF,curDL,curDR,curHdg,curTgtHdg);
      drawDepth(curDep,curStage);
      drawChart();
    });
  }else if(t==='map3d'){
    const f=document.getElementById('frame3D');
    if(f && !f.getAttribute('src')){
      f.src=f.dataset.src||'/3d';
    }
  }
}

const liveLogs=[];
function clearLogTable(){
  liveLogs.length=0;
  const tb=document.getElementById('live_log_body');
  if(tb) tb.innerHTML='';
}

// --- Audio Alerts ---
let audioCtx=null,soundEnabled=false,lastBeepMs=0;
function toggleAudio(){
  soundEnabled=!soundEnabled;
  const btn=document.getElementById('btnAudio');
  if(soundEnabled){
    if(!audioCtx) audioCtx=new (window.AudioContext||window.webkitAudioContext)();
    btn.className='btn-green';btn.innerText='🔊 ÂM: BẬT';
    playTone(880,0.1);
  }else{
    btn.className='';btn.innerText='🔇 ÂM: TẮT';
  }
}
function playTone(freq,dur){
  if(!soundEnabled||!audioCtx)return;
  try{
    const o=audioCtx.createOscillator(),g=audioCtx.createGain();
    o.type='sine';o.frequency.value=freq;
    g.gain.setValueAtTime(0.08,audioCtx.currentTime);
    g.gain.exponentialRampToValueAtTime(0.001,audioCtx.currentTime+dur);
    o.connect(g);g.connect(audioCtx.destination);
    o.start();o.stop(audioCtx.currentTime+dur);
  }catch(e){}
}

// --- Auth Helper & Commands ---
function getGcsToken(){return sessionStorage.getItem('gcs_token')||'';}
function setGcsToken(t){if(t)sessionStorage.setItem('gcs_token',t.trim());}
async function setTokenPrompt(){
  const cur=getGcsToken();
  const nxt=prompt('Nhập mã xác thực quản trị GCS:',cur);
  if(nxt!==null && nxt.trim()){
    const tk=nxt.trim();
    setGcsToken(tk);
    try{
      const r=await fetch('/api/login',{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:new URLSearchParams({token:tk})});
      showToast(r.ok?'Đã xác thực & lưu Token Web!':'Token không khớp (HTTP '+r.status+')', r.ok?'var(--green)':'var(--amber)');
    }catch(_){showToast('Đã lưu Token cục bộ','var(--green)');}
    loadCfg();
  }
}
async function rebootGcs(){
  if(!confirm('Khởi động lại Trạm Bờ?'))return;
  const r=await fetch('/api/reboot',{method:'POST',headers:authHdr()});
  showToast(r.ok?'Đang khởi động lại GCS...':'Lỗi xác thực ('+r.status+')',r.ok?'var(--amber)':'var(--red)');
}
async function factoryResetGcs(){
  if(!confirm('Xóa sạch cấu hình về mặc định?'))return;
  const r=await fetch('/api/factory_reset',{method:'POST',headers:authHdr()});
  showToast(r.ok?'Đang khôi phục gốc GCS...':'Lỗi xác thực ('+r.status+')',r.ok?'var(--red)':'var(--red)');
}
function authHdr(){const tk=getGcsToken();return tk?{'X-GCS-Token':tk}:{};}
let gearScale=0.82;

async function callCmd(qs,okMsg){
  try{
    const r=await fetch(`/api/cmd?${qs}`,{method:'POST',headers:authHdr()});
    if(r.status===401){showToast('Sai Token! Nhấn 🔐 TOKEN để nhập lại','var(--red)');return false;}
    if(!r.ok){showToast('Lỗi lệnh HTTP '+r.status,'var(--red)');return false;}
    if(okMsg) showToast(okMsg,'var(--green)');
    return true;
  }catch(e){showToast('Mất kết nối tới Trạm Bờ','var(--red)');return false;}
}
function cmd(m,r,w){callCmd(`m=${m}&r=${r}&w=${w}`,w===3?'Đã bật Auto 3 tầng':(w===2?'Đang thu tời về 0m':null));}
function sp(a){callCmd(`${a}=1`,'Đã gửi lệnh: '+a.toUpperCase());}
function fbtn(n,lg){callCmd(`${lg?'btn_long':'btn'}=${n}`,`Đã kích hoạt nút F${n}${lg?' (Giữ 1s)':''}`);}
function setTftPage(p){callCmd(`page=${p}`,`TFT chuyển sang Trang ${p+1}/8`);}
function spPush(p){callCmd(`push=${p}`,'Đang đẩy dữ liệu lên Google Sheets...');}
function setGear(g){
  callCmd(`gear=${g}`,`Đã đổi cấp tốc độ ${g===0?'ECO 60%':(g===2?'TURBO 100%':'CRUISE 82%')}`);
  gearScale=(g===0)?0.60:((g===2)?1.0:0.82);
  [0,1,2].forEach(i=>{const el=document.getElementById('g'+i);if(el)el.className='gear-btn'+(i===g?' act':'');});
}
function calJoy(){callCmd('caljoy=1','Đã lưu tâm Joystick mới!');}
function calBat(){
  const v=parseFloat(document.getElementById('vbat_cal').value);
  if(v>=3.0&&v<=18.0) callCmd(`cbat=${v.toFixed(2)}`,'Đã hiệu chuẩn điện áp '+v.toFixed(2)+'V');
  else showToast('Nhập điện áp VOM hợp lệ (3.0 - 18.0V)','var(--amber)');
}
function setCells(){
  const c=prompt('Nhập số cell pin (0=Tự động, 1=1S, 2=2S, 3=3S, 4=4S):','0');
  if(c!==null){const n=parseInt(c,10);if(n>=0&&n<=4)callCmd(`cells=${n}`,'Đặt cấu hình Pin: '+(n===0?'Tự động':n+'S'));}
}
function setTargetHdg(){
  const deg=parseInt(document.getElementById('inp_hdg').value,10);
  if(!isNaN(deg)&&deg>=0&&deg<=359) callCmd(`hdg=${deg}`,`Đặt hướng mục tiêu ${deg}°`);
  else showToast('Nhập góc hướng 0..359°','var(--amber)');
}
function setDpRadius(){
  const dm=parseInt(document.getElementById('inp_rad').value,10);
  if(!isNaN(dm)&&dm>=5&&dm<=100) callCmd(`dp_rad=${dm}`,`Đặt bán kính Neo Ảo ${(dm*0.1).toFixed(1)}m`);
  else showToast('Nhập bán kính Neo 5..100 dm (0.5..10m)','var(--amber)');
}

// --- Configuration ---
async function loadCfg(){
  try{
    const r=await fetch('/api/config',{headers:authHdr()});const d=await r.json();
    document.getElementById('cfg_url').value=d.url||'';
    document.getElementById('cfg_discord').value=d.discord||'';
    const su=document.getElementById('cfg_srv_url');if(su)su.value=d.srv_url||'';
    const sk=document.getElementById('cfg_srv_key');if(sk)sk.value='';
    document.getElementById('cfg_ssid').value=d.ssid||'';
    document.getElementById('cfg_pass').value='';
  }catch(e){}
}
async function scanWifi(){
  const btn = document.getElementById('btn_scan_wifi');
  if(!btn) return;
  btn.innerText = '⏳ Đang quét...';
  try {
    let d = null;
    for (let attempt = 0; attempt < 14; attempt++) {
      const res = await fetch('/api/wifi_scan',{headers:authHdr()});
      d = await res.json();
      if (res.status !== 202 && !d.scanning) break;
      await new Promise(rp => setTimeout(rp, 600));
    }
    if (d && d.ok && d.networks && d.networks.length > 0) {
      const sel = document.getElementById('wifi_select');
      sel.innerHTML = '<option value="">-- Chọn mạng (' + d.networks.length + ' Wi-Fi) --</option>';
      d.networks.forEach(net => {
        if (!net.ssid) return;
        const opt = document.createElement('option');
        opt.value = net.ssid;
        opt.innerText = `${net.ssid} (${net.rssi} dBm${net.enc ? ' 🔒' : ''})`;
        sel.appendChild(opt);
      });
      sel.style.display = 'block';
      btn.innerText = '✅ Xong!';
    } else {
      btn.innerText = '❌ Không thấy';
    }
  } catch(e) { btn.innerText = '❌ Lỗi quét'; }
  setTimeout(() => { if(btn) btn.innerText = '🔍 QUÉT WI-FI'; }, 3000);
}
function onSelectWifi(val){
  if(val){
    document.getElementById('cfg_ssid').value = val;
    document.getElementById('cfg_pass').focus();
  }
}
async function saveCfg(){
  const body=new URLSearchParams();
  body.set('url',document.getElementById('cfg_url').value.trim());
  body.set('discord',document.getElementById('cfg_discord').value.trim());
  const suEl=document.getElementById('cfg_srv_url');
  if(suEl)body.set('srv_url',suEl.value.trim());
  const skEl=document.getElementById('cfg_srv_key');
  if(skEl&&skEl.value.trim())body.set('srv_key',skEl.value.trim());
  body.set('ssid',document.getElementById('cfg_ssid').value.trim());
  const p=document.getElementById('cfg_pass').value;
  if(p)body.set('pass',p);
  const ap=document.getElementById('cfg_ap_pass');
  if(ap&&ap.value.trim())body.set('ap_pass',ap.value.trim());
  const at=document.getElementById('cfg_adm_tok');
  const newTok=(at&&at.value.trim())?at.value.trim():'';
  if(newTok)body.set('adm_tok',newTok);
  try{
    const r=await fetch('/api/config',{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded',...authHdr()},body});
    const d=await r.json();
    if(d.ok&&newTok){setGcsToken(newTok);if(at)at.value='';}
    if(d.ok&&ap)ap.value='';
    showToast(d.ok?'Đã lưu & đồng bộ cấu hình thành công!':'Lỗi: '+(d.err||r.status), d.ok?'var(--green)':'var(--red)');
    loadCfg();
  }catch(e){showToast('Không thể kết nối đến Trạm Bờ!','var(--red)');}
}
async function testDiscord(){
  try{
    const r=await fetch('/api/discord_test',{headers:authHdr()});const d=await r.json();
    if(r.status===202||d.queued) showToast('Đã xếp hàng gửi test Discord (Core 0)...','var(--cyan)');
    else showToast(d.ok?'Đã gửi thông báo Discord!':'Lỗi gửi Discord: '+(d.err||'Kiểm tra Wi-Fi'), d.ok?'var(--green)':'var(--red)');
  }catch(e){showToast('Lỗi gọi API Trạm Bờ','var(--red)');}
}
loadCfg();

// --- DPR-Aware Dynamic Canvas Helper ---
function getDprCtx(canvas){
  const dpr=window.devicePixelRatio||1;
  const rect=canvas.getBoundingClientRect();
  if(rect.width<10||rect.height<10)return null;
  const reqW=Math.round(rect.width*dpr), reqH=Math.round(rect.height*dpr);
  if(canvas.width!==reqW||canvas.height!==reqH){canvas.width=reqW;canvas.height=reqH;}
  const ctx=canvas.getContext('2d');
  ctx.save();ctx.scale(dpr,dpr);
  return {ctx, w:rect.width, h:rect.height};
}
function constrain(v,min,max){return Math.max(min,Math.min(max,v));}

// --- Canvas 1: Horizon & Attitude Gyro ---
const hzC=document.getElementById('horizonCanvas');
let curRoll=0, curPitch=0, curHdg=0, curTgtHdg=0;
function drawHorizon(roll,pitch,hdg){
  curRoll=roll; curPitch=pitch; curHdg=hdg;
  const dc=getDprCtx(hzC);if(!dc)return;
  const {ctx,w,h}=dc;const cx=w/2,cy=h/2;
  try{
    ctx.clearRect(0,0,w,h);
    ctx.save();
    ctx.translate(cx,cy);
    ctx.rotate(-roll*Math.PI/180);
    const pY=constrain(pitch*1.2,-h*0.4,h*0.4);
    ctx.fillStyle='#0f2b48';ctx.fillRect(-w,-h-pY,w*2,h);
    ctx.fillStyle='#041b2f';ctx.fillRect(-w,-pY,w*2,h*2);
    ctx.strokeStyle='#00f5d4';ctx.lineWidth=2;
    ctx.beginPath();ctx.moveTo(-w,-pY);ctx.lineTo(w,-pY);ctx.stroke();
    ctx.strokeStyle='rgba(255,255,255,0.4)';ctx.lineWidth=1;
    [-20,-10,10,20].forEach(d=>{const y=-pY-(d*1.2);ctx.beginPath();ctx.moveTo(-18,y);ctx.lineTo(18,y);ctx.stroke();});
    ctx.restore();
    ctx.strokeStyle='#ffd166';ctx.lineWidth=2.5;
    ctx.strokeRect(cx-26,cy-4,14,8);ctx.strokeRect(cx+12,cy-4,14,8);
    ctx.strokeStyle='#fff';ctx.lineWidth=2;
    ctx.beginPath();ctx.moveTo(cx-12,cy);ctx.lineTo(cx+12,cy);ctx.stroke();
    ctx.fillStyle='#00f5d4';ctx.beginPath();ctx.arc(cx,cy,3,0,Math.PI*2);ctx.fill();
  }finally{ctx.restore();}
}

// --- Canvas 1B: 3-Sonar Tactical Radar ---
const radC=document.getElementById('radarCanvas');
let curDF=0, curDL=0, curDR=0;
function drawRadar(df,dl,dr,hdg,tgthdg){
  curDF=df;curDL=dl;curDR=dr;curHdg=hdg;curTgtHdg=tgthdg;
  const dc=getDprCtx(radC);if(!dc)return;
  const {ctx,w,h}=dc;const cx=w/2,cy=h/2+6,R=Math.min(w,h)*0.41;
  try{
    ctx.clearRect(0,0,w,h);
    // Rings: 60cm, 150cm, 300cm
    [{f:0.25,c:'rgba(255,71,87,0.45)',l:'60cm'},{f:0.55,c:'rgba(255,209,102,0.35)',l:'1.5m'},{f:1.0,c:'rgba(0,245,212,0.28)',l:'3.0m'}].forEach(rg=>{
      ctx.strokeStyle=rg.c;ctx.lineWidth=1;
      ctx.beginPath();ctx.arc(cx,cy,R*rg.f,0,Math.PI*2);ctx.stroke();
      ctx.fillStyle='rgba(148,163,184,0.75)';ctx.font='10px monospace';
      ctx.fillText(rg.l,cx+4,cy-R*rg.f+10);
    });
    // Compass letters
    ctx.fillStyle='#00f5d4';ctx.font='bold 11px monospace';
    ctx.fillText('B(N)',cx-12,cy-R-4);ctx.fillText('Đ(E)',cx+R+4,cy+4);
    ctx.fillText('T(W)',cx-R-28,cy+4);ctx.fillText('N(S)',cx-12,cy+R+12);

    // Target Heading dashed vector
    if(tgthdg>0){
      const ta=(tgthdg-90)*Math.PI/180;
      ctx.save();ctx.setLineDash([4,4]);ctx.strokeStyle='#ffd166';ctx.lineWidth=1.8;
      ctx.beginPath();ctx.moveTo(cx,cy);ctx.lineTo(cx+Math.cos(ta)*R*0.92,cy+Math.sin(ta)*R*0.92);ctx.stroke();
      ctx.restore();
    }
    // Boat Heading vector
    const ha=(hdg-90)*Math.PI/180;
    ctx.strokeStyle='#00f5d4';ctx.lineWidth=2.5;
    ctx.beginPath();ctx.moveTo(cx,cy);ctx.lineTo(cx+Math.cos(ha)*R*0.85,cy+Math.sin(ha)*R*0.85);ctx.stroke();

    // Sonar Beams (Front=up -90d, Left=-150d, Right=-30d relative to boat heading -> draw relative to screen up OR fixed boat frame top=bow)
    const drawBeam=(angDeg,distCm,lbl)=>{
      const ang=(angDeg)*Math.PI/180;
      const spread=0.32;
      const col=(distCm>0&&distCm<=60)?'rgba(255,71,87,0.45)':((distCm>0&&distCm<=150)?'rgba(255,209,102,0.35)':'rgba(6,214,160,0.22)');
      const rr=(distCm>0)?constrain(distCm/300,0.12,1.0)*R:R*0.95;
      ctx.fillStyle=col;
      ctx.beginPath();ctx.moveTo(cx,cy);ctx.arc(cx,cy,rr,ang-spread,ang+spread);ctx.closePath();ctx.fill();
      if(distCm>0){
        ctx.strokeStyle=(distCm<=60)?'#ff4757':((distCm<=150)?'#ffd166':'#06d6a0');
        ctx.lineWidth=2.5;
        ctx.beginPath();ctx.arc(cx,cy,rr,ang-spread,ang+spread);ctx.stroke();
      }
      ctx.fillStyle='#f8fafc';ctx.font='bold 10px monospace';
      const lx=cx+Math.cos(ang)*(R*0.62)-16, ly=cy+Math.sin(ang)*(R*0.62);
      ctx.fillText(`${lbl}:${distCm>0?distCm.toFixed(0):'--'}`,lx,ly);
    };
    drawBeam(-90, df, 'T');
    drawBeam(-155, dl, 'Tr');
    drawBeam(-25, dr, 'P');

    // Center boat marker
    ctx.fillStyle='#ffd166';ctx.beginPath();ctx.arc(cx,cy,5,0,Math.PI*2);ctx.fill();
  }finally{ctx.restore();}
}

// --- Canvas 2: Water Depth Column & Winch Probe ---
const dpC=document.getElementById('depthCanvas');
let curDep=0, curStage=0;
function drawDepth(depthM,stage){
  curDep=depthM; curStage=stage;
  const dc=getDprCtx(dpC);if(!dc)return;
  const {ctx,w,h}=dc;
  try{
    ctx.clearRect(0,0,w,h);
    const g=ctx.createLinearGradient(10,0,w-20,0);
    g.addColorStop(0,'#00f5d4');g.addColorStop(0.45,'#00bbf9');g.addColorStop(1,'#0c1b33');
    ctx.fillStyle=g;ctx.fillRect(10,22,w-20,26);
    ctx.strokeStyle='rgba(255,255,255,0.2)';ctx.lineWidth=1;ctx.strokeRect(10,22,w-20,26);
    ctx.fillStyle='rgba(255,255,255,0.7)';ctx.font='10px monospace';
    const getX=d=>10+constrain(d/2.0,0,1)*(w-20);
    [{d:0.0,l:'0m'},{d:0.3,l:'MẶT 0.3m'},{d:1.0,l:'GIỮA 1.0m'},{d:1.8,l:'ĐÁY 1.8m'},{d:2.0,l:'2m'}].forEach(m=>{
      const x=getX(m.d);ctx.fillRect(x,18,1.5,34);ctx.fillText(m.l,x-12,14);
    });
    const probeX=getX(depthM);
    ctx.fillStyle='#ff4757';ctx.beginPath();ctx.arc(probeX,35,8,0,Math.PI*2);ctx.fill();
    ctx.strokeStyle='#fff';ctx.lineWidth=2;ctx.stroke();
    ctx.fillStyle='#fff';ctx.font='bold 11px monospace';
    ctx.fillText(`Lồng: ${depthM.toFixed(2)}m`,Math.max(12,probeX-30),72);
  }finally{ctx.restore();}
}

// --- Canvas 3: Virtual Touch Joystick ---
const jp=document.getElementById('joyCanvas'),jctx=jp.getContext('2d');
let jDrag=false,jx=0,jy=0,lastJoySend=0;
function drawJoyPad(nx,ny){
  const cx=jp.width/2,cy=jp.height/2,rMax=jp.width/2-18;
  jctx.clearRect(0,0,jp.width,jp.height);
  jctx.strokeStyle='rgba(0,245,212,0.25)';jctx.lineWidth=1.5;
  jctx.beginPath();jctx.arc(cx,cy,rMax*0.5,0,Math.PI*2);jctx.stroke();
  jctx.beginPath();jctx.arc(cx,cy,rMax,0,Math.PI*2);jctx.stroke();
  jctx.beginPath();jctx.moveTo(cx-rMax,cy);jctx.lineTo(cx+rMax,cy);
  jctx.moveTo(cx,cy-rMax);jctx.lineTo(cx,cy+rMax);jctx.stroke();
  const kx=cx+nx*rMax,ky=cy-ny*rMax;
  jctx.strokeStyle='rgba(0,245,212,0.75)';jctx.lineWidth=2.5;
  jctx.beginPath();jctx.moveTo(cx,cy);jctx.lineTo(kx,ky);jctx.stroke();
  jctx.fillStyle='#06d6a0';jctx.beginPath();jctx.arc(kx,ky,17,0,Math.PI*2);jctx.fill();
  jctx.strokeStyle='#fff';jctx.lineWidth=2;jctx.stroke();
}
drawJoyPad(0,0);

let joyInFlight=false;
function sendJoyVec(nx,ny,force){
  const now=Date.now();
  if(!force && (joyInFlight || now-lastJoySend<90))return;
  lastJoySend=now;
  const m=Math.round(ny*255*gearScale),r=Math.round(90+nx*45);
  document.getElementById('joy_text').innerText=`L298N PWM: ${m} | Bánh lái: ${r}° | Cấp số: ${Math.round(gearScale*100)}%`;
  joyInFlight=true;
  fetch(`/api/cmd?m=${m}&r=${r}`,{method:'POST',headers:authHdr()}).catch(()=>{}).finally(()=>{joyInFlight=false;});
}
function handleJoyMove(clientX,clientY){
  const rect=jp.getBoundingClientRect(),cx=rect.width/2,cy=rect.height/2,rMax=rect.width/2-18;
  let dx=clientX-rect.left-cx,dy=cy-(clientY-rect.top);
  const dist=Math.hypot(dx,dy);
  if(dist>rMax){dx=(dx/dist)*rMax;dy=(dy/dist)*rMax;}
  jx=dx/rMax;jy=dy/rMax;
  drawJoyPad(jx,jy);sendJoyVec(jx,jy,false);
}
function resetJoy(){if(!jDrag)return;jDrag=false;jx=0;jy=0;drawJoyPad(0,0);sendJoyVec(0,0,true);}
jp.addEventListener('pointerdown',e=>{jDrag=true;try{jp.setPointerCapture(e.pointerId);}catch(err){}handleJoyMove(e.clientX,e.clientY);});
jp.addEventListener('pointermove',e=>{if(jDrag)handleJoyMove(e.clientX,e.clientY);});
jp.addEventListener('pointerup',resetJoy);
jp.addEventListener('pointercancel',resetJoy);

// --- Canvas 4: 4-Channel Telemetry Sparkline ---
const hist=[];
const chC=document.getElementById('chartCanvas');
function drawChart(){
  const dc=getDprCtx(chC);if(!dc)return;
  const {ctx,w,h}=dc;
  try{
    ctx.clearRect(0,0,w,h);
    if(hist.length<2)return;
    const plot=(arr,min,max,col)=>{
      ctx.beginPath();ctx.strokeStyle=col;ctx.lineWidth=2;
      arr.forEach((v,i)=>{
        const x=(i/(arr.length-1))*(w-16)+8;
        const y=h-8-constrain((v-min)/(max-min),0,1)*(h-16);
        if(i===0)ctx.moveTo(x,y);else ctx.lineTo(x,y);
      });
      ctx.stroke();
    };
    plot(hist.map(x=>x.ph||0),0,14,'#06d6a0');
    plot(hist.map(x=>x.temp||0),0,45,'#00bbf9');
    plot(hist.map(x=>x.bat||0),9,14,'#ffd166');
    plot(hist.map(x=>x.dist||0),0,300,'#ff4757');
  }finally{ctx.restore();}
}
function dlCsv(){
  let csv='ThoiGian,Seq,pH,DO_mgL,TDS_ppm,EC_uScm,NTU,NhietNuoc_C,Pin_V,Dong_A,CongSuat_W,DistMin_cm,Roll,Pitch\n';
  hist.forEach(d=>{csv+=`${d.ts},${d.seq},${d.ph},${d.do},${d.tds},${d.ec},${d.ntu},${d.temp},${d.bat},${d.amp},${d.watt},${d.dist},${d.roll},${d.pitch}\n`;});
  const a=document.createElement('a');
  a.href=URL.createObjectURL(new Blob([csv],{type:'text/csv;charset=utf-8;'}));
  a.download='USV_Aqua_Telemetry.csv';a.click();
}

window.addEventListener('resize',()=>{
  drawHorizon(curRoll,curPitch,curHdg);
  drawRadar(curDF,curDL,curDR,curHdg,curTgtHdg);
  drawDepth(curDep,curStage);
  drawChart();
});

const hwDefs=[
  {b:1,n:'Nhiệt DS18B20'},{b:2,n:'Cảm biến pH'},{b:4,n:'Cảm biến TDS'},
  {b:8,n:'Độ đục NTU'},{b:16,n:'Dòng ACS712'},{b:32,n:'Đo Pin LiPo'},
  {b:64,n:'IMU MPU6050'},{b:128,n:'La bàn GY271'},{b:256,n:'LoRa SX1278'},
  {b:512,n:'SIM 4G A7680'},{b:1024,n:'GPS NEO-6M'},{b:2048,n:'3x Sonar HC-SR04'},
  {b:4096,n:'Solar Pin Mặt Trời'},{b:8192,n:'Mạch Tăng Áp Boost'},
  {b:16384,n:'DHT11'},{b:32768,n:'LiDAR 360'}
];

let pollInFlight=false, lastAiPollMs=0;
async function pollTelemetryLoop(){
  if(pollInFlight)return;
  pollInFlight=true;
  try{
    const r=await fetch('/api/telemetry');const d=await r.json();
    window.gcsLatestTelemetry=d;
    d.ts=new Date().toLocaleTimeString();hist.push(d);if(hist.length>50)hist.shift();
    const m=d.hwm||0, adf=d.adf||0, f2=d.flags2||0, bf=d.s3_bflags||0;

    // Header Badges & Pulse
    document.getElementById('pulseDot').style.background=d.online?(d.alr?'var(--amber)':'var(--green)'):'var(--red)';
    const lpTag=['TURBO 500k','SF7 250k','SF8','SF9','SF10'][(d.lora_prof??0)]||'TURBO 500k';
    document.getElementById('badge_lora').innerText=`📡 LORA:${d.rssi}dB(${(d.snr||0).toFixed(1)}) ${lpTag} ${d.lora_pwr||20}dBm`;
    document.getElementById('badge_lora').className='badge '+(d.online?(d.rssi>=-85?'green':'amber'):'red');
    document.getElementById('badge_wifi').innerText=d.sta?`📶 STA:${d.ip}`:(d.sta_cool?'📶 AP(MÁT)':'📶 AP:192.168.4.1');
    document.getElementById('badge_bat').innerText=`🔋 ${(d.bat||0).toFixed(1)}V (${d.batpct||0}%)`;
    const gcst=d.gcst||0;
    const bt=document.getElementById('badge_temp');
    if(bt){bt.innerText=`🌡️ GCS:${gcst.toFixed(0)}°C (${d.cpu_mhz||160}MHz)`;bt.className='badge '+(gcst>=72?'red':(gcst>=62?'amber':'cyan'));}
    document.getElementById('badge_gps').innerText=`🛰️ GPS:${d.sats||0}SV`;
    document.getElementById('header_status').innerText=d.online?
      `LIVE #${d.seq} (${d.src}) | GCS Boot #${d.boot||0} | Up ${Math.round((d.uptime||0)/60)}p`:'MẤT KẾT NỐI PHAO LORA!';

    // Alert Banner + Multi-tone Audio Beep Sync
    const alrBanner=document.getElementById('alertBanner');
    let alerts=[];
    if(!d.online) alerts.push('MẤT SÓNG LORA PHAO USV');
    if(bf&8) alerts.push('RÒ NƯỚC KHOANG IP67!');
    if(bf&16) alerts.push('PIN <30%: ĐÃ NGẮT CAM');
    if((m&2048)&&(d.dist||0)>0&&(d.dist||0)<=60) alerts.push(`VẬT CẢN GẦN ${d.dist.toFixed(0)}cm!`);
    if(adf>0) alerts.push(`VƯỢT DẢI ADC (0x${adf.toString(16)})`);
    if(d.alr&2) alerts.push('PIN YẾU!');
    if(alerts.length>0){
      alrBanner.className='alert-bar show';
      document.getElementById('alertText').innerText='⚠️ '+alerts.join(' · ');
      const nowT=Date.now();
      if(soundEnabled && nowT-lastBeepMs>4500){
        lastBeepMs=nowT;
        if(bf&8){playTone(1240,0.14);setTimeout(()=>playTone(1240,0.18),170);}
        else if(!d.online){playTone(540,0.22);setTimeout(()=>playTone(440,0.22),260);}
        else{playTone(980,0.14);setTimeout(()=>playTone(760,0.14),160);}
      }
    }else{
      alrBanner.className='alert-bar';
    }

    // Gyro & Radar
    drawHorizon(d.roll||0,d.pitch||0,d.hdg||0);
    document.getElementById('txt_gyro').innerText=`Roll: ${(d.roll||0).toFixed(1)}° | Pitch: ${(d.pitch||0).toFixed(1)}°`;
    document.getElementById('txt_hdg').innerText=`${(d.hdg||0).toFixed(0)}°`;
    document.getElementById('txt_tgthdg').innerText=`${(d.tgthdg||0).toFixed(0)}°`;
    document.getElementById('txt_spd').innerText=`${(d.spd||0).toFixed(1)} km/h`;
    document.getElementById('txt_homed').innerText=`${(d.homed||0).toFixed(1)} m`;

    const dF=d.dist_f||0, dL=d.dist_l||0, dR=d.dist_r||0;
    drawRadar(dF,dL,dR,d.hdg||0,d.tgthdg||0);
    document.getElementById('rad_f').innerText=dF>0?dF.toFixed(0)+'cm':'--';
    document.getElementById('rad_l').innerText=dL>0?dL.toFixed(0)+'cm':'--';
    document.getElementById('rad_r').innerText=dR>0?dR.toFixed(0)+'cm':'--';
    const rthOn=(f2&1)!==0, ancOn=(f2&256)!==0, hdgOn=(f2&512)!==0;
    document.getElementById('txt_radar_mode').innerText=rthOn?'RTH HOME':(ancOn?'NEO ẢO':(hdgOn?'GIỮ HƯỚNG':'LÁI TAY'));

    // Highlight Live Mode Buttons & Gear
    if(typeof d.gear==='number'){
      gearScale=(d.gear===0)?0.60:((d.gear===2)?1.0:0.82);
      [0,1,2].forEach(i=>{const el=document.getElementById('g'+i);if(el)el.className='gear-btn'+(i===d.gear?' act':'');});
    }
    const setAct=(id,on)=>{const el=document.getElementById(id);if(el)el.classList.toggle('btn-act',!!on);};
    setAct('btn_anc',ancOn); setAct('btn_rth',rthOn); setAct('btn_hdg',hdgOn);
    setAct('btn_auto3',d.auto||(d.stage>0&&d.stage<10));
    setAct('btn_obs',(bf&2)!==0);
    document.getElementById('joy_src').innerText='Nguồn: '+(d.src||'IDLE');

    // Depth & Water Matrix
    drawDepth(d.dep||0,d.stage||0);
    document.getElementById('txt_stage').innerText=`Độ sâu: ${(d.dep||0).toFixed(2)}m (Tầng ${d.stage||0})`;
    document.getElementById('val_ph').innerText=(m&2)?d.ph.toFixed(2):'CHƯA CẮM';
    document.getElementById('sub_ph').innerText=(d.do>0)?`DO: ${d.do.toFixed(2)} mg/L`:((m&2)?'DO: --':'GPIO 7');
    document.getElementById('val_tds').innerText=(m&4)?d.tds.toFixed(0)+' ppm':'CHƯA CẮM';
    document.getElementById('sub_ec').innerText=(m&4)?`EC: ${d.ec.toFixed(0)} µS/cm`:'GPIO 4';
    document.getElementById('val_ntu').innerText=(m&8)?d.ntu.toFixed(0)+' NTU':'CHƯA CẮM';
    document.getElementById('sub_ntu').innerText=(m&8)?(d.ntu<=50?'Nước trong':'Nước đục'):'GPIO 5';
    document.getElementById('val_temp').innerText=(m&1)?d.temp.toFixed(1)+'°C':'CHƯA CẮM';
    document.getElementById('sub_temp').innerText=`S3:${(d.s3t||0).toFixed(0)}° | GCS:${(d.gcst||0).toFixed(0)}°`;

    let qtxt=(d.qcvn_cls&&d.qcvn!=='--')?(`QCVN 08:2023 MỨC ${d.qcvn} (${d.qcvn_cls}) · VN-WQI: ${d.wqi||0}`):'QCVN 08:2023/BTNMT - Đang chờ dữ liệu...';
    let qcol='var(--green)';
    if(d.qcvn==='D'||(d.wqi>0&&d.wqi<51)) qcol='var(--red)';
    else if(d.qcvn==='C'||d.qcvn==='B'||(d.wqi>=51&&d.wqi<91)) qcol='var(--amber)';
    document.getElementById('qcvn_badge').innerText=`QCVN ${d.qcvn||'--'} · WQI ${d.wqi||0}`;
    document.getElementById('qcvn_banner').innerText=qtxt;
    document.getElementById('qcvn_banner').style.color=qcol;

    // Power & Distance
    const pwrNames=['BÌNH THƯỜNG','SẠC SOLAR','SOLAR ĐẦY','BOOST BẬT','SOLAR ECO','RTH PIN YẾU','NGẮT TIER 3','NÉ VẬT CẢN'];
    document.getElementById('txt_power_mode').innerText=pwrNames[d.pwrst||0]||'Sẵn Sàng';
    document.getElementById('val_bat').innerText=(m&32)?d.bat.toFixed(2)+' V':'--';
    document.getElementById('sub_bat').innerText=(m&32)?`Pin: ${d.batpct}% (${d.cells||3}S)`:'GPIO 3';
    const showAmp=(d.samp!==undefined&&d.samp<-0.15)?d.samp:(d.amp||0);
    document.getElementById('val_amp').innerText=(m&16)?showAmp.toFixed(2)+' A':'--';
    document.getElementById('sub_bst').innerText=(m&8192)?`Boost: ${(d.bstv||0).toFixed(1)}V`:'Boost: Chưa đo';
    const solW=(d.solw!==undefined)?d.solw:0.0;
    document.getElementById('val_sol').innerText=(m&4096)?solW.toFixed(1)+' W':'0.0 W';
    document.getElementById('sub_sol').innerText=(m&4096)?`V_sol: ${(d.solv||0).toFixed(1)}V`:'Chưa sạc Solar';
    const distCm=d.dist||0;
    document.getElementById('val_dist').innerText=(m&2048&&distCm>0)?(distCm>=100?(distCm/100).toFixed(2)+'m':distCm.toFixed(0)+'cm'):'--';
    document.getElementById('val_dist').style.color=(m&2048&&distCm>0&&distCm<=60)?'var(--red)':((m&2048&&distCm>0&&distCm<=150)?'var(--amber)':'#fff');
    document.getElementById('sub_dist').innerText=(m&2048)?`T:${dF>0?dF.toFixed(0):'--'} Tr:${dL>0?dL.toFixed(0):'--'} P:${dR>0?dR.toFixed(0):'--'}cm`:'Chưa cắm Sonar';
    document.getElementById('val_watt').innerText=(m&16&&m&32)?d.watt.toFixed(1)+' W':'--';
    document.getElementById('val_rtt').innerText=(d.rtt>0)?d.rtt+' ms':'--';
    document.getElementById('sub_wh').innerText=`Cân bằng: ${(solW-(d.watt||0)).toFixed(1)}W`;
    document.getElementById('sub_age').innerText=`Tuổi gói: ${d.age||0}ms`;

    // Tab 2: 16 Hardware Nodes + ADC Bars + Dual-MCU Board Diag
    let okCnt=0,hwHtml='';
    hwDefs.forEach(h=>{
      const ok=(m&h.b)!==0, flt=(adf&h.b)!==0;if(ok)okCnt++;
      hwHtml+=`<div class="hw-node ${ok?'ok':(flt?'warn':'err')}"><span>${h.n}</span><span>${ok?'OK':(flt?'VƯỢT DẢI':'CHƯA CẮM')}</span></div>`;
    });
    document.getElementById('hw_nodes').innerHTML=hwHtml;
    document.getElementById('hw_summary').innerText=`${okCnt}/16 LINH KIỆN HOẠT ĐỘNG`;
    const camBadge=document.getElementById('gcsCamAiBadge');
    if(camBadge && d.cam_ai){
      const ca=d.cam_ai, clsNames=['NƯỚC SẠCH','TẢO NỞ HOA','ĐỤC BÙN','VÁNG DẦU/RÁC','THIẾU SÁNG','NGƯỜI (SAR)'];
      camBadge.innerText=ca.ok?(`AI: ${clsNames[ca.class]||'NƯỚC SẠCH'} | Tảo:${ca.algae}% Bùn:${ca.mud}% Dầu:${ca.oil}% Rác:${ca.debris}%`):'AI: CHỜ ESP32-CAM';
      camBadge.className='badge '+(ca.ok?(ca.anomaly?'red':(ca.class===0?'green':'amber')):'cyan');
    }

    const adcCh=[
      {n:'pH PH-4502C (G7)',mv:d.ph_mv||0,flt:(adf&2)!==0},
      {n:'TDS Tổng Khoáng (G4)',mv:d.tds_mv||0,flt:(adf&4)!==0},
      {n:'Độ Đục NTU (G5)',mv:d.ntu_mv||0,flt:(adf&8)!==0},
      {n:'Dòng ACS712 (G8)',mv:d.acs_mv||0,flt:(adf&16)!==0},
      {n:'Chia Áp Pin (G3)',mv:d.bat_mv||0,flt:(adf&32)!==0}
    ];
    let adcHtml='';
    adcCh.forEach(c=>{
      const pct=constrain((c.mv/3300)*100,0,100);
      const col=c.flt?'var(--red)':(c.mv>=3050?'var(--amber)':'var(--cyan)');
      adcHtml+=`<div class="adc-row"><div class="adc-top"><span>${c.n}</span><span style="color:${col}">${c.mv} mV ${c.flt?'(KẸT TRẦN!)':''}</span></div><div class="adc-bg"><div class="adc-fill" style="width:${pct}%;background:${col}"></div></div></div>`;
    });
    document.getElementById('adc_bars').innerHTML=adcHtml;
    const afB=document.getElementById('adc_fault_badge');
    afB.innerText=adf?`LỖI ADC 0x${adf.toString(16)}`:'ADC 5 KÊNH OK';
    afB.className='badge '+(adf?'red':'green');

    const cells=d.cells||3, pwm=(bf>>8)&0xFF;
    const kv=(k,v,c)=>`<div class="kv-row"><span style="color:var(--sub)">${k}</span><b style="color:${c||'#fff'}">${v}</b></div>`;
    document.getElementById('board_diag').innerHTML=
      kv('S3 Heap / Chip Temp',`${Math.round((d.s3_heap||0)/1024)} KB | ${(d.s3t||0).toFixed(1)}°C`,'var(--cyan)')+
      kv('S3 Motor PWM / Pin Cell',`${pwm} PWM | ${cells}S | OTA:${(bf&1)?'ON':'OFF'}`,'var(--green)')+
      kv('S3 Né Cản / Solar Eco',`${(bf&2)?'BẬT':'TẮT'} | ${(bf&4)?'ECO BẬT':'ECO TẮT'}`,'var(--amber)')+
      kv('GCS Heap / Chip Temp',`${Math.round((d.heap||0)/1024)} KB | ${(d.gcst||0).toFixed(1)}°C`,'var(--cyan)')+
      kv('GCS Boot / Uptime / SW4',`#${d.boot||0} | ${d.uptime||0}s | ${d.sw4c?'LOCK DIO0':'OK'}`,'#fff')+
      kv('4 Nút G32/G33/G25/G26',`${d.btn1_ok?'OK':'!'}/${d.btn2_ok?'OK':'!'}/${d.btn3_ok?'OK':'!'}/${d.btn4_ok?'OK':'!'} | Joy:${d.joy?'OK':'NO'}`,'var(--green)')+
      kv('LoRa CRC / Rec / RTT',`${d.lcrc||0} | ${d.lrec||0} | ${d.rtt||0} ms`,'var(--amber)')+
      kv('Google Sheets HTTP/OK/Err',`${d.gsstat} | ${d.gspush}/${d.gsfail}`,'var(--cyan)');

    document.getElementById('cloud_info').innerText=
      `Google Sheets: HTTP ${d.gsstat} | Đã gửi: ${d.gspush} | Lỗi: ${d.gsfail} | GCS Heap: ${Math.round((d.heap||0)/1024)}KB | IP: ${d.sta?d.ip:'192.168.4.1'}`;

    // Tab 4: 3-Layer Table & Stream Log
    if(d.prf){
      const updateRow=(prefix,layer)=>{
        const stEl=document.getElementById(prefix+'_st'),phEl=document.getElementById(prefix+'_ph'),
              tdsEl=document.getElementById(prefix+'_tds'),ntuEl=document.getElementById(prefix+'_ntu'),
              tEl=document.getElementById(prefix+'_temp'),doEl=document.getElementById(prefix+'_do'),
              evEl=document.getElementById(prefix+'_eval');
        if(!layer||!layer.v){
          if(stEl)stEl.innerHTML='<span style="color:var(--sub)">Chờ đo</span>';
          [phEl,tdsEl,ntuEl,tEl,doEl].forEach(e=>{if(e)e.innerText='--';});
          if(evEl)evEl.innerText='Chưa có mẫu';
        }else{
          if(stEl)stEl.innerHTML='<span style="color:var(--green)">✅ Đã đo</span>';
          if(phEl){phEl.innerText=layer.ph.toFixed(2);phEl.style.color=(layer.ph<6.5||layer.ph>8.5)?'var(--amber)':'var(--green)';}
          if(tdsEl)tdsEl.innerText=layer.tds.toFixed(0)+' ppm';
          if(ntuEl)ntuEl.innerText=layer.ntu.toFixed(0)+' NTU';
          if(tEl)tEl.innerText=layer.t.toFixed(1)+'°C';
          if(doEl)doEl.innerText=layer.do.toFixed(2)+' mg/L';
          if(evEl)evEl.innerText=(layer.ntu>100)?'Đục bùn đáy':((layer.ph<6.0)?'Axit nhẹ':((layer.do<3.0)?'Thiếu oxy':'Bình thường'));
        }
      };
      updateRow('prf_s',d.prf.s);updateRow('prf_m',d.prf.m);updateRow('prf_b',d.prf.b);
      const stratEl=document.getElementById('strat_detail');
      if(stratEl && d.prf.s && d.prf.s.v && d.prf.b && d.prf.b.v){
        const dt=(d.prf.s.t-d.prf.b.t).toFixed(1),dtds=(d.prf.b.tds-d.prf.s.tds).toFixed(0);
        stratEl.innerHTML=`• Chênh lệch nhiệt mặt - đáy: <b>ΔT=${dt}°C</b> (${Math.abs(dt)>3?'Cảnh báo sốc nhiệt!':'Bình thường'}).<br>`+
          `• Chênh lệch khoáng đáy - mặt: <b>ΔTDS=${dtds} ppm</b> | DO đáy: <b>${d.prf.b.do.toFixed(2)} mg/L</b>.`;
      }
    }

    const tbody=document.getElementById('live_log_body');
    if(tbody && d.seq && (liveLogs.length===0 || liveLogs[0].seq!==d.seq)){
      liveLogs.unshift(d);if(liveLogs.length>30)liveLogs.pop();
      const qCol=(d.wqi>=75)?'var(--green)':((d.wqi>=50)?'var(--amber)':'var(--red)');
      const rowHtml=`<tr><td>${d.ts}</td><td style="color:var(--cyan)">#${d.seq}</td>`+
        `<td style="font-weight:700;color:${(d.ph<6.5||d.ph>8.5)?'var(--amber)':'var(--green)'}">${(m&2)?d.ph.toFixed(2):'--'}</td>`+
        `<td>${(m&2)?d.do.toFixed(2):'--'}</td><td>${(m&4)?d.tds.toFixed(0):'--'}</td>`+
        `<td>${(m&8)?d.ntu.toFixed(0):'--'}</td><td>${(m&1)?d.temp.toFixed(1)+'°C':'--'}</td>`+
        `<td>${(m&32)?d.bat.toFixed(2)+'V':'--'}</td><td>${(m&2048&&distCm>0)?distCm.toFixed(0)+'cm':'--'}</td>`+
        `<td>${(d.dep||0).toFixed(2)}m</td><td>${d.sats||0}</td><td style="color:${qCol}">WQI ${d.wqi}</td></tr>`;
      tbody.insertAdjacentHTML('afterbegin',rowHtml);
      while(tbody.rows.length>30)tbody.deleteRow(tbody.rows.length-1);
    }

    // Periodic AI QCVN consult (every 5s)
    const nowMs=Date.now();
    if(nowMs-lastAiPollMs>5000){
      lastAiPollMs=nowMs;
      fetch('/api/ai_consult').then(x=>x.json()).then(ai=>{
        const el=document.getElementById('ai_advice');
        if(el&&ai&&ai.diagnostics) el.textContent=`🤖 ${ai.risk_level}: ${ai.diagnostics.join(' ')}`;
      }).catch(()=>{});
    }

    drawChart();
  }catch(e){}finally{
    pollInFlight=false;
    setTimeout(pollTelemetryLoop,document.hidden?1500:220);
  }
}
pollTelemetryLoop();
</script>
<div id="gcsCamModal" style="display:none;position:fixed;inset:0;z-index:999;background:rgba(2,6,23,0.88);backdrop-filter:blur(6px);padding:16px;overflow:auto">
  <div style="max-width:680px;margin:20px auto;background:#0f172a;border:1px solid #0ea5e9;border-radius:14px;padding:14px">
    <div style="display:flex;justify-content:space-between;align-items:center;margin-bottom:8px;flex-wrap:wrap;gap:6px">
      <b style="color:#38bdf8;font-size:0.9rem">📷 ESP32-CAM &amp; AI VISION (BỜ · BIỂN · DƯỚI NƯỚC)</b>
      <span id="gcsCamAiBadge" class="badge cyan">AI: CHỜ ESP32-CAM</span>
      <button onclick="closeGcsCamModal()" class="btn-red" style="padding:4px 10px">ĐÓNG</button>
    </div>
    <div style="display:flex;gap:6px;margin-bottom:8px">
      <input id="gcsCamUrlInp" placeholder="http://192.168.4.20:81/stream" style="margin-top:0">
      <button onclick="saveGcsCamUrl()" class="btn-green" style="white-space:nowrap">LƯU URL</button>
      <button onclick="toggleGcsCamSnap()" class="btn-cyan" style="white-space:nowrap">SNAPSHOT</button>
      <button onclick="location.href='/3d'" class="btn-blue" style="white-space:nowrap">MỞ AI 3D FULL</button>
    </div>
    <img id="gcsCamImg" alt="ESP32-CAM" style="width:100%;max-height:360px;object-fit:contain;background:#020617;border-radius:10px;border:1px solid #1e293b">
    <div style="display:flex;gap:6px;margin-top:8px;flex-wrap:wrap">
      <button onclick="ctrlCam('speed_preset',0)" class="btn-green">⚡ 30FPS QVGA</button>
      <button onclick="ctrlCam('speed_preset',1)" class="btn-cyan">🎬 25FPS HVGA</button>
      <button onclick="ctrlCam('speed_preset',2)">🔍 HD VGA</button>
      <button onclick="ctrlCam('led',140)" class="btn-amber">FLASH BẬT</button>
      <button onclick="ctrlCam('led',0)">FLASH TẮT</button>
      <button onclick="ctrlCam('auto_flash',1)" class="btn-green">✨ AUTO-FLASH</button>
      <button onclick="ctrlCam('underwater',1)" class="btn-cyan">DƯỚI NƯỚC ON</button>
      <button onclick="ctrlCam('underwater',0)">MẶT NƯỚC / BỜ</button>
      <button onclick="triggerSarAlert()" class="btn-red">🚨 CỨU HỘ + CÒI</button>
    </div>
  </div>
</div>
<script>
let gcsCamTimer=null,gcsCamSnap=false;
async function openGcsCamModal(){
  if(window.OmniVisionAI){
    window.OmniVisionAI.configure({
      getTelemetry:()=>window.gcsLatestTelemetry||{},
      onToast:(m)=>showToast(m,'var(--cyan)')
    });
    if(typeof window.OmniVisionAI.openModal==='function'){window.OmniVisionAI.openModal();return;}
  }
  document.getElementById('gcsCamModal').style.display='block';
  let u=localStorage.getItem('usv_cam_url')||'http://192.168.4.20:81/stream';
  try{const r=await fetch('/api/cam_config',{headers:authHdr()});if(r.ok){const j=await r.json();if(j.url){u=j.url;localStorage.setItem('usv_cam_url',u);}}}catch(_){}
  document.getElementById('gcsCamUrlInp').value=u;applyGcsCam(u);
}
function closeGcsCamModal(){if(gcsCamTimer){clearInterval(gcsCamTimer);gcsCamTimer=null;}document.getElementById('gcsCamImg').removeAttribute('src');document.getElementById('gcsCamModal').style.display='none';}
function camBaseFromUrl(u){
  try{const p=new URL(u);return p.protocol+'//'+p.hostname+(p.port&&p.port!=='81'?':'+p.port:'');}
  catch(_){return u.replace(/\/(stream|capture).*$/i,'').replace(/:81\/?$/i,'');}
}
function applyGcsCam(u){
  if(gcsCamTimer){clearInterval(gcsCamTimer);gcsCamTimer=null;}
  const img=document.getElementById('gcsCamImg');if(!u){img.removeAttribute('src');return;}
  if(gcsCamSnap){const snapUrl=camBaseFromUrl(u)+'/capture';const t=()=>{img.src=snapUrl+'?_t='+Date.now();};t();gcsCamTimer=setInterval(t,900);}
  else{img.src=u;}
}
function toggleGcsCamSnap(){gcsCamSnap=!gcsCamSnap;applyGcsCam(document.getElementById('gcsCamUrlInp').value.trim());}
async function saveGcsCamUrl(){
  const url=document.getElementById('gcsCamUrlInp').value.trim();localStorage.setItem('usv_cam_url',url);
  await fetch('/api/cam_config',{method:'POST',headers:{'Content-Type':'application/json',...authHdr()},body:JSON.stringify({url})});
  applyGcsCam(url);showToast('Đã lưu URL Camera ESP32-CAM','var(--green)');
}
function isLocalCamHost(u){
  try{
    const h=new URL(u).hostname.toLowerCase();
    return /^192\.168\.\d+\.\d+$/.test(h)||/^10\.\d+\.\d+\.\d+$/.test(h)||/^172\.(1[6-9]|2\d|3[01])\.\d+\.\d+$/.test(h)||h.endsWith('.local')||h==='localhost'||h==='127.0.0.1';
  }catch(_){return false;}
}
function ctrlCam(k,v){
  const b=camBaseFromUrl(document.getElementById('gcsCamUrlInp').value.trim());
  if(!b)return;
  const opts={method:'POST'};
  if(isLocalCamHost(b)) opts.headers=authHdr();
  fetch(`${b}/control?var=${k}&val=${v}`,opts).catch(()=>{});
}
async function triggerSarAlert(){await fetch('/api/sar_victim?conf=95&drop=1',{method:'POST',headers:authHdr()});showToast('Đã phát lệnh Cứu Hộ SOS xuống Phao!','var(--red)');}
</script>
<script src="/omni_vision_ai.js"></script>
</body>
</html>
)rawliteral";

const char OTA_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html><html lang="vi"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>ChemStation AI GCS - Wi-Fi OTA</title>
<style>
*{box-sizing:border-box}body{background:#070d1f;color:#e0fbfc;font-family:system-ui,-apple-system,sans-serif;padding:18px;margin:0}
.card{background:#141e38;border:1px solid #2b3d63;border-radius:12px;padding:16px;max-width:640px;margin:0 auto 14px}
h1{color:#00f5d4;font-size:1.15rem;margin:0 0 8px}p,li{color:#b7d4ea;font-size:0.86rem;line-height:1.45}
label{display:block;font-size:0.8rem;color:#8ecae6;margin:10px 0 4px}
input,button{width:100%;padding:10px;border-radius:8px;border:1px solid #415d96;background:#070d1f;color:#fff;font-size:0.9rem}
button{background:#06d6a0;color:#021611;font-weight:800;border:none;cursor:pointer;margin-top:12px}
button:disabled{opacity:0.5;cursor:not-allowed}a{color:#00f5d4;text-decoration:none}
.bar-bg{width:100%;height:14px;background:#070d1f;border-radius:99px;overflow:hidden;border:1px solid #2b4570;margin-top:12px;display:none}
.bar{height:100%;width:0%;background:linear-gradient(90deg,#00f5d4,#06d6a0);transition:width 0.15s}
#msg{margin-top:10px;font-family:monospace;font-size:0.85rem;min-height:20px}.ok{color:#06d6a0}.err{color:#ef476f}.warn{color:#ffb703}
code{background:#070d1f;padding:2px 5px;border-radius:4px;color:#00f5d4}
</style></head><body>
<div class="card">
  <h1>📡 TRẠM BỜ GCS — NẠP FIRMWARE QUA WI-FI (OTA)</h1>
  <p>Chọn file <code>.pio\build\esp32dev_gcs\firmware.bin</code> hoặc nạp trực tiếp từ PlatformIO bằng môi trường <code>esp32dev_gcs_ota</code> (port <code>3232</code>). Không tắt nguồn trong quá trình nạp.</p>
  <label for="tok">Mã xác thực quản trị (X-GCS-Token)</label>
  <input id="tok" type="password" placeholder="Nhập X-GCS-Token quản trị">
  <label for="fw">Chọn file firmware.bin</label>
  <input id="fw" type="file" accept=".bin">
  <button id="btn" onclick="uploadOta()">BẮT ĐẦU NẠP WI-FI OTA</button>
  <div class="bar-bg" id="barBg"><div class="bar" id="bar"></div></div>
  <div id="msg"></div>
  <p style="margin-top:14px;display:flex;justify-content:space-between;flex-wrap:wrap;gap:8px">
    <a href="/">← Quay lại Dashboard</a>
    <a href="http://usv-buoy.local/update" target="_blank">🌐 Mở OTA Phao USV (usv-buoy.local/update) →</a>
  </p>
</div>
<script>
const tokEl=document.getElementById('tok');
tokEl.value=sessionStorage.getItem('gcs_token')||'';
function uploadOta(){
  const f=document.getElementById('fw').files[0];
  const tok=(tokEl.value||'').trim();
  const msg=document.getElementById('msg'),bar=document.getElementById('bar'),barBg=document.getElementById('barBg'),btn=document.getElementById('btn');
  if(!f){msg.className='err';msg.textContent='Vui lòng chọn file firmware.bin!';return;}
  if(tok) sessionStorage.setItem('gcs_token',tok);
  btn.disabled=true;barBg.style.display='block';bar.style.width='0%';
  msg.className='warn';msg.textContent='Đang tải firmware lên Trạm Bờ GCS...';
  const fd=new FormData();fd.append('firmware',f,f.name);
  const x=new XMLHttpRequest();
  x.open('POST','/update',true);
  if(tok) x.setRequestHeader('X-GCS-Token',tok);
  x.upload.onprogress=e=>{if(e.lengthComputable){const p=Math.round((e.loaded*100)/e.total);bar.style.width=p+'%';msg.textContent='Đang nạp: '+p+'% ('+Math.round(e.loaded/1024)+' / '+Math.round(e.total/1024)+' KB)';}};
  x.onload=()=>{
    btn.disabled=false;
    if(x.status===200&&x.responseText.indexOf('OK')>=0){
      bar.style.width='100%';msg.className='ok';
      msg.textContent='✅ NẠP THÀNH CÔNG! Trạm Bờ GCS đang khởi động lại (tự quay lại Dashboard sau 7 giây)...';
      setTimeout(()=>location.href='/',7000);
    }else{
      msg.className='err';msg.textContent='❌ Lỗi HTTP '+x.status+': '+x.responseText;
    }
  };
  x.onerror=()=>{btn.disabled=false;msg.className='err';msg.textContent='❌ Mất kết nối mạng trong khi nạp OTA!';};
  x.send(fd);
}
</script></body></html>
)rawliteral";

const char GCS_DIAG_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html><html lang="vi"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>ChemStation GCS - System X-Ray &amp; Tri-Link</title>
<style>
:root{--bg:#040c14;--card:#091622;--bd:#184058;--aqua:#00e8c6;--mint:#2aee92;--amb:#ffb224;--cor:#ff445c;--txt:#e6f6fa;--sub:#84a2ba}
*{box-sizing:border-box}body{margin:0;background:var(--bg);color:var(--txt);font-family:system-ui,-apple-system,sans-serif;padding:12px}
.wrap{max-width:860px;margin:0 auto}.card{background:var(--card);border:1px solid var(--bd);border-radius:10px;padding:12px;margin-bottom:10px}
.hdr{display:flex;justify-content:space-between;align-items:center;gap:8px;flex-wrap:wrap}
h1{margin:0;font-size:1.05rem;color:var(--aqua)}h2{margin:0 0 8px;font-size:0.86rem;color:var(--aqua);text-transform:uppercase;letter-spacing:.04em}
.pill{padding:4px 10px;border-radius:99px;font:700 0.74rem monospace;background:#0e2232;border:1px solid var(--aqua);color:var(--aqua)}
.grid{display:grid;grid-template-columns:repeat(2,1fr);gap:6px;font:0.76rem monospace}@media(min-width:600px){.grid{grid-template-columns:repeat(4,1fr)}}
.kv{background:#06101b;border:1px solid #143248;border-radius:7px;padding:7px}.k{color:var(--sub);font-size:0.66rem}.v{color:#fff;font-weight:700;margin-top:2px;word-break:break-word}
.chips{display:flex;flex-wrap:wrap;gap:5px}.chip{padding:3px 7px;border-radius:6px;font:700 0.69rem monospace;border:1px solid var(--bd);background:#071320;color:var(--sub)}
.chip.ok{border-color:var(--mint);color:var(--mint)}.chip.bad{border-color:var(--cor);color:var(--cor);opacity:.78}.chip.on{border-color:var(--aqua);background:rgba(0,232,198,.16);color:#fff}
.bgrid{display:grid;grid-template-columns:repeat(2,1fr);gap:6px}@media(min-width:600px){.bgrid{grid-template-columns:repeat(4,1fr)}}
button,input{padding:8px;border-radius:7px;border:1px solid #285270;background:#10253a;color:#e6f6fa;font-weight:700;font-size:0.75rem;cursor:pointer}
input{background:#06101b;font-weight:400}.btnm{background:var(--mint);color:#031510;border:none}.btna{background:var(--amb);color:#1a1000;border:none}.btnc{background:var(--cor);color:#fff;border:none}
#msg{margin-top:6px;font:0.76rem monospace;color:var(--aqua);min-height:16px}
</style></head><body><div class="wrap">
<div class="card hdr">
  <div><h1>🔬 CHEMSTATION GCS — SYSTEM X-RAY &amp; TRI-LINK</h1><div style="font-size:.75rem;color:var(--sub)">AP GCS: 192.168.4.1 | Phao AP: 192.168.5.1 | UDP :4210</div></div>
  <div style="display:flex;gap:6px;align-items:center"><span class="pill" id="p_tier">LINK: --</span><button onclick="location.href='/'">🏠 Dashboard</button></div>
</div>
<div class="card"><h2>1. Tri-Link Auto-Handover (Wi-Fi 20Hz ↔ LoRa ADR ↔ 4G LTE)</h2><div class="grid">
  <div class="kv"><div class="k">Kenh chu luc / Mode</div><div class="v" id="t_tier">-</div></div>
  <div class="kv"><div class="k">Handover Count / Ly do</div><div class="v" id="t_ho">-</div></div>
  <div class="kv"><div class="k">Wi-Fi UDP RX / TX</div><div class="v" id="t_wudp">-</div></div>
  <div class="kv"><div class="k">IP Phao STA / Tuoi goi</div><div class="v" id="t_wip">-</div></div>
  <div class="kv"><div class="k">LoRa Profile / ADR / RTT</div><div class="v" id="t_lora">-</div></div>
  <div class="kv"><div class="k">LoRa RSSI / SNR / CRC</div><div class="v" id="t_rf">-</div></div>
  <div class="kv"><div class="k">Pkt Drop / Rec / LBT</div><div class="v" id="t_drop">-</div></div>
  <div class="kv"><div class="k">SIM 4G Turbo / Online</div><div class="v" id="t_4g">-</div></div>
</div></div>
<div class="card"><h2>2. Dual-MCU Internals, VSPI Bench &amp; Boot Strapping</h2><div class="grid">
  <div class="kv"><div class="k">GCS Heap (Free / Min)</div><div class="v" id="m_gheap">-</div></div>
  <div class="kv"><div class="k">GCS Temp / CPU / Uptime</div><div class="v" id="m_gcpu">-</div></div>
  <div class="kv"><div class="k">VSPI TFT Last/Max / LoRa</div><div class="v" id="m_vspi">-</div></div>
  <div class="kv"><div class="k">Boot Strap (G0/G2/G12)</div><div class="v" id="m_strap">-</div></div>
  <div class="kv"><div class="k">Phao S3 Heap / Temp</div><div class="v" id="m_s3">-</div></div>
  <div class="kv"><div class="k">ADC Phao (pH/TDS/NTU/ACS/Bat)</div><div class="v" id="m_adc">-</div></div>
  <div class="kv"><div class="k">S3 Flags (OTA/OBS/ECO/ADS)</div><div class="v" id="m_s3f">-</div></div>
  <div class="kv"><div class="k">Joystick ADC (J1Y/J1X/J2)</div><div class="v" id="m_joy">-</div></div>
  <div class="kv"><div class="k">Edge AI CAM / LiDAR PWM</div><div class="v" id="m_cam">-</div></div>
</div></div>
<div class="card"><h2>3. 16 Linh Kien Phao &amp; 11 Nut GCS Truc Tiep</h2>
  <div class="chips" id="c_hw"></div>
  <div class="chips" id="c_io" style="margin-top:6px"></div>
</div>
<div class="card"><h2>4. Dieu Khien Nhanh Tri-Link, 4G Turbo &amp; Hieu Chuan</h2>
  <div style="display:flex;gap:6px;margin-bottom:8px"><input id="tok" type="password" placeholder="Token Quan tri (X-GCS-Token)" style="flex:1"><button onclick="saveTok()">Luu Token</button></div>
  <div class="bgrid">
    <button class="btnm" onclick="qCmd('trilink=0')">📶 Tri-Link AUTO</button>
    <button onclick="qCmd('trilink=2')">📡 Chi LoRa/4G</button>
    <button class="btnm" onclick="qCmd('sim4g_turbo=1')">⚡ 4G Turbo BAT</button>
    <button onclick="qCmd('sim4g_turbo=0')">⚡ 4G Turbo TAT</button>
    <button onclick="qCmd('adr=1')">📶 LoRa ADR BAT</button>
    <button onclick="qCmd('cal_ph=401')">🧪 pH 4.01</button>
    <button onclick="qCmd('cal_ph=686')">🧪 pH 6.86</button>
    <button onclick="qCmd('cal_ph=918')">🧪 pH 9.18</button>
    <button class="btna" onclick="qCmd('page=6')">📺 Mo Trang Menu</button>
    <button class="btna" onclick="qCmd('page=7')">📷 Mo Trang CAM</button>
    <button class="btnm" onclick="qCmd('cam_af=1')">✨ Auto-Flash CAM</button>
    <button class="btnm" onclick="qCmd('debris=1')">🌀 Go Rac Chan Vit</button>
    <button class="btnm" onclick="qCmd('bin_mode=2')">📦 LoRa Binary 86B</button>
    <button class="btnm" onclick="qCmd('bin_mode=0')">📄 LoRa CSV Mode</button>
    <button class="btnc" onclick="qCmd('estop=1')">🛑 E-STOP KHAN</button>
  </div>
  <div id="msg"></div>
</div></div>
<script>
const HW=['DS18','pH','TDS','NTU','ACS','BAT','MPU','GY','LoRa','4G','GPS','Dist','Sol','Bst','DHT11','LiDAR'];
const tk=document.getElementById('tok');tk.value=sessionStorage.getItem('gcs_token')||localStorage.getItem('gcs_admin_token')||'';
function saveTok(){sessionStorage.setItem('gcs_token',tk.value.trim());document.getElementById('msg').textContent='Da luu Token vao phien.';}
async function qCmd(q){
  const t=(tk.value||'').trim();if(t)sessionStorage.setItem('gcs_token',t);
  const h=t?{'X-GCS-Token':t}:{};
  try{const r=await fetch('/api/cmd?'+q,{method:'POST',headers:h});document.getElementById('msg').textContent=(r.ok?'✅ OK: ':'❌ HTTP '+r.status+': ')+await r.text();poll();}
  catch(e){document.getElementById('msg').textContent='❌ Loi ket noi GCS!';}
}
async function poll(){
  try{
    const r=await fetch('/api/diag');if(!r.ok)return;const d=await r.json();
    document.getElementById('p_tier').textContent='LINK: '+d.link_tier+' | HO#'+d.ho_cnt;
    document.getElementById('t_tier').textContent=d.link_tier+' (Mode '+d.trilink+')';
    document.getElementById('t_ho').textContent=d.ho_cnt+' ('+d.ho_rsn+')';
    document.getElementById('t_wudp').textContent=d.wifi_rx+' / '+d.wifi_tx;
    document.getElementById('t_wip').textContent=d.buoy_ip+' ('+d.wifi_age_ms+'ms)';
    document.getElementById('t_lora').textContent='P'+d.lora_prof+' | ADR:'+(d.adr?'ON':'OFF')+' | '+d.rtt_ms+'ms';
    document.getElementById('t_rf').textContent=d.rssi+'dBm / SNR '+d.snr.toFixed(1)+' | CRC:'+d.crc_err;
    document.getElementById('t_drop').textContent=d.pkt_drop+' / Rec:'+d.lora_rec+' / LBT:'+d.lora_lbt;
    document.getElementById('t_4g').textContent='Trb:'+(d.sim4g_trb?'ON':'OFF')+' | On:'+(d.hw_mask&512?'YES':'NO');
    document.getElementById('m_gheap').textContent=Math.round(d.gcs_heap/1024)+'K / '+Math.round(d.gcs_min_heap/1024)+'K';
    document.getElementById('m_gcpu').textContent=d.gcs_temp.toFixed(1)+'C | '+d.cpu_mhz+'MHz | '+d.uptime+'s';
    document.getElementById('m_vspi').textContent=d.tft_ms+'ms (M'+d.tft_max_ms+') / '+d.lora_poll_us+'us';
    document.getElementById('m_strap').textContent='0x'+d.boot_strap.toString(16)+' G0:'+(d.boot_strap&1)+' G2:'+((d.boot_strap>>1)&1)+' G12:'+((d.boot_strap>>2)&1);
    document.getElementById('m_s3').textContent=d.s3_heap_kb+'KB | '+d.s3_temp.toFixed(1)+'C';
    document.getElementById('m_adc').textContent=d.adc_mv.join('/')+'mV (F:0x'+d.adc_fault.toString(16)+')';
    const bf=d.s3_bflags;
    document.getElementById('m_s3f').textContent='OTA:'+(bf&1)+' OBS:'+((bf>>1)&1)+' ECO:'+((bf>>2)&1)+' ADS:'+((bf>>7)&1);
    document.getElementById('m_joy').textContent=d.joy_mv.join(' / ')+' mV';
    const ca=d.cam_ai||{};const cLbl=['SACH','TAO','BUN','DAU/RAC','TOI','NGUOI'];
    const mc=document.getElementById('m_cam');
    if(mc)mc.textContent=(ca.ok?(cLbl[ca.class]||'SACH')+' A:'+ca.algae+'% B:'+ca.mud+'%':'CHO CAM')+' | PWM:'+d.lidar_pwm;
    document.getElementById('c_hw').innerHTML=HW.map((n,i)=>'<span class="chip '+((d.hw_mask&(1<<i))?'ok':'bad')+'">'+n+'</span>').join('');
    let io='';for(let i=0;i<7;i++)io+='<span class="chip '+((d.sw_mask&(1<<i))?'on':'')+'">SW'+(i+1)+'</span>';
    for(let i=0;i<4;i++)io+='<span class="chip '+((d.btn_mask&(1<<i))?'on':'')+'">BTN'+(i+1)+'</span>';
    document.getElementById('c_io').innerHTML=io;
  }catch(e){}
}
poll();setInterval(poll,1200);
</script></body></html>
)rawliteral";


// P0-1: Kiểm tra xác thực Quản trị cho toàn bộ HTTP route nhạy cảm (/api/cmd, /api/config, /update, v.v.)
static char gcsSessionToken[33] = "";
static uint8_t loginFailCnt = 0;
static unsigned long loginLockUntilMs = 0;
static char webJsonBuf[2560];
static bool wifiScanPausedSta = false;

static inline float safeJsonF(float v) { return isfinite(v) ? v : 0.0f; }
static inline double safeJsonD(double v) { return isfinite(v) ? v : 0.0; }

static void sendProgmemAsset(const char* contentType, const char* data, size_t len, bool isGzip) {
  webServer.sendHeader("Cache-Control", "public, max-age=3600");
  webServer.sendHeader("Vary", "Accept-Encoding");
  if (isGzip) {
    webServer.sendHeader("Content-Encoding", "gzip");
  }
  webServer.setContentLength(len);
  webServer.send(200, contentType, "");
  const size_t CHUNK = 4096;
  for (size_t off = 0; off < len; off += CHUNK) {
    esp_task_wdt_reset();
    size_t n = min(CHUNK, len - off);
    webServer.sendContent_P(data + off, n);
  }
  esp_task_wdt_reset();
}

void syncArduinoOtaSecurity() {
  bool hasTok = (strlen(gcsAdminToken) > 0);
  if (hasTok) {
    ArduinoOTA.setPassword(gcsAdminToken);
    if (!gcsArduinoOtaStarted) {
      ArduinoOTA.begin();
      gcsArduinoOtaStarted = true;
      Serial.printf("[GCS-OTA] ArduinoOTA san sang tai %s.local:%u (Web OTA: http://192.168.4.1/update)\n",
                    GCS_MDNS_HOST, (unsigned int)OTA_ARDUINO_PORT);
    }
  }
  MDNS.enableArduino(OTA_ARDUINO_PORT, hasTok);
}

static void ensureGcsSessionToken(bool rotate = false) {
  if (!rotate && gcsSessionToken[0] != '\0') return;
  uint32_t r0 = esp_random(), r1 = esp_random(), r2 = esp_random(), r3 = esp_random();
  snprintf(gcsSessionToken, sizeof(gcsSessionToken), "%08lx%08lx%08lx%08lx",
           (unsigned long)r0, (unsigned long)r1, (unsigned long)r2, (unsigned long)r3);
}

static bool isLoginLockedOut(unsigned long nowMs) {
  if (loginLockUntilMs == 0) return false;
  if ((long)(loginLockUntilMs - nowMs) > 0) return true;
  loginLockUntilMs = 0;
  return false;
}

bool isWebAuthenticated() {
  unsigned long nowMs = millis();
  if (isLoginLockedOut(nowMs)) return false;
  if (strlen(gcsAdminToken) == 0) return false;

  bool hasCred = false;
  if (webServer.hasHeader("X-GCS-Token")) {
    hasCred = true;
    String h = webServer.header("X-GCS-Token");
    h.trim();
    if (chemConstTimeEq(h.c_str(), gcsAdminToken)) {
      loginFailCnt = 0;
      loginLockUntilMs = 0;
      return true;
    }
  }
  if (webServer.hasHeader("Cookie") && gcsSessionToken[0] != '\0') {
    String ck = webServer.header("Cookie");
    int pos = ck.indexOf("gcs_sess=");
    if (pos >= 0) {
      hasCred = true;
      int start = pos + 9;
      int end = ck.indexOf(';', start);
      String sess = (end >= 0) ? ck.substring(start, end) : ck.substring(start);
      sess.trim();
      if (chemConstTimeEq(sess.c_str(), gcsSessionToken)) {
        loginFailCnt = 0;
        loginLockUntilMs = 0;
        return true;
      }
    }
  }
  if (webServer.hasHeader("Authorization")) hasCred = true;
  if (webServer.authenticate("admin", gcsAdminToken)) {
    loginFailCnt = 0;
    loginLockUntilMs = 0;
    return true;
  }

  if (hasCred) {
    loginFailCnt++;
    gcsPushLog("WEB AUTH FAIL (%u)", (unsigned)loginFailCnt);
    if (loginFailCnt >= 5) {
      loginFailCnt = 0;
      unsigned long lockUntil = nowMs + 3000UL;
      loginLockUntilMs = (lockUntil == 0) ? 1UL : lockUntil;
    }
  }
  return false;
}

bool requireWebAuth() {
  if (isLoginLockedOut(millis())) {
    webServer.send(429, "application/json", "{\"ok\":false,\"err\":\"Qua nhieu lan thu sai. Vui long doi 3s!\"}");
    return false;
  }
  if (isWebAuthenticated()) return true;
  if (isLoginLockedOut(millis())) {
    webServer.send(429, "application/json", "{\"ok\":false,\"err\":\"Qua nhieu lan thu sai. Vui long doi 3s!\"}");
    return false;
  }
  webServer.send(401, "application/json", "{\"ok\":false,\"err\":\"Unauthorized: Yeu cau ma xac thuc Quan tri (X-GCS-Token)\"}");
  return false;
}

int scanGcsWifiSafe(bool &outPausedSta) {
  gcsWifiTransitionPause = true;
  unsigned long wStart = millis();
  while (gcsWifiBusyWithTls && (millis() - wStart < 500UL)) {
    esp_task_wdt_reset();
    delay(5);
  }
  outPausedSta = (WiFi.status() != WL_CONNECTED && strlen(staWifiSsid) > 0);
  if (WiFi.getMode() == WIFI_AP) {
    WiFi.mode(WIFI_AP_STA);
    delay(80);
  }
  if (outPausedSta) {
    WiFi.setAutoReconnect(false);
    WiFi.disconnect(false, false);
    delay(120);
  }
  esp_task_wdt_reset();
  int n = WiFi.scanNetworks(false, false);
  if (n < 0) {
    WiFi.setAutoReconnect(false);
    WiFi.disconnect(false, false);
    delay(160);
    esp_task_wdt_reset();
    n = WiFi.scanNetworks(false, false);
  }
  esp_task_wdt_reset();
  return n;
}

void finishGcsWifiScan(bool pausedSta) {
  WiFi.scanDelete();
  if (pausedSta && strlen(staWifiSsid) > 0) {
    gcsStaPausedForCool = false;
    lastStaRetryMs = millis();
    staAttemptStartMs = lastStaRetryMs;
    WiFi.setAutoReconnect(true);
    WiFi.begin(staWifiSsid, staWifiPass);
  }
  gcsWifiTransitionPause = false;
}

void setupWebServer() {
  WiFi.setSleep(false);
  WiFi.setAutoReconnect(true);
  IPAddress apIP(192, 168, 4, 1);
  IPAddress apNetmask(255, 255, 255, 0);
  WiFi.softAPConfig(apIP, apIP, apNetmask);
  gcsStaPausedForCool = false;
  lastStaRetryMs = millis();
  if (strlen(staWifiSsid) > 0) {
    WiFi.mode(WIFI_AP_STA);
    WiFi.softAP(GCS_WIFI_SSID, apWifiPass);
    WiFi.begin(staWifiSsid, staWifiPass);
  } else {
    WiFi.mode(WIFI_AP);
    WiFi.softAP(GCS_WIFI_SSID, apWifiPass);
  }
  applyGcsWifiTxPower(gcsWifiTxDbm); // Giảm công suất phát Wi-Fi mặc định 11 dBm giảm nhiệt chip ESP32 GCS
  lastWebActivityMs = millis();
  dnsServer.start(53, "*", apIP);
  if (!gcsUdpStarted) {
    gcsUdpStarted = (gcsUdp.begin(TRI_LINK_UDP_PORT) == 1);
    if (gcsUdpStarted) {
      Serial.printf("[GCS-WIFI-UDP] San sang nhan/phat Tri-Link UDP :%u\n", (unsigned int)TRI_LINK_UDP_PORT);
    }
  }
  if (MDNS.begin(GCS_MDNS_HOST)) {
    MDNS.addService("http", "tcp", 80);
    MDNS.enableArduino(OTA_ARDUINO_PORT, strlen(gcsAdminToken) > 0);
    Serial.printf("[GCS-MDNS] http://%s.local\n", GCS_MDNS_HOST);
  }

  const char* headerKeys[] = {"X-GCS-Token", "Cookie", "Authorization"};
  webServer.collectHeaders(headerKeys, 3);

  webServer.on("/api/login", HTTP_POST, []() {
    unsigned long nowMs = millis();
    if (isLoginLockedOut(nowMs)) {
      webServer.send(429, "application/json", "{\"ok\":false,\"err\":\"Qua nhieu lan thu sai. Vui long doi 3s!\"}");
      return;
    }
    String tk = webServer.arg("token");
    if (tk.length() == 0) tk = webServer.arg("pass");
    if (tk.length() == 0 && webServer.hasArg("plain")) {
      char tokBuf[96] = "";
      const char* pBody = webServer.arg("plain").c_str();
      if (!extractJsonStrField(pBody, "token", tokBuf, sizeof(tokBuf))) {
        extractJsonStrField(pBody, "pass", tokBuf, sizeof(tokBuf));
      }
      tk = String(tokBuf);
    }
    tk.trim();
    if (strlen(gcsAdminToken) > 0 && chemConstTimeEq(tk.c_str(), gcsAdminToken)) {
      loginFailCnt = 0;
      loginLockUntilMs = 0;
      ensureGcsSessionToken(false);
      char cookie[96];
      snprintf(cookie, sizeof(cookie), "gcs_sess=%s; Path=/; HttpOnly; SameSite=Strict", gcsSessionToken);
      webServer.sendHeader("Set-Cookie", cookie);
      webServer.send(200, "application/json", "{\"ok\":true,\"authorized\":true}");
    } else {
      loginFailCnt++;
      if (loginFailCnt >= 5) {
        loginFailCnt = 0;
        unsigned long lockUntil = nowMs + 3000UL;
        loginLockUntilMs = (lockUntil == 0) ? 1UL : lockUntil;
      }
      webServer.send(401, "application/json", "{\"ok\":false,\"err\":\"Sai ma xac thuc Quan tri!\"}");
    }
  });

  webServer.on("/", HTTP_GET, []() {
    lastWebActivityMs = millis();
    webServer.send_P(200, "text/html", WEB_DASHBOARD_HTML);
  });

  webServer.on("/3d", HTTP_GET, []() {
    lastWebActivityMs = millis();
#ifdef HAVE_WEB_3D_MAP_GZ
    sendProgmemAsset("text/html; charset=utf-8", (const char*)WEB_3D_MAP_HTML_GZ, sizeof(WEB_3D_MAP_HTML_GZ), true);
#else
    sendProgmemAsset("text/html; charset=utf-8", PAGE_3D_MAP, strlen_P(PAGE_3D_MAP), false);
#endif
  });

  webServer.on("/diag", HTTP_GET, []() {
    lastWebActivityMs = millis();
    webServer.send_P(200, "text/html", GCS_DIAG_HTML);
  });

  webServer.on("/api/diag", HTTP_GET, []() {
    lastWebActivityMs = millis();
    unsigned long nowMs = millis();
    uint8_t swMask = 0, btnMask = 0;
#if !GCS_COMPACT_4BTN_MODE
    const int swPins[7] = {SW1_MOTOR_FWD, SW2_MOTOR_REV, SW3_RUDDER_LEFT, SW4_RUDDER_RIGHT, SW5_WINCH_DOWN, SW6_WINCH_HOME, SW7_PAGE_AUTO};
    for (int i = 0; i < 7; i++) {
      if (!(i == 3 && sw4DisabledConflict) && digitalRead(swPins[i]) == LOW) swMask |= (1U << i);
    }
#endif
#if GCS_COMPACT_4BTN_MODE
    const int bPins[4] = {BTN1_PAGE_OK, BTN2_AUTO_WINCH, BTN3_RTH_ANCHOR, BTN4_ESTOP_OBS};
    for (int i = 0; i < 4; i++) {
      if (btnHwSafe[i] && digitalRead(bPins[i]) == LOW) btnMask |= (1U << i);
    }
#endif
    char rsnLocal[36], rsnEsc[48];
    char bIp[24];
    static char diagJsonBuf[2816];
    bool dCamOk = false, dDhtOk = false, dHullCond = false, dSr04Ok = false;
    bool dDcSet = false, dGsOk = false;
    CamTftFrameHdr dCamHdr;
    uint32_t dSrvOk = 0, dSrvFail = 0, dDcCnt = 0, dGsCnt = 0;
    int dSrvHttp = 0, dDcHttp = 0, dGsHttp = 0, dRssi = 0;
    float dAirT = 0.0f, dAirH = 0.0f, dDewP = 0.0f, dSr04 = 0.0f, dLidar = 0.0f, dLidarHz = 0.0f;
    float dSnr = 0.0f, dThermalMax = 0.0f, dS3Temp = 0.0f;
    uint8_t dAdsMask = 0, dLidarPwm = 0, dPhSlope = 0;
    uint16_t dS3HeapKb = 0, dS3BFlags = 0, dPhMv = 0, dTdsMv = 0, dNtuMv = 0, dAcsMv = 0, dBatMv = 0;
    unsigned int dHwHealth = 0, dAdcFault = 0, dCtBits = 0;
    unsigned long dRttMs = 0, dLastRx = 0, dExpInt = 1000UL, dRxCnt = 0, dLastWifiMs = 0;
    portENTER_CRITICAL(&gcsDataMux);
    nowMs       = millis();
    copyStringSafe(rsnLocal, sizeof(rsnLocal), gcsLastHandoverReason);
    snprintf(bIp, sizeof(bIp), "%u.%u.%u.%u", buoyWifiIp[0], buoyWifiIp[1], buoyWifiIp[2], buoyWifiIp[3]);
    dCamOk      = gcsCamFrameValid;
    dCamHdr     = gcsCamHdr;
    dSrvOk      = srvPushOkCnt;
    dSrvFail    = srvPushFailCnt;
    dSrvHttp    = srvLastHttpCode;
    dAirT       = uAirTemp;
    dAirH       = uAirHum;
    dDewP       = uDewPoint;
    dDhtOk      = uDhtOk;
    dHullCond   = uHullCondWarn;
    dSr04       = uHcsr04Cm;
    dSr04Ok     = uHcsr04Ok;
    dLidar      = uLidarCm;
    dLidarHz    = uLidarHz;
    dAdsMask    = uAdsMask;
    dLidarPwm   = gcsLidarPwmReq;
    dLastRx     = lastRxFromBuoy;
    dExpInt     = gcsExpectedTxIntervalMs;
    dRxCnt      = rxPacketCount;
    dLastWifiMs = lastWifiRxFromBuoyMs;
    dS3HeapKb   = uS3HeapKb;
    dRttMs      = uLoraRttMs;
    dRssi       = uRSSI;
    dSnr        = uSNR;
    dPhSlope    = uPhSlopePct;
    dThermalMax = uThermalMaxC;
    dCtBits     = uCtBits;
    dS3Temp     = uS3ChipTemp;
    dS3BFlags   = uS3BoardFlags;
    dHwHealth   = uHwHealth;
    dAdcFault   = uAdcFault;
    dPhMv       = uPhMv;
    dTdsMv      = uTdsMv;
    dNtuMv      = uNtuMv;
    dAcsMv      = uAcsMv;
    dBatMv      = uBatMv;
    dDcSet      = isValidDiscordWebhookUrl(discordWebhookUrl);
    dDcCnt      = discordPushCount;
    dDcHttp     = discordLastStatus;
    dGsHttp     = gsheetLastStatus;
    dGsOk       = (dGsHttp >= 200 && dGsHttp < 300);
    dGsCnt      = gsheetPushCount;
    portEXIT_CRITICAL(&gcsDataMux);
    jsonEscapeInto(rsnEsc, sizeof(rsnEsc), rsnLocal);
    unsigned long wifiAge = (dLastWifiMs > 0 && nowMs >= dLastWifiMs) ? (nowMs - dLastWifiMs) : 0UL;
    bool dS3Online = (dRxCnt > 0) && (nowMs >= dLastRx) && ((nowMs - dLastRx) < max(2800UL, dExpInt * 2UL + 800UL));
    bool dWifiBuoyOnline = (dLastWifiMs > 0) && (nowMs >= dLastWifiMs) && ((nowMs - dLastWifiMs) < 3500UL);

    snprintf(
      diagJsonBuf, sizeof(diagJsonBuf),
      "{\"ok\":true,\"online\":%s,\"wifi_buoy_online\":%s,\"wifi_buoy_ip\":\"%s\",\"s3_heap\":%u,"
      "\"link_tier\":\"%s\",\"trilink\":%u,\"ho_cnt\":%lu,\"ho_rsn\":\"%s\","
      "\"wifi_rx\":%lu,\"wifi_tx\":%lu,\"buoy_ip\":\"%s\",\"wifi_age_ms\":%lu,\"sim4g_trb\":%s,"
      "\"lora_prof\":%u,\"adr\":%s,\"rtt_ms\":%lu,\"rssi\":%d,\"snr\":%.1f,"
      "\"crc_err\":%lu,\"pkt_drop\":%lu,\"lora_rec\":%lu,\"lora_lbt\":%lu,"
      "\"lora_ready\":%s,\"bin_rx\":%lu,\"ph_slope_pct\":%u,\"thermal_max_c\":%.1f,\"dr_active\":%s,"
      "\"gcs_heap\":%u,\"gcs_min_heap\":%u,\"gcs_temp\":%.1f,\"cpu_mhz\":%lu,\"uptime\":%lu,"
      "\"tft_ms\":%lu,\"tft_max_ms\":%lu,\"lora_poll_us\":%lu,\"boot_strap\":%u,"
      "\"s3_heap_kb\":%u,\"s3_temp\":%.1f,\"s3_bflags\":%u,\"hw_mask\":%u,\"adc_fault\":%u,"
      "\"adc_mv\":[%u,%u,%u,%u,%u],\"joy_mv\":[%.0f,%.0f,%.0f],\"sw_mask\":%u,\"btn_mask\":%u,"
      "\"air_temp\":%.1f,\"air_hum\":%.1f,\"dew_point\":%.1f,\"dht_ok\":%s,\"hull_cond_warn\":%s,"
      "\"hcsr04_cm\":%.1f,\"hcsr04_ok\":%s,\"lidar_cm\":%.1f,\"lidar_hz\":%.1f,\"lidar_rpm\":%d,\"ads_mask\":%u,"
      "\"lidar_pwm\":%u,\"wifi_stack_free\":%u,\"max_alloc_heap\":%u,\"cam_ai\":{\"ok\":%s,\"class\":%u,\"class_id\":%u,\"label\":\"%s\",\"algae\":%u,\"algae_pct\":%u,\"mud\":%u,\"mud_pct\":%u,\"oil\":%u,\"oil_pct\":%u,\"debris\":%u,\"debris_pct\":%u,\"bright\":%u,\"bright_pct\":%u,\"fps_x10\":%u,\"flash_duty\":%u,\"flags\":%u,\"anomaly\":%s,\"person_detected\":%s},"
      "\"srv_ok\":%lu,\"srv_fail\":%lu,\"srv_http\":%d,\"dc_set\":%s,\"dc_cnt\":%lu,\"dc_http\":%d,\"gs_ok\":%s,\"gs_http\":%d,\"gs_cnt\":%lu}",
      dS3Online ? "true" : "false", dWifiBuoyOnline ? "true" : "false", bIp, (unsigned int)((unsigned long)dS3HeapKb * 1024UL),
      getActiveLinkTierName((uint8_t)gcsActiveLinkTier), (unsigned int)gcsTriLinkMode,
      (unsigned long)gcsHandoverCount, rsnEsc,
      (unsigned long)gcsWifiRxCount, (unsigned long)gcsWifiTxCount, bIp, wifiAge,
      gcsSim4gTurboRequested ? "true" : "false",
      (unsigned int)gcsLoraProfile, gcsLoraAdrEnabled ? "true" : "false",
      dRttMs, dRssi, safeJsonF(dSnr),
      (unsigned long)(crcErrorCnt + loraHwCrcErrCnt), (unsigned long)gcsPktDropCount,
      (unsigned long)loraRecoveryCnt, (unsigned long)loraLbtDeferCnt,
      gcsLoraReady ? "true" : "false", (unsigned long)gcsBinRxCount,
      (unsigned int)dPhSlope, safeJsonF(dThermalMax), (dCtBits & 0x04) ? "true" : "false",
      (unsigned int)ESP.getFreeHeap(), (unsigned int)esp_get_minimum_free_heap_size(),
      safeJsonF(uGcsChipTemp), (unsigned long)gcsCpuMhz, (unsigned long)(nowMs / 1000UL),
      (unsigned long)gcsTftDrawLastMs, (unsigned long)gcsTftDrawMaxMs,
      (unsigned long)gcsLoraPollMaxUs, (unsigned int)gcsBootStrapMask,
      (unsigned int)dS3HeapKb, safeJsonF(dS3Temp), (unsigned int)dS3BFlags,
      dHwHealth, dAdcFault,
      (unsigned int)dPhMv, (unsigned int)dTdsMv, (unsigned int)dNtuMv, (unsigned int)dAcsMv, (unsigned int)dBatMv,
      joyCurVyMv, joyCurVxMv, readJoystickFastMv(JOY2_VRY_PIN),
      (unsigned int)swMask, (unsigned int)btnMask,
      safeJsonF(dAirT), safeJsonF(dAirH), safeJsonF(dDewP),
      dDhtOk ? "true" : "false", dHullCond ? "true" : "false",
      safeJsonF(dSr04), dSr04Ok ? "true" : "false",
      safeJsonF(dLidar), safeJsonF(dLidarHz), (dLidarHz > 0.2f) ? (int)lroundf(dLidarHz * 60.0f) : 0, (unsigned int)dAdsMask,
      (unsigned int)dLidarPwm,
      gsWifiTaskHandle ? (unsigned int)uxTaskGetStackHighWaterMark(gsWifiTaskHandle) : 0U,
      (unsigned int)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT),
      dCamOk ? "true" : "false", (unsigned int)dCamHdr.aiClass, (unsigned int)dCamHdr.aiClass, getCamAiClassLabel(dCamHdr.aiClass),
      (unsigned int)dCamHdr.algaePct, (unsigned int)dCamHdr.algaePct, (unsigned int)dCamHdr.mudPct, (unsigned int)dCamHdr.mudPct,
      (unsigned int)dCamHdr.oilPct, (unsigned int)dCamHdr.oilPct, (unsigned int)dCamHdr.debrisPct, (unsigned int)dCamHdr.debrisPct,
      (unsigned int)dCamHdr.brightPct, (unsigned int)dCamHdr.brightPct, (unsigned int)dCamHdr.fpsX10, (unsigned int)dCamHdr.flashDuty, (unsigned int)dCamHdr.flags,
      (dCamHdr.flags & 0x04U) ? "true" : "false",
      (((dCamHdr.flags & 0x08U) != 0) || (dCamHdr.aiClass == CAM_AI_PERSON)) ? "true" : "false",
      (unsigned long)dSrvOk, (unsigned long)dSrvFail, dSrvHttp,
      dDcSet ? "true" : "false", (unsigned long)dDcCnt, dDcHttp,
      dGsOk ? "true" : "false", dGsHttp, (unsigned long)dGsCnt
    );
    webServer.send_P(200, "application/json", diagJsonBuf, strlen(diagJsonBuf));
  });

#ifdef HAVE_WEB_VISION_JS_GZ
  webServer.on("/omni_vision_ai.js", HTTP_GET, []() {
    lastWebActivityMs = millis();
    sendProgmemAsset("application/javascript; charset=utf-8", (const char*)OMNI_VISION_JS_GZ, sizeof(OMNI_VISION_JS_GZ), true);
  });
#endif

  webServer.on("/api/telemetry", HTTP_GET, []() {
    lastWebActivityMs = millis();
    static char json[4352];
    unsigned long nowMs = 0;
    unsigned long lLastRx, lExpTxInt, lRxCnt, lSeq, lRttMs, lGsPush, lGsFail, lLastGsMs;
    int lRSSI, lWQI, lCT1, lCT2, lStage, lGsStat;
    float lSNR, lPH, lDO, lTDS, lEC, lNTU, lTemp, lMpuT, lS3T, lDep, lBat, lAmp, lWatt;
    float lRoll, lPitch, lHdg, lSpd, lAlt, lHomeD, lTgtHdg, lDist, lDistF, lDistL, lDistR;
    float lSolV, lBstV, lSolW, lSAmp;
    double lLat, lLng;
    unsigned int lHw, lAdf, lAlr, lSats, lFlags2;
    uint8_t lBatCells, lPwrSt, lAdsMask, lLidarPwm;
    uint16_t lPhMv, lTdsMv, lNtuMv, lAcsMv, lBatMv, lS3HeapKb, lS3BFlags;
    float lAirT, lAirH, lDewP, lSr04, lLidar, lLidarHz;
    bool lDhtOk, lHullCond, lSr04Ok, lCamOk;
    int lTftPage;
    CamTftFrameHdr lCamHdr;
    WaterLayerSample lSurf, lMid, lBot;
    char hoRsnSnap[36];

    portENTER_CRITICAL(&gcsDataMux);
    nowMs = millis();
    lLastRx = lastRxFromBuoy; lExpTxInt = gcsExpectedTxIntervalMs; lRxCnt = rxPacketCount;
    lSeq = uS3SeqId; lRttMs = uLoraRttMs;
    lRSSI = uRSSI; lSNR = uSNR; lPH = uPH; lDO = uDO; lTDS = uTDS; lEC = uEC; lNTU = uNTU;
    lTemp = uTemp; lMpuT = uMpuTemp; lS3T = uS3ChipTemp; lWQI = uWQI; lDep = uDepthM;
    lBat = uBat; lBatCells = uBatCellsCfg; lAmp = uAmp; lWatt = uPowerWatt;
    lRoll = uRoll; lPitch = uPitch; lHdg = uHeading; lLat = uLat; lLng = uLng;
    lHw = uHwHealth; lAdf = uAdcFault; lCT1 = uCT1Mud; lCT2 = uCT2Home; lAlr = uAlertFlags;
    lSats = uSats; lSpd = uGpsSpeedKmph; lAlt = uGpsAltM; lHomeD = uHomeDistanceM;
    lFlags2 = uFlags2; lTgtHdg = uTargetHeadingDeg; lStage = uAutoStage;
    lDist = uDistCm; lDistF = uDistFrontCm; lDistL = uDistLeftCm; lDistR = uDistRightCm;
    lSolV = uSolarV; lBstV = uBoostV; lSolW = uSolarW; lSAmp = uSignedAmp; lPwrSt = uPowerState;
    lPhMv = uPhMv; lTdsMv = uTdsMv; lNtuMv = uNtuMv; lAcsMv = uAcsMv; lBatMv = uBatMv;
    lS3HeapKb = uS3HeapKb; lS3BFlags = uS3BoardFlags;
    lGsStat = gsheetLastStatus; lGsPush = gsheetPushCount; lGsFail = gsheetFailCnt; lLastGsMs = lastGsheetPushMs;
    lAirT = uAirTemp; lAirH = uAirHum; lDewP = uDewPoint; lDhtOk = uDhtOk; lHullCond = uHullCondWarn;
    lSr04 = uHcsr04Cm; lSr04Ok = uHcsr04Ok; lLidar = uLidarCm; lLidarHz = uLidarHz; lAdsMask = uAdsMask;
    lLidarPwm = gcsLidarPwmReq; lTftPage = currentPage; lCamOk = gcsCamFrameValid; lCamHdr = gcsCamHdr;
    lSurf = gcsLayerSurf; lMid = gcsLayerMid; lBot = gcsLayerBot;
    copyStringSafe(hoRsnSnap, sizeof(hoRsnSnap), gcsLastHandoverReason);
    portEXIT_CRITICAL(&gcsDataMux);

    unsigned long onlineTimeoutMs = max(2800UL, lExpTxInt * 2UL + 800UL);
    bool s3Online = (lRxCnt > 0) && (nowMs >= lLastRx) && ((nowMs - lLastRx) < onlineTimeoutMs);
    bool okBAT = (lHw & HW_OK_BAT3S) != 0;
    int batPct = okBAT ? calcBattery3SPercent(lBat, lBatCells) : 0;
    char ipBuf[24];
    IPAddress lip = WiFi.localIP();
    snprintf(ipBuf, sizeof(ipBuf), "%u.%u.%u.%u", lip[0], lip[1], lip[2], lip[3]);
    bool staUp = (WiFi.status() == WL_CONNECTED);
    unsigned long ageMs = (lLastRx > 0 && nowMs >= lLastRx) ? (nowMs - lLastRx) : 0;
    uint8_t qGrade = calcQcvn08Grade(lPH, lDO, lNTU, lTDS);
    const char* qRank = getQcvn08RankCode(qGrade);
    const char* qCls  = getQcvn08Classification(lWQI, lPH, lTDS, lNTU, lDO);
    char hoRsnEsc[64];
    jsonEscapeInto(hoRsnEsc, sizeof(hoRsnEsc), hoRsnSnap);
    snprintf(
      json, sizeof(json),
      "{\"online\":%s,\"seq\":%lu,\"ph\":%.2f,\"do\":%.2f,\"tds\":%.0f,\"ec\":%.0f,\"ntu\":%.0f,"
      "\"temp\":%.1f,\"mtmp\":%.1f,\"s3t\":%.1f,\"gcst\":%.1f,\"wqi\":%d,\"dep\":%.2f,"
      "\"bat\":%.2f,\"cells\":%u,\"batpct\":%d,\"amp\":%.2f,\"watt\":%.2f,"
      "\"rssi\":%d,\"snr\":%.1f,\"roll\":%.1f,\"pitch\":%.1f,\"hdg\":%.0f,"
      "\"lat\":%.5f,\"lng\":%.5f,\"src\":\"%s\",\"jx\":%.2f,\"jy\":%.2f,"
      "\"hwm\":%u,\"adf\":%u,\"ct1\":%d,\"ct2\":%d,\"joy\":%s,\"alr\":%u,"
      "\"sats\":%u,\"spd\":%.2f,\"alt\":%.1f,\"homed\":%.1f,\"flags2\":%u,\"tgthdg\":%.0f,"
      "\"dist\":%.0f,\"dist_f\":%.0f,\"dist_l\":%.0f,\"dist_r\":%.0f,\"solv\":%.1f,\"bstv\":%.1f,\"solw\":%.1f,\"samp\":%.2f,\"pwrst\":%u,"
      "\"rtt\":%lu,\"lrec\":%lu,\"lcrc\":%lu,\"sw4c\":%s,"
      "\"ph_mv\":%u,\"tds_mv\":%u,\"ntu_mv\":%u,\"acs_mv\":%u,\"bat_mv\":%u,"
      "\"s3_heap\":%u,\"s3_bflags\":%u,"
      "\"btn1_ok\":%s,\"btn2_ok\":%s,\"btn3_ok\":%s,\"btn4_ok\":%s,"
      "\"gear\":%d,\"auto\":%s,"
      "\"stage\":%d,\"age\":%lu,\"uptime\":%lu,\"heap\":%u,"
      "\"cpu_mhz\":%lu,\"wifi_pwr\":%u,\"lora_pwr\":%u,\"lora_prof\":%u,\"sta_cool\":%s,\"qcvn\":\"%s\",\"qcvn_cls\":\"%s\","
      "\"adr\":%s,\"adr_rssi\":%.1f,\"tft_ms\":%lu,\"tft_max_ms\":%lu,\"lora_poll_us\":%lu,\"pkt_drop\":%lu,\"boot_strap\":%u,"
      "\"link_tier\":\"%s\",\"wifi_rx\":%lu,\"wifi_tx\":%lu,\"ho_cnt\":%lu,\"ho_rsn\":\"%s\",\"sim4g_trb\":%s,\"trilink\":%u,"
      "\"gsstat\":%d,\"gspush\":%lu,\"gsfail\":%lu,\"gslast\":%lu,"
      "\"air_temp\":%.1f,\"air_hum\":%.1f,\"dew_point\":%.1f,\"dht_ok\":%s,\"hull_cond_warn\":%s,"
      "\"hcsr04_cm\":%.1f,\"hcsr04_ok\":%s,\"lidar_cm\":%.1f,\"lidar_hz\":%.1f,\"lidar_rpm\":%d,\"ads_mask\":%u,"
      "\"lidar_pwm\":%u,\"tft_page\":%d,\"cam_ai\":{\"ok\":%s,\"class\":%u,\"class_id\":%u,\"label\":\"%s\",\"algae\":%u,\"algae_pct\":%u,\"mud\":%u,\"mud_pct\":%u,\"oil\":%u,\"oil_pct\":%u,\"debris\":%u,\"debris_pct\":%u,\"bright\":%u,\"bright_pct\":%u,\"fps_x10\":%u,\"flash_duty\":%u,\"flags\":%u,\"anomaly\":%s,\"person_detected\":%s},"
      "\"prf\":{\"s\":{\"v\":%s,\"ph\":%.2f,\"tds\":%.0f,\"ntu\":%.0f,\"t\":%.1f,\"do\":%.2f},"
      "\"m\":{\"v\":%s,\"ph\":%.2f,\"tds\":%.0f,\"ntu\":%.0f,\"t\":%.1f,\"do\":%.2f},"
      "\"b\":{\"v\":%s,\"ph\":%.2f,\"tds\":%.0f,\"ntu\":%.0f,\"t\":%.1f,\"do\":%.2f}},"
      "\"sta\":%s,\"wifi\":%d,\"ip\":\"%s\",\"fw\":\"%s\",\"proto\":%d,\"boot\":%lu}",
      s3Online ? "true" : "false", lSeq,
      safeJsonF(lPH), safeJsonF(lDO), safeJsonF(lTDS), safeJsonF(lEC), safeJsonF(lNTU),
      safeJsonF(lTemp), safeJsonF(lMpuT), safeJsonF(lS3T), safeJsonF(uGcsChipTemp), lWQI, safeJsonF(lDep),
      safeJsonF(lBat), (unsigned int)calcBatteryCellCount(safeJsonF(lBat), lBatCells), batPct, safeJsonF(lAmp), safeJsonF(lWatt),
      lRSSI, safeJsonF(lSNR), safeJsonF(lRoll), safeJsonF(lPitch), safeJsonF(lHdg),
      safeJsonD(lLat), safeJsonD(lLng), activeCtrlSrc, safeJsonF(joyNormX), safeJsonF(joyNormY),
      lHw, lAdf, lCT1, lCT2, joy1HardwarePresent ? "true" : "false", lAlr,
      lSats, safeJsonF(lSpd), safeJsonF(lAlt), safeJsonF(lHomeD), lFlags2, safeJsonF(lTgtHdg),
      safeJsonF(lDist), safeJsonF(lDistF), safeJsonF(lDistL), safeJsonF(lDistR),
      safeJsonF(lSolV), safeJsonF(lBstV), safeJsonF(lSolW), safeJsonF(lSAmp), (unsigned int)lPwrSt,
      lRttMs, (unsigned long)loraRecoveryCnt,
      (unsigned long)(crcErrorCnt + loraHwCrcErrCnt), sw4DisabledConflict ? "true" : "false",
      (unsigned int)lPhMv, (unsigned int)lTdsMv, (unsigned int)lNtuMv, (unsigned int)lAcsMv, (unsigned int)lBatMv,
      (unsigned int)((unsigned long)lS3HeapKb * 1024UL), (unsigned int)lS3BFlags,
      btnHwSafe[0] ? "true" : "false", btnHwSafe[1] ? "true" : "false",
      btnHwSafe[2] ? "true" : "false", btnHwSafe[3] ? "true" : "false",
      (int)speedGear, autoModeRequested ? "true" : "false",
      lStage, ageMs, nowMs / 1000UL, (unsigned int)ESP.getFreeHeap(),
      (unsigned long)gcsCpuMhz, (unsigned int)gcsWifiTxDbm, (unsigned int)gcsLoraTxPwr,
      (unsigned int)gcsLoraProfile, gcsStaPausedForCool ? "true" : "false", qRank, qCls,
      gcsLoraAdrEnabled ? "true" : "false", safeJsonF(gcsAdrRssiEma),
      (unsigned long)gcsTftDrawLastMs, (unsigned long)gcsTftDrawMaxMs,
      (unsigned long)gcsLoraPollMaxUs, (unsigned long)gcsPktDropCount,
      (unsigned int)gcsBootStrapMask,
      getActiveLinkTierName((uint8_t)gcsActiveLinkTier),
      (unsigned long)gcsWifiRxCount, (unsigned long)gcsWifiTxCount,
      (unsigned long)gcsHandoverCount, hoRsnEsc,
      gcsSim4gTurboRequested ? "true" : "false", (unsigned int)gcsTriLinkMode,
      lGsStat, lGsPush, lGsFail,
      (lLastGsMs > 0 && nowMs >= lLastGsMs) ? (nowMs - lLastGsMs) : 0UL,
      safeJsonF(lAirT), safeJsonF(lAirH), safeJsonF(lDewP),
      lDhtOk ? "true" : "false", lHullCond ? "true" : "false",
      safeJsonF(lSr04), lSr04Ok ? "true" : "false",
      safeJsonF(lLidar), safeJsonF(lLidarHz), (lLidarHz > 0.2f) ? (int)lroundf(lLidarHz * 60.0f) : 0, (unsigned int)lAdsMask,
      (unsigned int)lLidarPwm, lTftPage,
      lCamOk ? "true" : "false", (unsigned int)lCamHdr.aiClass, (unsigned int)lCamHdr.aiClass, getCamAiClassLabel(lCamHdr.aiClass),
      (unsigned int)lCamHdr.algaePct, (unsigned int)lCamHdr.algaePct, (unsigned int)lCamHdr.mudPct, (unsigned int)lCamHdr.mudPct,
      (unsigned int)lCamHdr.oilPct, (unsigned int)lCamHdr.oilPct, (unsigned int)lCamHdr.debrisPct, (unsigned int)lCamHdr.debrisPct,
      (unsigned int)lCamHdr.brightPct, (unsigned int)lCamHdr.brightPct, (unsigned int)lCamHdr.fpsX10, (unsigned int)lCamHdr.flashDuty, (unsigned int)lCamHdr.flags,
      (lCamHdr.flags & 0x04U) ? "true" : "false",
      (((lCamHdr.flags & 0x08U) != 0) || (lCamHdr.aiClass == CAM_AI_PERSON)) ? "true" : "false",
      lSurf.valid ? "true" : "false", safeJsonF(lSurf.ph), safeJsonF(lSurf.tds), safeJsonF(lSurf.ntu), safeJsonF(lSurf.temp), safeJsonF(lSurf.doMgL),
      lMid.valid  ? "true" : "false", safeJsonF(lMid.ph),  safeJsonF(lMid.tds),  safeJsonF(lMid.ntu),  safeJsonF(lMid.temp),  safeJsonF(lMid.doMgL),
      lBot.valid  ? "true" : "false", safeJsonF(lBot.ph),  safeJsonF(lBot.tds),  safeJsonF(lBot.ntu),  safeJsonF(lBot.temp),  safeJsonF(lBot.doMgL),
      staUp ? "true" : "false", staUp ? WiFi.RSSI() : 0, ipBuf,
      FW_VERSION, PROTOCOL_VERSION, (unsigned long)gcsBootCount
    );
    webServer.send_P(200, "application/json", json, strlen(json));
  });

  // 1. API TRẢ VỀ DỮ LIỆU LỊCH SỬ CHO THANH TRƯỢT TUA 3D (TIME SLIDER)
  webServer.on("/api/history", HTTP_GET, []() {
    size_t pos = 0;
    int n = snprintf(webJsonBuf, sizeof(webJsonBuf), "{\"ok\":true,\"rows\":[");
    if (n > 0) pos = (size_t)n;
    int rows = min(30, (int)GRAPH_PTS);
    for (int i = 0; i < rows && pos + 160 < sizeof(webJsonBuf); i++) {
      int idx = GRAPH_PTS - 1 - i;
      float phV = (histPH[idx] > 0.1f) ? histPH[idx] : 0.0f;
      float tV  = (histTemp[idx] > 0.1f) ? histTemp[idx] : 0.0f;
      int w = snprintf(webJsonBuf + pos, sizeof(webJsonBuf) - pos,
                       "%s{\"seq\":%lu,\"ph\":%.2f,\"temp\":%.1f,\"tds\":%d,\"ntu\":%d,\"wqi\":%d,\"depth\":%.2f,\"lat\":%.6f,\"lng\":%.6f}",
                       (i > 0) ? "," : "",
                       (unsigned long)(uS3SeqId > (unsigned long)i ? (uS3SeqId - i) : 1),
                       phV, tV, (int)histTDS[idx], (int)histNTU[idx], (int)histWQI[idx],
                       histDepth[idx], histLat[idx], histLng[idx]);
      if (w < 0 || pos + (size_t)w >= sizeof(webJsonBuf)) break;
      pos += (size_t)w;
    }
    if (pos + 3 <= sizeof(webJsonBuf)) {
      webJsonBuf[pos++] = ']';
      webJsonBuf[pos++] = '}';
      webJsonBuf[pos] = '\0';
    } else {
      snprintf(webJsonBuf, sizeof(webJsonBuf), "{\"ok\":true,\"rows\":[]}");
    }
    webServer.send(200, "application/json", webJsonBuf);
  });

  // 2. API TƯ VẤN AI DỰA TRÊN QUY CHUẨN QCVN 08:2023/BTNMT (WORST-PARAMETER)
  webServer.on("/api/ai_consult", HTTP_GET, []() {
    lastWebActivityMs = millis();
    uint8_t qGrade = calcQcvn08Grade(uPH, uDO, uNTU, uTDS);
    const char* qRank = getQcvn08RankCode(qGrade);
    const char* risk = getQcvn08Classification(uWQI, uPH, uTDS, uNTU, uDO);
    const char* badge = (qGrade == QCVN_GRADE_A) ? "emerald" : ((qGrade == QCVN_GRADE_B || qGrade == QCVN_GRADE_C) ? "amber" : ((qGrade == QCVN_GRADE_D) ? "red" : "cyan"));

    char diag[512];
    size_t dpos = 0;
    int dn = snprintf(diag, sizeof(diag), "Đánh giá QCVN 08:2023 Mức %s: ", qRank);
    if (dn > 0) dpos = (size_t)dn;
    size_t baseLen = dpos;
    if (qGrade == QCVN_UNRANKED && dpos < sizeof(diag)) {
      dn = snprintf(diag + dpos, sizeof(diag) - dpos, "Chưa có cảm biến nước hoạt động.");
      if (dn > 0) dpos = min(sizeof(diag) - 1, dpos + (size_t)dn);
    }
    if (uPH > 0.1f && (uPH < 6.5f || uPH > 8.5f) && dpos < sizeof(diag)) {
      dn = snprintf(diag + dpos, sizeof(diag) - dpos, "Độ pH vượt ngưỡng Mức A (6.5-8.5). ");
      if (dn > 0) dpos = min(sizeof(diag) - 1, dpos + (size_t)dn);
    }
    if (uDO > 0.1f && uDO < 5.0f && dpos < sizeof(diag)) {
      dn = snprintf(diag + dpos, sizeof(diag) - dpos, "Oxy hòa tan DO thấp (<5.0 mg/L). ");
      if (dn > 0) dpos = min(sizeof(diag) - 1, dpos + (size_t)dn);
    }
    if (uNTU > 50.0f && dpos < sizeof(diag)) {
      dn = snprintf(diag + dpos, sizeof(diag) - dpos, "Độ đục vượt 50 NTU. ");
      if (dn > 0) dpos = min(sizeof(diag) - 1, dpos + (size_t)dn);
    }
    if (uTDS > 750.0f && dpos < sizeof(diag)) {
      dn = snprintf(diag + dpos, sizeof(diag) - dpos, "Tổng khoáng TDS >750 ppm (nguy cơ nhiễm mặn). ");
      if (dn > 0) dpos = min(sizeof(diag) - 1, dpos + (size_t)dn);
    }
    if ((uS3BoardFlags & USV_BFLAG_LEAK_ALERT) && dpos < sizeof(diag)) {
      dn = snprintf(diag + dpos, sizeof(diag) - dpos, "KHẨN: Phát hiện rò nước khoang IP67! ");
      if (dn > 0) dpos = min(sizeof(diag) - 1, dpos + (size_t)dn);
    }
    if (qGrade != QCVN_UNRANKED && dpos == baseLen && dpos < sizeof(diag)) {
      snprintf(diag + dpos, sizeof(diag) - dpos, "Các thông số đạt chuẩn an toàn.");
    }

    static char diagEsc[640], riskEsc[128];
    jsonEscapeInto(diagEsc, sizeof(diagEsc), diag);
    jsonEscapeInto(riskEsc, sizeof(riskEsc), risk);
    snprintf(webJsonBuf, sizeof(webJsonBuf),
             "{\"grade\":\"%s\",\"risk_level\":\"%s\",\"badge_color\":\"%s\",\"diagnostics\":[\"%s\"]}",
             qRank, riskEsc, badge, diagEsc);
    webServer.send(200, "application/json", webJsonBuf);
  });

  webServer.on("/api/cmd", HTTP_POST, []() {
    lastWebActivityMs = millis();
    if (!requireWebAuth()) return;
    if (webServer.hasArg("page") || webServer.hasArg("tft_page")) {
      int p = constrain(webServer.arg(webServer.hasArg("page") ? "page" : "tft_page").toInt(), 0, TOTAL_TFT_PAGES - 1);
      bool pageChanged = false;
      portENTER_CRITICAL(&gcsDataMux);
      if (p != currentPage) {
        currentPage = p;
        pageChanged = true;
      }
      portEXIT_CRITICAL(&gcsDataMux);
      if (pageChanged) {
        drawCurrentStaticPage();
      }
      lastUiTick = 0;
      webServer.send(200, "text/plain", "OK");
      return;
    }
    if (webServer.hasArg("tft_recover") && webServer.arg("tft_recover").toInt() != 0) {
      gcsTftRecoveryReq = true;
      lastUiTick = 0;
      gcsPushLog("WEB: Reset TFT ILI9342");
      webServer.send(200, "text/plain", "OK");
      return;
    }
    if (webServer.hasArg("auto")) {
      bool on = (webServer.arg("auto").toInt() != 0);
      autoModeRequested = on;
      if (!on) webWinchOverride = 0;
      queueSpecialCmd(on ? "CMD:0,90,3" : "CMD:0,90,2");
      webServer.send(200, "text/plain", "OK");
      return;
    }
    if (webServer.hasArg("menu_exec")) {
      int mIdx = constrain(webServer.arg("menu_exec").toInt(), 0, GCS_MENU_COUNT - 1);
      gcsMenuIdx = mIdx;
      executeGcsMenuItem(mIdx);
      lastUiTick = 0;
      webServer.send(200, "text/plain", "OK");
      return;
    }
    if (webServer.hasArg("btn")) {
      int b = constrain(webServer.arg("btn").toInt(), 1, 4);
      triggerGcsFeatureButton((uint8_t)(b - 1), false);
      webServer.send(200, "text/plain", "OK");
      return;
    }
    if (webServer.hasArg("btn_long")) {
      int b = constrain(webServer.arg("btn_long").toInt(), 1, 4);
      triggerGcsFeatureButton((uint8_t)(b - 1), true);
      webServer.send(200, "text/plain", "OK");
      return;
    }
    if (webServer.hasArg("gear")) {
      int g = constrain(webServer.arg("gear").toInt(), 0, 2);
      speedGear = (SpeedGearMode)g;
      webServer.send(200, "text/plain", "OK");
      return;
    }
    if (webServer.hasArg("caljoy")) {
      calibrateJoystickCenterNow();
      webServer.send(200, "text/plain", "OK");
      return;
    }
    if (webServer.hasArg("cbat")) {
      float v = webServer.arg("cbat").toFloat();
      if (v >= 3.0f && v <= 18.0f) {
        targetCalibBatVolt    = v;
        pendingCalibBatToBuoy = true;
      }
      webServer.send(200, "text/plain", "OK");
      return;
    }
    if (webServer.hasArg("tare") || webServer.hasArg("cal_imu")) { queueSpecialCmd("CMD:0,90,9"); webServer.send(200, "text/plain", "OK"); return; }
    if (webServer.hasArg("obs_on"))  { queueSpecialCmd("CMD:0,90,23"); webServer.send(200, "text/plain", "OK"); return; }
    if (webServer.hasArg("obs_off")) { queueSpecialCmd("CMD:0,90,24"); webServer.send(200, "text/plain", "OK"); return; }
    if (webServer.hasArg("siren_off")) { queueSpecialCmd("CMD:0,90,25"); webServer.send(200, "text/plain", "OK"); return; }
    if (webServer.hasArg("find_buoy")) {
      char c[32];
      snprintf(c, sizeof(c), "CMD:%d,90,%d", (int)SIREN_PAT_FIND_BUOY, (int)WINCH_CMD_SIREN_PATTERN);
      queueSpecialCmd(c);
      webServer.send(200, "text/plain", "OK");
      return;
    }
    if (webServer.hasArg("siren")) {
      int pat = constrain(webServer.arg("siren").toInt(), 0, 99);
      char c[32];
      snprintf(c, sizeof(c), "CMD:%d,90,%d", pat, (int)WINCH_CMD_SIREN_PATTERN);
      queueSpecialCmd(c);
      webServer.send(200, "text/plain", "OK");
      return;
    }
    if (webServer.hasArg("lora_pwr")) {
      int pwr = constrain(webServer.arg("lora_pwr").toInt(), 10, 20);
      setGcsLoraTxPower((uint8_t)pwr);
      char c[32];
      snprintf(c, sizeof(c), "CMD:%d,90,%d", pwr, (int)WINCH_CMD_LORA_TX_PWR);
      queueSpecialCmd(c);
      webServer.send(200, "text/plain", "OK");
      return;
    }
    if (webServer.hasArg("lora_prof")) {
      int prof = constrain(webServer.arg("lora_prof").toInt(), 0, 4);
      char c[32];
      snprintf(c, sizeof(c), "CMD:%d,90,%d", prof, (int)WINCH_CMD_LORA_PROFILE);
      queueSpecialCmd(c);
      pendingGcsLoraProfileSwitch = (int8_t)prof;
      pendingGcsLoraSwitchReqMs = millis();
      webServer.send(200, "text/plain", "OK");
      return;
    }
    if (webServer.hasArg("adr")) {
      bool en = (webServer.arg("adr").toInt() != 0);
      gcsLoraAdrEnabled = en;
      gcsAdrWeakSinceMs = 0;
      gcsAdrStrongSinceMs = 0;
      if (!gcsPrefs.isKey("lora_adr") || gcsPrefs.getBool("lora_adr", false) != en) {
        gcsPrefs.putBool("lora_adr", en);
      }
      showGcsToast(en ? "LORA ADR: BAT" : "LORA ADR: TAT", en ? C_CYAN : C_ORANGE);
      Serial.printf("[GCS-ADR] Web toggle LoRa ADR -> %s\n", en ? "BAT" : "TAT");
      webServer.send(200, "text/plain", "OK");
      return;
    }
    if (webServer.hasArg("sim4g_turbo")) {
      gcsSim4gTurboRequested = (webServer.arg("sim4g_turbo").toInt() != 0);
      char c[28];
      snprintf(c, sizeof(c), "CMD:%d,90,%d", gcsSim4gTurboRequested ? 1 : 0, (int)WINCH_CMD_SIM4G_TURBO);
      queueSpecialCmd(c);
      showGcsToast(gcsSim4gTurboRequested ? "4G TURBO: BAT" : "4G TURBO: TAT", C_MINT);
      webServer.send(200, "text/plain", "OK");
      return;
    }
    if (webServer.hasArg("trilink")) {
      int md = constrain(webServer.arg("trilink").toInt(), 0, 2);
      gcsTriLinkMode = (TriLinkMode)md;
      char c[28];
      snprintf(c, sizeof(c), "CMD:%d,90,%d", md, (int)WINCH_CMD_WIFI_LINK_MODE);
      queueSpecialCmd(c);
      showGcsToast((md == 2) ? "TRI-LINK: CHI LORA" : "TRI-LINK: AUTO", C_AQUA);
      webServer.send(200, "text/plain", "OK");
      return;
    }
    if (webServer.hasArg("wp_abort")) {
      char c[32];
      snprintf(c, sizeof(c), "CMD:0,90,%d", (int)WINCH_CMD_WP_ABORT);
      queueSpecialCmd(c);
      webServer.send(200, "text/plain", "OK");
      return;
    }
    if (webServer.hasArg("cpu_mhz")) {
      int mhz = webServer.arg("cpu_mhz").toInt();
      if (mhz == 80 || mhz == 160 || mhz == 240) {
        gcsCpuMhz = (uint32_t)mhz;
        gcsManualCpuOverride = (mhz != 160);
        setCpuFrequencyMhz(gcsCpuMhz);
      }
      webServer.send(200, "text/plain", "OK");
      return;
    }
    if (webServer.hasArg("wifi_pwr")) {
      applyGcsWifiTxPower((uint8_t)constrain(webServer.arg("wifi_pwr").toInt(), 8, 19));
      webServer.send(200, "text/plain", "OK");
      return;
    }
    if (webServer.hasArg("ping")) {
      pingSeqCounter++;
      lastLoraPingSentMs = millis();
      char pCmd[32];
      snprintf(pCmd, sizeof(pCmd), "PING:%lu", (unsigned long)pingSeqCounter);
      queueSpecialCmd(pCmd);
      webServer.send(200, "text/plain", "OK");
      return;
    }
    if (webServer.hasArg("eco_on"))  { queueSpecialCmd("CMD:1,90,28"); webServer.send(200, "text/plain", "OK"); return; }
    if (webServer.hasArg("eco_off")) { queueSpecialCmd("CMD:0,90,28"); webServer.send(200, "text/plain", "OK"); return; }
    if (webServer.hasArg("ota_on"))  { queueSpecialCmd("CMD:0,90,29"); webServer.send(200, "text/plain", "OK"); return; }
    if (webServer.hasArg("ota_off")) { queueSpecialCmd("CMD:0,90,30"); webServer.send(200, "text/plain", "OK"); return; }
    if (webServer.hasArg("mag_mount")) {
      int mm = constrain(webServer.arg("mag_mount").toInt(), 0, 12);
      char c[32];
      snprintf(c, sizeof(c), "CMD:%d,90,31", mm);
      queueSpecialCmd(c);
      webServer.send(200, "text/plain", "OK");
      return;
    }
    if (webServer.hasArg("mag_north")) { queueSpecialCmd("CMD:0,90,32"); webServer.send(200, "text/plain", "OK"); return; }
    if (webServer.hasArg("mag_spin"))  { queueSpecialCmd("CMD:0,90,33"); webServer.send(200, "text/plain", "OK"); return; }
    if (webServer.hasArg("cells")) {
      uint8_t newCells = (uint8_t)constrain(webServer.arg("cells").toInt(), 0, 4);
      portENTER_CRITICAL(&gcsDataMux);
      uBatCellsCfg = newCells;
      portEXIT_CRITICAL(&gcsDataMux);
      char c[32];
      snprintf(c, sizeof(c), "CMD:%u,90,27", (unsigned int)newCells);
      queueSpecialCmd(c);
      webServer.send(200, "text/plain", "OK");
      return;
    }
    if (webServer.hasArg("home") || webServer.hasArg("sethome")) {
      if (uGpsFixValid && (uLat != 0.0 || uLng != 0.0)) {
        homeLat = uLat;
        homeLng = uLng;
      }
      queueSpecialCmd("CMD:0,90,6");
      webServer.send(200, "text/plain", "OK");
      return;
    }
    if (webServer.hasArg("goto"))    { queueSpecialCmd("CMD:0,90,10"); webServer.send(200, "text/plain", "OK"); return; }
    if (webServer.hasArg("winch_home")){ autoModeRequested = false; webWinchOverride = 0; queueSpecialCmd("CMD:0,90,2"); webServer.send(200, "text/plain", "OK"); return; }
    if (webServer.hasArg("winch_stop")){ autoModeRequested = false; webWinchOverride = 0; queueSpecialCmd("CMD:0,90,7"); webServer.send(200, "text/plain", "OK"); return; }
    if (webServer.hasArg("winch_down")){
      webMotorOverride = 0;
      webRudderOverride = 90;
      autoModeRequested = false; webWinchOverride = WINCH_CMD_DOWN;
      unsigned long exp = millis() + 2500UL;
      webOverrideExpireMs = (exp == 0) ? 1UL : exp;
      webServer.send(200, "text/plain", "OK");
      return;
    }
    if (webServer.hasArg("clean"))   { queueSpecialCmd("CMD:0,90,19"); webServer.send(200, "text/plain", "OK"); return; }
    if (webServer.hasArg("sample"))  { queueSpecialCmd("CMD:0,90,18"); webServer.send(200, "text/plain", "OK"); return; }
    if (webServer.hasArg("stopall")) {
      autoModeRequested = false;
      webMotorOverride  = 0;
      webRudderOverride = 90;
      webWinchOverride  = 0;
      queueSpecialCmd("CMD:0,90,11");
      webServer.send(200, "text/plain", "OK");
      return;
    }
    if (webServer.hasArg("hdg_on"))  { queueSpecialCmd("CMD:0,90,4");  webServer.send(200, "text/plain", "OK"); return; }
    if (webServer.hasArg("hdg_off")) { queueSpecialCmd("CMD:0,90,5");  webServer.send(200, "text/plain", "OK"); return; }
    if (webServer.hasArg("inch_dn")) { queueSpecialCmd("CMD:0,90,14"); webServer.send(200, "text/plain", "OK"); return; }
    if (webServer.hasArg("inch_up")) { queueSpecialCmd("CMD:0,90,15"); webServer.send(200, "text/plain", "OK"); return; }
    if (webServer.hasArg("anchor_on")){ queueSpecialCmd("CMD:0,90,16"); webServer.send(200, "text/plain", "OK"); return; }
    if (webServer.hasArg("anchor_off")){ queueSpecialCmd("CMD:0,90,17"); webServer.send(200, "text/plain", "OK"); return; }
    if (webServer.hasArg("report"))  { queueSpecialCmd("CMD:0,90,13"); webServer.send(200, "text/plain", "OK"); return; }
    if (webServer.hasArg("emerg") || webServer.hasArg("estop")) {
      queueEmergencyStopNow();
      gcsPushLog("WEB E-STOP KHAN CAP!");
      webServer.send(200, "text/plain", "OK");
      return;
    }
    if (webServer.hasArg("debris")) {
      if (webServer.arg("debris").toInt() != 0) {
        char c[28];
        snprintf(c, sizeof(c), "CMD:0,90,%d", (int)WINCH_CMD_REVERSE_DEBRIS);
        queueSpecialCmd(c);
        showGcsToast("WEB: GO RAC CHAN VIT!", C_AMBER);
        gcsPushLog("WEB: Go rac chan vit (CMD40)");
      }
      webServer.send(200, "text/plain", "OK");
      return;
    }
    if (webServer.hasArg("bin_mode")) {
      int bm = constrain(webServer.arg("bin_mode").toInt(), 0, 2);
      gcsBinTeleModeReq = (uint8_t)bm;
      char c[28];
      snprintf(c, sizeof(c), "CMD:%d,90,%d", bm, (int)WINCH_CMD_BINARY_TELE_MODE);
      queueSpecialCmd(c);
      showGcsToast((bm == 2) ? "LORA: BINARY 86B" : ((bm == 1) ? "LORA: DUAL MODE" : "LORA: CSV MODE"), C_AQUA);
      gcsPushLog("WEB: LoRa bin_mode=%d", bm);
      webServer.send(200, "text/plain", "OK");
      return;
    }
    if (webServer.hasArg("lidar_pwm")) {
      int lp = constrain(webServer.arg("lidar_pwm").toInt(), 0, 255);
      gcsLidarPwmReq = (uint8_t)lp;
      char c[28];
      snprintf(c, sizeof(c), "CMD:%d,90,%d", lp, (int)WINCH_CMD_LIDAR_PWM);
      queueSpecialCmd(c);
      char tMsg[32];
      snprintf(tMsg, sizeof(tMsg), "WEB: RADA PWM=%d", lp);
      showGcsToast(tMsg, lp == 0 ? C_CORAL : C_AQUA);
      gcsPushLog("WEB: Rada PWM=%d", lp);
      webServer.send(200, "text/plain", "OK");
      return;
    }
    if (webServer.hasArg("cam_flash")) {
      int duty = constrain(webServer.arg("cam_flash").toInt(), 0, 255);
      portENTER_CRITICAL(&gcsDataMux);
      gcsCamFlashOn   = (duty > 0);
      gcsCamAutoFlash = false;
      reqCamCtrlVal   = duty;
      reqCamCtrlVar   = 1;
      portEXIT_CRITICAL(&gcsDataMux);
      showGcsToast(duty > 0 ? "CAM: BAT DEN FLASH" : "CAM: TAT DEN FLASH", duty > 0 ? C_AMBER : C_SLATE);
      lastUiTick = 0;
      webServer.send(200, "text/plain", "OK");
      return;
    }
    if (webServer.hasArg("cam_wb")) {
      bool en = (webServer.arg("cam_wb").toInt() != 0);
      portENTER_CRITICAL(&gcsDataMux);
      gcsCamUnderwater = en;
      reqCamCtrlVal    = en ? 1 : 0;
      reqCamCtrlVar    = 3;
      portEXIT_CRITICAL(&gcsDataMux);
      showGcsToast(en ? "CAM: CHE DO DUOI NUOC" : "CAM: CHE DO MAT NUOC", C_AQUA);
      lastUiTick = 0;
      webServer.send(200, "text/plain", "OK");
      return;
    }
    if (webServer.hasArg("cam_af")) {
      gcsCamAutoFlash = (webServer.arg("cam_af").toInt() != 0);
      portENTER_CRITICAL(&gcsDataMux);
      reqCamCtrlVal   = gcsCamAutoFlash ? 1 : 0;
      reqCamCtrlVar   = 2;
      portEXIT_CRITICAL(&gcsDataMux);
      showGcsToast(gcsCamAutoFlash ? "CAM: AUTO-FLASH BAT" : "CAM: AUTO-FLASH TAT", gcsCamAutoFlash ? C_MINT : C_SLATE);
      webServer.send(200, "text/plain", "OK");
      return;
    }
    if (webServer.hasArg("cal_ph")) {
      int pt = webServer.arg("cal_ph").toInt();
      int ptCmd = (pt == 4 || pt == 7 || pt == 9 || pt == 10 || pt == 400 || pt == 401 || pt == 686 || pt == 700 || pt == 918 || pt == 1001) ? pt : 7;
      char c[32];
      snprintf(c, sizeof(c), "CMD:%d,90,20", ptCmd);
      queueSpecialCmd(c);
      webServer.send(200, "text/plain", "OK");
      return;
    }
    if (webServer.hasArg("dp_rad")) {
      int dm = constrain(webServer.arg("dp_rad").toInt(), 5, 100);
      char c[32];
      snprintf(c, sizeof(c), "CMD:%d,90,21", dm);
      queueSpecialCmd(c);
      webServer.send(200, "text/plain", "OK");
      return;
    }
    if (webServer.hasArg("tx_int")) {
      int ms = constrain(webServer.arg("tx_int").toInt(), 100, 5000);
      portENTER_CRITICAL(&gcsDataMux);
      gcsExpectedTxIntervalMs = (unsigned long)ms;
      portEXIT_CRITICAL(&gcsDataMux);
      char c[32];
      snprintf(c, sizeof(c), "CMD:%d,90,22", ms);
      queueSpecialCmd(c);
      webServer.send(200, "text/plain", "OK");
      return;
    }
    if (webServer.hasArg("hdg")) {
      int deg = constrain(webServer.arg("hdg").toInt(), 0, 359);
      char c[32];
      snprintf(c, sizeof(c), "CMD:%d,90,12", deg);
      queueSpecialCmd(c);
      webServer.send(200, "text/plain", "OK");
      return;
    }
    if (webServer.hasArg("sync")) {
      pendingSyncUrlToBuoy = true;
      webServer.send(200, "text/plain", "OK");
      return;
    }
    if (webServer.hasArg("push")) {
      bool isPrf = (webServer.arg("push") == "profile");
      triggerGoogleSheetsPush(isPrf);
      webServer.send(200, "text/plain", "OK");
      return;
    }
    if (webServer.hasArg("m")) webMotorOverride  = constrain(webServer.arg("m").toInt(), -255, 255);
    if (webServer.hasArg("r")) webRudderOverride = constrain(webServer.arg("r").toInt(), 45, 135);
    if (webServer.hasArg("w")) {
      webWinchOverride = constrain(webServer.arg("w").toInt(), 0, (int)WINCH_CMD_LIDAR_PWM);
      if (webWinchOverride == WINCH_CMD_AUTO_3LVL) {
        autoModeRequested = true;
      } else if (webWinchOverride == WINCH_CMD_EMERGENCY_STOP) {
        queueEmergencyStopNow();
        gcsPushLog("WEB E-STOP KHAN CAP!");
        webServer.send(200, "text/plain", "OK");
        return;
      } else if (webWinchOverride != 0) {
        // Lệnh tời thủ công (DỪNG / HẠ / THU HOME) phải hủy chế độ Auto 3 tầng,
        // giống hành vi công tắc vật lý SW5/SW6 — tránh Auto bật lại sau 2.5s.
        autoModeRequested = false;
      }
    }
    webOverrideExpireMs = millis() + 2500UL;
    webServer.send(200, "text/plain", "OK");
  });

  webServer.on("/api/wifi_scan", HTTP_GET, []() {
    // P1-1: Bảo vệ xác thực + Quét Wi-Fi Non-blocking (async + poll)
    if (!requireWebAuth()) return;
    unsigned long nowMs = millis();
    if (cachedWifiScanJson.length() > 0 && (nowMs - lastWifiScanMs < 10000UL)) {
      webServer.send(200, "application/json", cachedWifiScanJson);
      return;
    }
    int n = WiFi.scanComplete();
    if (n == WIFI_SCAN_RUNNING) {
      webServer.send(202, "application/json", "{\"ok\":true,\"scanning\":true,\"networks\":[]}");
      return;
    }
    if (n >= 0) {
      size_t pos = 0;
      int hdr = snprintf(webJsonBuf, sizeof(webJsonBuf), "{\"ok\":true,\"networks\":[");
      if (hdr > 0) pos = (size_t)hdr;
      int written = 0;
      for (int i = 0; i < n && pos + 150 < sizeof(webJsonBuf); i++) {
        char ssidEsc[110];
        jsonEscapeInto(ssidEsc, sizeof(ssidEsc), WiFi.SSID(i).c_str());
        int w = snprintf(webJsonBuf + pos, sizeof(webJsonBuf) - pos,
                         "%s{\"ssid\":\"%s\",\"rssi\":%d,\"enc\":%s}",
                         (written > 0) ? "," : "",
                         ssidEsc, (int)WiFi.RSSI(i),
                         (WiFi.encryptionType(i) != WIFI_AUTH_OPEN) ? "true" : "false");
        if (w < 0 || pos + (size_t)w >= sizeof(webJsonBuf)) break;
        pos += (size_t)w;
        written++;
      }
      if (pos + 3 <= sizeof(webJsonBuf)) {
        webJsonBuf[pos++] = ']';
        webJsonBuf[pos++] = '}';
        webJsonBuf[pos] = '\0';
      } else {
        snprintf(webJsonBuf, sizeof(webJsonBuf), "{\"ok\":true,\"networks\":[]}");
      }
      finishGcsWifiScan(wifiScanPausedSta);
      wifiScanPausedSta = false;
      lastWifiScanMs = nowMs;
      cachedWifiScanJson = webJsonBuf;
      webServer.send_P(200, "application/json", webJsonBuf, strlen(webJsonBuf));
      return;
    }

    if (gcsWifiBusyWithTls) {
      webServer.send(202, "application/json", "{\"ok\":true,\"scanning\":true,\"busy\":true,\"networks\":[]}");
      return;
    }
    gcsWifiTransitionPause = true;
    wifiScanPausedSta = (WiFi.status() != WL_CONNECTED && strlen(staWifiSsid) > 0);
    if (WiFi.getMode() == WIFI_AP) {
      WiFi.mode(WIFI_AP_STA);
    }
    if (wifiScanPausedSta) {
      WiFi.setAutoReconnect(false);
      WiFi.disconnect(false, false);
    }
    WiFi.scanNetworks(true, false);
    webServer.send(202, "application/json", "{\"ok\":true,\"scanning\":true,\"networks\":[]}");
  });

  webServer.on("/api/config", HTTP_GET, []() {
    if (!requireWebAuth()) return;
    // Thoát JSON trước khi ghép chuỗi (SSID/URL có thể chứa " hoặc \)
    static char urlEsc[400], discEsc[460], srvEsc[400], ssidEsc[110], ipEsc[40], apEsc[40], mdnsEsc[40];
    char tmpUrl[320], tmpDisc[360], tmpSrv[220];
    bool hasSrvKey = false;
    portENTER_CRITICAL(&gcsDataMux);
    copyStringSafe(tmpUrl, sizeof(tmpUrl), gsheetScriptUrl);
    copyStringSafe(tmpDisc, sizeof(tmpDisc), discordWebhookUrl);
    copyStringSafe(tmpSrv, sizeof(tmpSrv), cloudServerUrl);
    hasSrvKey = (cloudApiKey[0] != '\0');
    portEXIT_CRITICAL(&gcsDataMux);

    char ipRaw[24];
    IPAddress lip = WiFi.localIP();
    snprintf(ipRaw, sizeof(ipRaw), "%u.%u.%u.%u", lip[0], lip[1], lip[2], lip[3]);

    jsonEscapeInto(urlEsc,   sizeof(urlEsc),   tmpUrl);
    jsonEscapeInto(discEsc,  sizeof(discEsc),  tmpDisc);
    jsonEscapeInto(srvEsc,   sizeof(srvEsc),   tmpSrv);
    jsonEscapeInto(ssidEsc,  sizeof(ssidEsc),  staWifiSsid);
    jsonEscapeInto(ipEsc,    sizeof(ipEsc),    ipRaw);
    jsonEscapeInto(apEsc,    sizeof(apEsc),    GCS_WIFI_SSID);
    jsonEscapeInto(mdnsEsc,  sizeof(mdnsEsc),  GCS_MDNS_HOST);

    static char json[1850];
    snprintf(
      json, sizeof(json),
      "{\"url\":\"%s\",\"discord\":\"%s\",\"srv_url\":\"%s\",\"has_srv_key\":%s,\"ssid\":\"%s\",\"has_pass\":%s,\"ap\":\"%s\",\"ip\":\"%s\","
      "\"sta\":%s,\"fw\":\"%s\",\"boot\":%lu,\"uptime\":%lu,\"heap\":%u,\"mdns\":\"http://%s.local\"}",
      urlEsc, discEsc, srvEsc, hasSrvKey ? "true" : "false", ssidEsc, strlen(staWifiPass) ? "true" : "false",
      apEsc, ipEsc,
      (WiFi.status() == WL_CONNECTED) ? "true" : "false",
      FW_VERSION, (unsigned long)gcsBootCount, millis() / 1000UL,
      (unsigned int)ESP.getFreeHeap(), mdnsEsc
    );
    webServer.send_P(200, "application/json", json, strlen(json));
  });

  webServer.on("/api/config", HTTP_POST, []() {
    if (!requireWebAuth()) return;
    bool changedWifi = false;
    bool changedToken = false;
    if (webServer.hasArg("ap_pass")) {
      String ap = webServer.arg("ap_pass"); ap.trim();
      if (ap.length() >= 8) copyStringSafe(apWifiPass, sizeof(apWifiPass), ap.c_str());
    }
    if (webServer.hasArg("adm_tok")) {
      String tk = webServer.arg("adm_tok"); tk.trim();
      if (tk.length() >= 4 && !chemConstTimeEq(tk.c_str(), gcsAdminToken)) {
        portENTER_CRITICAL(&gcsDataMux);
        copyStringSafe(gcsAdminToken, sizeof(gcsAdminToken), tk.c_str());
        portEXIT_CRITICAL(&gcsDataMux);
        ensureGcsSessionToken(true);
        changedToken = true;
      }
    }
    if (webServer.hasArg("url")) {
      String u = webServer.arg("url");
      u.trim();
      if (u.length() == 0 || isValidGoogleScriptUrl(u.c_str())) {
        portENTER_CRITICAL(&gcsDataMux);
        copyStringSafe(gsheetScriptUrl, sizeof(gsheetScriptUrl), u.c_str());
        pendingSyncUrlToBuoy = true;
        portEXIT_CRITICAL(&gcsDataMux);
      } else {
        webServer.send(400, "application/json", "{\"ok\":false,\"err\":\"URL phai bat dau bang https://script.google.com va khong chua YOUR_SCRIPT_ID\"}");
        return;
      }
    }
    if (webServer.hasArg("discord")) {
      String d = webServer.arg("discord");
      d.trim();
      if (d.length() == 0 || isValidDiscordWebhookUrl(d.c_str())) {
        portENTER_CRITICAL(&gcsDataMux);
        copyStringSafe(discordWebhookUrl, sizeof(discordWebhookUrl), d.c_str());
        portEXIT_CRITICAL(&gcsDataMux);
      } else {
        webServer.send(400, "application/json", "{\"ok\":false,\"err\":\"Discord Webhook phai bat dau bang https://discord.com/api/webhooks/ hoac https://discordapp.com/api/webhooks/\"}");
        return;
      }
    }
    if (webServer.hasArg("srv_url")) {
      String su = webServer.arg("srv_url");
      su.trim();
      bool suBad = false;
      for (size_t i = 0; i < (size_t)su.length(); i++) {
        unsigned char ch = (unsigned char)su[i];
        if (ch <= 0x20 || ch >= 0x7F || ch == '"' || ch == '\'') { suBad = true; break; }
      }
      if (!suBad && (su.length() == 0 || su.startsWith("http://") || su.startsWith("https://"))) {
        portENTER_CRITICAL(&gcsDataMux);
        copyStringSafe(cloudServerUrl, sizeof(cloudServerUrl), su.c_str());
        portEXIT_CRITICAL(&gcsDataMux);
      } else {
        webServer.send(400, "application/json", "{\"ok\":false,\"err\":\"srv_url phai bat dau bang http:// hoac https:// va khong chua ky tu dieu khien\"}");
        return;
      }
    }
    if (webServer.hasArg("srv_key")) {
      String sk = webServer.arg("srv_key");
      sk.trim();
      bool skBad = false;
      for (size_t i = 0; i < (size_t)sk.length(); i++) {
        unsigned char ch = (unsigned char)sk[i];
        if (ch < 0x20 || ch >= 0x7F || ch == '"' || ch == '\'') { skBad = true; break; }
      }
      if (skBad) {
        webServer.send(400, "application/json", "{\"ok\":false,\"err\":\"srv_key chua ky tu dieu khien khong hop le\"}");
        return;
      }
      if (sk.length() > 0) {
        portENTER_CRITICAL(&gcsDataMux);
        copyStringSafe(cloudApiKey, sizeof(cloudApiKey), sk.c_str());
        portEXIT_CRITICAL(&gcsDataMux);
      }
    }
    if (webServer.hasArg("ssid")) {
      String s = webServer.arg("ssid"); s.trim();
      // Dashboard KHONG gui lai mat khau (o trong) khi nguoi dung chi sua URL/SSID.
      // Vi vay: khong co arg "pass" => giu nguyen mat khau cu, tranh xoa nham.
      bool passProvided = webServer.hasArg("pass");
      String p = passProvided ? webServer.arg("pass") : String(staWifiPass);
      if (hasInvalidRfFieldChars(s.c_str()) || (passProvided && hasInvalidRfFieldChars(p.c_str()))) {
        webServer.send(400, "application/json", "{\"ok\":false,\"err\":\"SSID/Pass chua ky tu cam (|, ~, *, control)\"}");
        return;
      }
      if (strcmp(s.c_str(), staWifiSsid) != 0 || (passProvided && strcmp(p.c_str(), staWifiPass) != 0)) {
        copyStringSafe(staWifiSsid, sizeof(staWifiSsid), s.c_str());
        copyStringSafe(staWifiPass, sizeof(staWifiPass), p.c_str());
        changedWifi = true;
      }
    }
    saveGcsConfig();
    if (changedToken) {
      syncArduinoOtaSecurity();
    }
    webServer.send(200, "application/json", "{\"ok\":true}");
    if (changedWifi) {
      Serial.printf("[GCS-WIFI] Dang ket noi lai STA: %s\n", strlen(staWifiSsid) ? staWifiSsid : "(off)");
      gcsWifiTransitionPause = true;
      unsigned long wStart = millis();
      while (gcsWifiBusyWithTls && (millis() - wStart < 500UL)) { esp_task_wdt_reset(); delay(5); }
      WiFi.disconnect(true);
      delay(100);
      gcsStaPausedForCool = false;
      lastStaRetryMs = millis();
      staAttemptStartMs = lastStaRetryMs;
      if (strlen(staWifiSsid) > 0) {
        WiFi.mode(WIFI_AP_STA);
        WiFi.setAutoReconnect(true);
        WiFi.begin(staWifiSsid, staWifiPass);
        char wCmd[104];
        snprintf(wCmd, sizeof(wCmd), "WIFI:%s|%s", staWifiSsid, staWifiPass);
        queueSpecialCmd(wCmd);
      } else {
        WiFi.mode(WIFI_AP);
      }
      gcsWifiTransitionPause = false;
    }
  });

  webServer.on("/api/cam_config", HTTP_ANY, []() {
    if (!requireWebAuth()) return;
    if (webServer.method() == HTTP_POST) {
      char newUrl[128] = "";
      if (webServer.hasArg("url")) {
        copyStringSafe(newUrl, sizeof(newUrl), webServer.arg("url").c_str());
      } else if (webServer.hasArg("stream_url")) {
        copyStringSafe(newUrl, sizeof(newUrl), webServer.arg("stream_url").c_str());
      } else if (webServer.hasArg("plain")) {
        const char* pBody = webServer.arg("plain").c_str();
        if (!extractJsonStrField(pBody, "stream_url", newUrl, sizeof(newUrl))) {
          extractJsonStrField(pBody, "url", newUrl, sizeof(newUrl));
        }
      }
      if (!isValidCamStreamUrl(newUrl)) {
        webServer.send(400, "application/json", "{\"ok\":false,\"err\":\"URL Camera phai la http:// hoac https://\"}");
        return;
      }
      portENTER_CRITICAL(&gcsDataMux);
      copyStringSafe(gcsCamUrl, sizeof(gcsCamUrl), newUrl);
      portEXIT_CRITICAL(&gcsDataMux);
      gcsPrefs.putString("cam_url", newUrl);
    }
    char camUrlLocal[128];
    portENTER_CRITICAL(&gcsDataMux);
    copyStringSafe(camUrlLocal, sizeof(camUrlLocal), gcsCamUrl);
    portEXIT_CRITICAL(&gcsDataMux);
    char cEsc[200], out[320];
    jsonEscapeInto(cEsc, sizeof(cEsc), camUrlLocal);
    snprintf(out, sizeof(out),
             "{\"ok\":true,\"url\":\"%s\",\"stream_url\":\"%s\",\"config\":{\"stream_url\":\"%s\"}}",
             cEsc, cEsc, cEsc);
    webServer.send(200, "application/json", out);
  });

  webServer.on("/api/survey_grid", HTTP_POST, []() {
    lastWebActivityMs = millis();
    if (!requireWebAuth()) return;
    double wLat[12], wLng[12];
    int wpCount = 0;
    if (webServer.hasArg("plain")) {
      String body = webServer.arg("plain");
      int pos = 0;
      while (wpCount < 12) {
        int latIdx = body.indexOf("\"lat\"", pos);
        if (latIdx < 0) break;
        int colonLat = body.indexOf(':', latIdx);
        int lngIdx = body.indexOf("\"lng\"", latIdx);
        int colonLng = (lngIdx >= 0) ? body.indexOf(':', lngIdx) : -1;
        if (colonLat < 0 || colonLng < 0) break;
        double la = atof(body.c_str() + colonLat + 1);
        double ln = atof(body.c_str() + colonLng + 1);
        if (la >= -90.0 && la <= 90.0 && ln >= -180.0 && ln <= 180.0 && (fabs(la) > 0.0001 || fabs(ln) > 0.0001)) {
          wLat[wpCount] = la;
          wLng[wpCount] = ln;
          wpCount++;
        }
        pos = colonLng + 1;
      }
    } else if (webServer.hasArg("pts")) {
      String pts = webServer.arg("pts");
      int start = 0;
      while (start < (int)pts.length() && wpCount < 12) {
        int sep = pts.indexOf(';', start);
        if (sep < 0) sep = pts.length();
        String item = pts.substring(start, sep);
        int comma = item.indexOf(',');
        if (comma > 0) {
          double la = item.substring(0, comma).toDouble();
          double ln = item.substring(comma + 1).toDouble();
          if (la >= -90.0 && la <= 90.0 && ln >= -180.0 && ln <= 180.0 && (fabs(la) > 0.0001 || fabs(ln) > 0.0001)) {
            wLat[wpCount] = la;
            wLng[wpCount] = ln;
            wpCount++;
          }
        }
        start = sep + 1;
      }
    }
    if (wpCount <= 0) {
      webServer.send(400, "application/json", "{\"ok\":false,\"err\":\"Khong tim thay toa do diem luoi hop le!\"}");
      return;
    }
    queueSpecialCmd("WP_CLEAR");
    for (int i = 0; i < wpCount; i++) {
      char wpCmd[48];
      snprintf(wpCmd, sizeof(wpCmd), "WP_ADD:%.6f,%.6f", wLat[i], wLng[i]);
      queueSpecialCmd(wpCmd);
    }
    queueSpecialCmd("WP_START");
    char resp[64];
    snprintf(resp, sizeof(resp), "{\"ok\":true,\"count\":%d}", wpCount);
    webServer.send(200, "application/json", resp);
  });

  webServer.on("/api/sar_victim", HTTP_POST, []() {
    lastWebActivityMs = millis();
    if (!requireWebAuth()) return;
    int conf = 85, drop = 0;
    double lat = 0.0, lng = 0.0;
    portENTER_CRITICAL(&gcsDataMux);
    lat = uLat; lng = uLng;
    portEXIT_CRITICAL(&gcsDataMux);
    if (webServer.hasArg("conf")) conf = constrain(webServer.arg("conf").toInt(), 0, 100);
    if (webServer.hasArg("drop")) drop = webServer.arg("drop").toInt() ? 1 : 0;
    if (webServer.hasArg("lat"))  lat  = webServer.arg("lat").toDouble();
    if (webServer.hasArg("lng"))  lng  = webServer.arg("lng").toDouble();
    if (webServer.hasArg("plain")) {
      const char* pBody = webServer.arg("plain").c_str();
      conf = constrain((int)extractJsonNumField(pBody, "conf", conf), 0, 100);
      drop = ((int)extractJsonNumField(pBody, "drop", extractJsonNumField(pBody, "auto_drop", drop))) ? 1 : 0;
      lat  = extractJsonNumField(pBody, "lat", lat);
      lng  = extractJsonNumField(pBody, "lng", lng);
    }
    if (!isfinite(lat) || !isfinite(lng) || lat < -90.0 || lat > 90.0 || lng < -180.0 || lng > 180.0) {
      webServer.send(400, "application/json", "{\"ok\":false,\"err\":\"Toa do lat/lng khong hop le!\"}");
      return;
    }
    char vCmd[96];
    snprintf(vCmd, sizeof(vCmd), "VICTIM:%d,%.6f,%.6f,%d", conf, lat, lng, drop);
    queueSpecialCmd(vCmd);
    webServer.send(200, "application/json", "{\"ok\":true}");
  });

  webServer.on("/api/vision_report", HTTP_POST, []() {
    lastWebActivityMs = millis();
    if (!requireWebAuth()) return;
    static unsigned long lastVisionReportMs = 0;
    unsigned long nowMs = millis();
    if (lastVisionReportMs != 0 && (nowMs - lastVisionReportMs < 10000UL)) {
      webServer.send(429, "application/json", "{\"ok\":false,\"err\":\"Rate limit 10s\"}");
      return;
    }
    lastVisionReportMs = nowMs;
    if (webServer.hasArg("plain")) {
      const char* pBody = webServer.arg("plain").c_str();
      int people = (int)extractJsonNumField(pBody, "water_people_count", 0);
      if (people > 0) {
        char vCmd[96];
        snprintf(vCmd, sizeof(vCmd), "VICTIM:88,%.6f,%.6f,0", uLat, uLng);
        queueSpecialCmd(vCmd);
      }
    }
    webServer.send(200, "application/json", "{\"ok\":true,\"src\":\"esp32_gcs\"}");
  });

  webServer.on("/api/reboot", HTTP_POST, []() {
    if (!requireWebAuth()) return;
    webServer.send(200, "text/plain", "REBOOTING");
    delay(300);
    ESP.restart();
  });

  webServer.on("/api/factory_reset", HTTP_POST, []() {
    if (!requireWebAuth()) return;
    webServer.send(200, "text/plain", "FACTORY_RESET");
    delay(300);
    gcsPrefs.clear();
    gcsPrefs.end();
    ESP.restart();
  });

  webServer.on("/api/discord_test", HTTP_GET, []() {
    if (!requireWebAuth()) return;
    if (WiFi.status() != WL_CONNECTED) {
      webServer.send(400, "application/json", "{\"ok\":false,\"err\":\"Trạm Bờ chưa kết nối Wi-Fi Internet! Vui lòng nhập SSID/Pass Wi-Fi và bấm Lưu Cấu Hình.\"}");
      return;
    }
    char dcUrlTmp[220];
    portENTER_CRITICAL(&gcsDataMux);
    copyStringSafe(dcUrlTmp, sizeof(dcUrlTmp), discordWebhookUrl);
    portEXIT_CRITICAL(&gcsDataMux);
    if (!isValidDiscordWebhookUrl(dcUrlTmp)) {
      webServer.send(400, "application/json", "{\"ok\":false,\"err\":\"Discord Webhook URL chưa nhập hoặc không hợp lệ (chỉ hỗ trợ https://discord.com/api/webhooks/...).\"}");
      return;
    }
    portENTER_CRITICAL(&gcsDataMux);
    reqPushDiscordTest = true;
    portEXIT_CRITICAL(&gcsDataMux);
    webServer.send(202, "application/json", "{\"ok\":true,\"queued\":true}");
  });

  webServer.on("/update", HTTP_GET, []() {
    webServer.send_P(200, "text/html", OTA_HTML);
  });

  webServer.on("/update", HTTP_POST,
    []() {
      bool wasAuth = otaUploadAuthorized;
      bool hdrOk   = otaHeaderChecked;
      otaUploadAuthorized = false;
      otaHeaderChecked    = false;
      if (!wasAuth) {
        webServer.send(401, "application/json", "{\"ok\":false,\"err\":\"OTA Unauthorized\"}");
        return;
      }
      bool ok = !Update.hasError() && hdrOk;
      webServer.sendHeader("Connection", "close");
      webServer.send(ok ? 200 : 400, "text/plain", ok ? "OK_REBOOTING" : "FAIL_INVALID_IMAGE");
      if (ok) { delay(500); ESP.restart(); }
      else { gcsOtaInProgress = false; }
    },
    []() {
      HTTPUpload& upload = webServer.upload();
      if (upload.status == UPLOAD_FILE_START) {
        esp_task_wdt_reset();
        otaHeaderChecked = false;
        if (gcsOtaInProgress) {
          otaUploadAuthorized = false;
          Serial.println("[GCS-OTA] Tu choi: OTA khac dang chay!");
          return;
        }
        otaUploadAuthorized = isWebAuthenticated();
        if (!otaUploadAuthorized) {
          Serial.println("[GCS-OTA] Tu choi OTA: Chua xac thuc Quan tri!");
          return;
        }
        gcsOtaInProgress = true;
        gcsOtaStartMs    = millis();
        Serial.printf("[GCS-OTA] Bat dau nap Web OTA: %s (%u bytes)\n", upload.filename.c_str(), upload.totalSize);
        if (!Update.begin(UPDATE_SIZE_UNKNOWN)) {
          Update.printError(Serial);
          gcsOtaInProgress = false;
          otaUploadAuthorized = false;
        } else if (webServer.hasArg("md5") && webServer.arg("md5").length() == 32) {
          Update.setMD5(webServer.arg("md5").c_str());
        }
      } else if (upload.status == UPLOAD_FILE_WRITE) {
        if (!otaUploadAuthorized) return;
        esp_task_wdt_reset();
        if (!otaHeaderChecked && upload.currentSize > 0) {
          // P0-2: Kiểm tra byte định danh ESP32 Firmware Image (0xE9)
          if (upload.buf[0] != 0xE9) {
            Serial.printf("[GCS-OTA] File khong hop le (magic=0x%02X != 0xE9) -> Huy OTA!\n", upload.buf[0]);
            Update.abort();
            gcsOtaInProgress = false;
            otaUploadAuthorized = false;
            return;
          }
          otaHeaderChecked = true;
        }
        if (Update.write(upload.buf, upload.currentSize) != upload.currentSize) Update.printError(Serial);
      } else if (upload.status == UPLOAD_FILE_END) {
        if (!otaUploadAuthorized) return;
        esp_task_wdt_reset();
        if (otaHeaderChecked && Update.end(true)) {
          Serial.printf("[GCS-OTA] NAP THANH CONG %u bytes. Dang khoi dong lai...\n", upload.totalSize);
        } else {
          Update.printError(Serial);
          Update.abort();
          gcsOtaInProgress = false;
          otaUploadAuthorized = false;
        }
      } else if (upload.status == UPLOAD_FILE_ABORTED) {
        if (!otaUploadAuthorized) return;
        Update.abort();
        gcsOtaInProgress    = false;
        otaUploadAuthorized = false;
        otaHeaderChecked    = false;
        Serial.println("[GCS-OTA] Upload Web bi ngat giua chung -> Da huy an toan.");
      }
    }
  );

  webServer.on("/generate_204", HTTP_GET, []() {
    webServer.sendHeader("Location", "http://192.168.4.1/", true);
    webServer.send(302, "text/plain", "");
  });
  webServer.on("/hotspot-detect.html", HTTP_GET, []() {
    webServer.sendHeader("Location", "http://192.168.4.1/", true);
    webServer.send(302, "text/plain", "");
  });
  webServer.on("/canonical.html", HTTP_GET, []() {
    webServer.sendHeader("Location", "http://192.168.4.1/", true);
    webServer.send(302, "text/plain", "");
  });
  webServer.on("/ncsi.txt", HTTP_GET, []() {
    webServer.send(200, "text/plain", "Microsoft NCSI");
  });
  webServer.on("/favicon.ico", HTTP_GET, []() {
    webServer.send(204, "text/plain", "");
  });
  webServer.on("/robots.txt", HTTP_GET, []() {
    webServer.send(200, "text/plain", "User-agent: *\nDisallow:\n");
  });
  webServer.onNotFound([]() {
    String host = webServer.hostHeader();
    String staIp = WiFi.localIP().toString();
    bool isKnownHost = host.startsWith("192.168.4.1") ||
                       host.startsWith("chemstation.local") ||
                       (WiFi.status() == WL_CONNECTED && staIp != "0.0.0.0" && host.startsWith(staIp));
    if (!isKnownHost && host.length() > 0) {
      webServer.sendHeader("Location", "http://192.168.4.1/", true);
      webServer.send(302, "text/plain", "");
      return;
    }
    webServer.send(404, "text/plain", "Not Found");
  });

  webServer.begin();
  Serial.printf("[GCS-WEB] Wi-Fi AP '%s' san sang tai http://192.168.4.1 (hoac http://%s.local)\n",
                GCS_WIFI_SSID, GCS_MDNS_HOST);

  ArduinoOTA.setPort(OTA_ARDUINO_PORT);
  ArduinoOTA.setHostname(GCS_MDNS_HOST);
  ArduinoOTA.setMdnsEnabled(false); // Da goi MDNS.begin() + MDNS.enableArduino() o tren
  ArduinoOTA.setRebootOnSuccess(true);
  ArduinoOTA.onStart([]() {
    gcsOtaInProgress = true;
    gcsOtaStartMs    = millis();
    esp_task_wdt_reset();
    Serial.printf("[GCS-OTA] Bat dau nap qua ArduinoOTA (%s)...\n",
                  (ArduinoOTA.getCommand() == U_FLASH) ? "Firmware" : "Filesystem");
  });
  ArduinoOTA.onProgress([](unsigned int progress, unsigned int total) {
    esp_task_wdt_reset();
    static uint8_t lastGcsPct = 255;
    if (total > 0) {
      uint8_t pct = (uint8_t)((progress * 100UL) / total);
      if (lastGcsPct == 255 || pct >= lastGcsPct + 10 || pct == 100) {
        lastGcsPct = pct;
        Serial.printf("[GCS-OTA] Tien do ArduinoOTA: %u%% (%u/%u B)\n", pct, progress, total);
      }
      if (pct >= 100) lastGcsPct = 255;
    }
  });
  ArduinoOTA.onEnd([]() {
    esp_task_wdt_reset();
    Serial.println("[GCS-OTA] ArduinoOTA THANH CONG! Dang khoi dong lai...");
  });
  ArduinoOTA.onError([](ota_error_t error) {
    gcsOtaInProgress = false;
    Serial.printf("[GCS-OTA] Loi ArduinoOTA [%u]\n", (unsigned int)error);
  });
  if (strlen(gcsAdminToken) > 0) {
    syncArduinoOtaSecurity();
  } else {
    Serial.println(F("[GCS-OTA] ArduinoOTA tam khoa do chua dat Admin Token (dat qua /api/config)."));
  }
}


void applyGcsWifiTxPower(uint8_t dbm) {
  gcsWifiTxDbm = constrain(dbm, 8, 19);
  wifi_power_t pwr = WIFI_POWER_13dBm;
  if (gcsWifiTxDbm <= 8) pwr = WIFI_POWER_8_5dBm;
  else if (gcsWifiTxDbm <= 11) pwr = WIFI_POWER_11dBm;
  else if (gcsWifiTxDbm <= 13) pwr = WIFI_POWER_13dBm;
  else if (gcsWifiTxDbm <= 15) pwr = WIFI_POWER_15dBm;
  else if (gcsWifiTxDbm <= 17) pwr = WIFI_POWER_17dBm;
  else pwr = WIFI_POWER_19_5dBm;
  WiFi.setTxPower(pwr);
}

void updateGcsThermalAndWifiSleep() {
  unsigned long now = millis();
  if (gcsOtaInProgress) return;

  // Ha xung CPU dong theo nhiet do chip ESP32 Tram Bo (>=64C -> 80MHz, <=55C -> 160MHz)
  if (uGcsChipTemp >= 64.0f && gcsCpuMhz > 80UL) {
    setCpuFrequencyMhz(80);
    gcsCpuMhz = getCpuFrequencyMhz();
    Serial.printf("[GCS-COOL] Nhiet do chip %.1fC >= 64C -> Ha xung CPU %luMHz\n",
                  uGcsChipTemp, (unsigned long)gcsCpuMhz);
  } else if (uGcsChipTemp > 1.0f && uGcsChipTemp <= 55.0f && gcsCpuMhz < 160UL && !gcsManualCpuOverride) {
    setCpuFrequencyMhz(160);
    gcsCpuMhz = getCpuFrequencyMhz();
    Serial.printf("[GCS-COOL] Nhiet do chip on dinh %.1fC -> Khoi phuc CPU %luMHz\n",
                  uGcsChipTemp, (unsigned long)gcsCpuMhz);
  }

  bool shouldSleep = (WiFi.softAPgetStationNum() == 0) && (now - lastWebActivityMs > 12000UL) &&
                     !gcsWifiBusyWithTls && !gcsWifiTransitionPause;
  if (shouldSleep && !gcsModemSleepActive) {
    WiFi.setSleep(true);
    gcsModemSleepActive = true;
  } else if (!shouldSleep && gcsModemSleepActive) {
    WiFi.setSleep(false);
    gcsModemSleepActive = false;
  }
}
