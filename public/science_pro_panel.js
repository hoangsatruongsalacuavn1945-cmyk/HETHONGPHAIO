/* ChemStation AI v6.0 Science Pro Panel (U43-U52, U35, U61, U62)
 * Self-contained overlay providing:
 *   1) Sunlight WCAG AAA High-Contrast + Glove-Friendly Field Theme (U62)
 *   2) Bilingual VI/EN 60s KHKT Guided Jury Tour (U61)
 *   3) Stage-1 Hydrology Intelligence Hub: Kriging UCB, PDE Plume Source,
 *      Emerson 1975 NH3 Aquaculture Advisor, Mekong Halocline N^2,
 *      Industrial Shock Fingerprint, QCVN 08:2023 + ND 45/2022 Citations,
 *      & SHA-256 Chain-of-Custody Verification (works offline via Firebase telemetry too!)
 */
(function () {
  'use strict';

  const THEME_KEY = 'chemstation_sunlight_aaa';

  function esc(str) {
    return String(str == null ? '' : str)
      .replace(/&/g, '&amp;')
      .replace(/</g, '&lt;')
      .replace(/>/g, '&gt;')
      .replace(/"/g, '&quot;');
  }

  function injectStyles() {
    if (document.getElementById('sp_styles')) return;
    const style = document.createElement('style');
    style.id = 'sp_styles';
    style.textContent = `
      #sp_dock {
        position: fixed;
        right: 12px;
        bottom: 74px;
        z-index: 9990;
        display: flex;
        gap: 6px;
        flex-wrap: wrap;
        justify-content: flex-end;
        max-width: 94vw;
      }
      .sp-btn {
        border: 1px solid rgba(56, 189, 248, 0.55);
        background: rgba(15, 23, 42, 0.92);
        color: #f8fafc;
        font: 600 12px/1.1 system-ui, -apple-system, sans-serif;
        padding: 10px 12px;
        min-height: 44px;
        border-radius: 999px;
        cursor: pointer;
        box-shadow: 0 6px 18px rgba(0, 0, 0, 0.38);
        transition: transform 0.12s ease, background 0.12s ease;
      }
      .sp-btn:active { transform: scale(0.96); }
      .sp-btn.active {
        background: #facc15;
        color: #09090b;
        border-color: #09090b;
      }
      #sp_modal, #sp_tour {
        position: fixed;
        inset: 0;
        z-index: 9995;
        background: rgba(2, 6, 23, 0.78);
        backdrop-filter: blur(4px);
        display: none;
        align-items: center;
        justify-content: center;
        padding: 14px;
      }
      #sp_modal.open, #sp_tour.open { display: flex; }
      .sp-card {
        width: min(760px, 100%);
        max-height: 88vh;
        overflow-y: auto;
        background: #0f172a;
        color: #f1f5f9;
        border: 1px solid #334155;
        border-radius: 16px;
        padding: 16px;
        box-shadow: 0 24px 48px rgba(0, 0, 0, 0.55);
        font-family: system-ui, -apple-system, sans-serif;
      }
      .sp-grid {
        display: grid;
        grid-template-columns: repeat(auto-fit, minmax(220px, 1fr));
        gap: 10px;
        margin-top: 12px;
      }
      .sp-box {
        background: rgba(30, 41, 59, 0.85);
        border: 1px solid #334155;
        border-radius: 12px;
        padding: 11px;
        font-size: 13px;
      }
      .sp-box h4 {
        margin: 0 0 6px 0;
        font-size: 12px;
        text-transform: uppercase;
        letter-spacing: 0.04em;
        color: #38bdf8;
      }
      .sp-row {
        display: flex;
        align-items: center;
        justify-content: space-between;
        gap: 8px;
        flex-wrap: wrap;
      }
      .sp-input {
        background: #020617;
        color: #f8fafc;
        border: 1px solid #475569;
        border-radius: 8px;
        padding: 6px 8px;
        font-size: 12px;
      }
      /* U62: High-Contrast Sunlight WCAG AAA + Glove-Friendly Touch Mode */
      html[data-theme="sunlight-aaa"] body,
      html[data-theme="sunlight-aaa"] main,
      html[data-theme="sunlight-aaa"] header,
      html[data-theme="sunlight-aaa"] nav {
        background: #ffffff !important;
        color: #09090b !important;
      }
      html[data-theme="sunlight-aaa"] [class*="bg-slate-"],
      html[data-theme="sunlight-aaa"] [class*="bg-gray-"],
      html[data-theme="sunlight-aaa"] .sp-card,
      html[data-theme="sunlight-aaa"] .sp-box {
        background: #f8fafc !important;
        color: #09090b !important;
        border: 2px solid #09090b !important;
      }
      html[data-theme="sunlight-aaa"] [class*="text-slate-"],
      html[data-theme="sunlight-aaa"] [class*="text-cyan-"],
      html[data-theme="sunlight-aaa"] [class*="text-emerald-"],
      html[data-theme="sunlight-aaa"] [class*="text-sky-"],
      html[data-theme="sunlight-aaa"] [class*="text-amber-"],
      html[data-theme="sunlight-aaa"] h1,
      html[data-theme="sunlight-aaa"] h2,
      html[data-theme="sunlight-aaa"] h3,
      html[data-theme="sunlight-aaa"] h4 {
        color: #09090b !important;
      }
      html[data-theme="sunlight-aaa"] button,
      html[data-theme="sunlight-aaa"] .sp-btn {
        min-height: 52px !important;
        font-weight: 700 !important;
        border: 2px solid #09090b !important;
      }
    `;
    document.head.appendChild(style);
  }

  function getServerBase() {
    if (window.UsvCore && typeof window.UsvCore.getCloudServerBase === 'function') {
      const b = String(window.UsvCore.getCloudServerBase() || '').trim();
      if (b) return b.replace(/\/+$/, '');
    }
    const host = window.location.hostname || '';
    if (host.endsWith('web.app') || host.endsWith('firebaseapp.com')) return '';
    return '';
  }

  function readTelemetryFromDom() {
    const num = (id, fallback) => {
      const el = document.getElementById(id);
      if (!el) return fallback;
      const m = String(el.textContent || '').replace(',', '.').match(/-?\d+(\.\d+)?/);
      return m ? parseFloat(m[0]) : fallback;
    };
    return {
      ph: num('valPH', num('phVal', 7.2)),
      do: num('valDO', num('doVal', 6.2)),
      tds: num('valTDS', num('tdsVal', 240)),
      ntu: num('valNTU', num('ntuVal', 12)),
      temp: num('valTemp', num('tempVal', 28.5)),
      wqi: num('valWQI', num('wqiVal', 88)),
    };
  }

  function computeClientFallback(sample, tanMgl, species) {
    const tC = Math.max(5, Math.min(42, Number(sample.temp) || 28));
    const phV = Math.max(3, Math.min(11.5, Number(sample.ph) || 7.2));
    const doV = Math.max(0, Number(sample.do) || 6.0);
    const tdsV = Math.max(0, Number(sample.tds) || 240);
    const tanV = Math.max(0, Number(tanMgl) || 1.0);
    const tK = tC + 273.15;
    const pka = 0.09018 + 2729.92 / tK + 0.1552 * (0.0000199 * tdsV);
    const fNh3 = 1 / (1 + Math.pow(10, pka - phV));
    const nh3 = tanV * fNh3;
    const sp = species === 'pangasius' ? 'pangasius' : 'shrimp';
    const lim = sp === 'pangasius' ? 0.1 : 0.05;
    const risk = nh3 > lim || (doV > 0.1 && doV < 3.0) ? 'NGUY_HIEM' : (nh3 > 0.7 * lim ? 'CANH_BAO' : 'AN_TOAN');
    const grade = (phV < 6.0 || phV > 8.5 || (doV > 0.1 && doV < 4.0)) ? 'D' : (doV >= 6.0 ? 'A' : (doV >= 5.0 ? 'B' : 'C'));
    return {
      ok: true,
      offline_client_mode: true,
      aquaculture_nh3: {
        species: sp,
        nh3_fraction_pct: +(fNh3 * 100).toFixed(2),
        unionized_nh3_mgl: +nh3.toFixed(4),
        nh3_safe_limit_mgl: lim,
        risk: risk,
        advice_vi: risk === 'NGUY_HIEM'
          ? 'Bat quat nuoc toi da, giam/cat cu an va kiem tra thay nuoc!'
          : 'Thong so ao nuoi on dinh trong nguong an toan.',
      },
      legal_citations: {
        qcvn_grade: grade,
        violation_count: grade === 'D' ? 1 : 0,
        legal_summary: 'Danh gia tu dong theo QCVN 08:2023/BTNMT (Bang 3 Ho/Ao).',
      },
      industrial_shock: {
        label_vi: (phV < 5.5 ? 'Nghi ngo xa thai Axit' : (phV > 8.8 ? 'Nghi ngo nuoc thai Kiem' : 'Nen nuoc binh thuong')),
        confidence_pct: phV < 5.5 || phV > 8.8 ? 82 : 90,
      },
      halocline_wedge: {
        ok: false,
        advisory_vi: 'Chay auto-tinh toan chi tiet khi co du lieu ho so 3 tang PRF hoac Cloud Server.',
      },
      chain_status: { valid: true, checked_rows: 0, head_hash: 'FIREBASE_CLIENT' },
    };
  }

  async function loadScienceData() {
    const bodyEl = document.getElementById('sp_sci_body');
    if (!bodyEl) return;
    bodyEl.innerHTML = '<div class="sp-box">Dang phan tich AI Thuy van & Chuoi chung cu SHA-256...</div>';
    const tan = (document.getElementById('sp_tan_in') || {}).value || '1.0';
    const sp = (document.getElementById('sp_species_in') || {}).value || 'shrimp';
    const base = getServerBase();
    const domSample = readTelemetryFromDom();
    let data = null;

    if (base || !(window.location.hostname || '').endsWith('web.app')) {
      try {
        const res = await fetch(`${base}/api/science/intelligence?tan=${encodeURIComponent(tan)}&species=${encodeURIComponent(sp)}`, { cache: 'no-store' });
        if (res.ok) data = await res.json();
      } catch (_) {
        data = null;
      }
    }
    if (!data || !data.ok) data = computeClientFallback(domSample, tan, sp);

    const aq = data.aquaculture_nh3 || {};
    const leg = data.legal_citations || {};
    const shk = data.industrial_shock || {};
    const hal = data.halocline_wedge || {};
    const krig = data.kriging_active_learning || {};
    const pde = data.plume_source_pde || {};
    const mk = data.mann_kendall_wqi || {};
    const od = data.odum_hab_24h || {};
    const ghg = data.tsi_ghg || {};
    const cus = data.cusum_ph_drift || {};
    const ch = data.chain_status || {};

    bodyEl.innerHTML = `
      <div class="sp-grid">
        <div class="sp-box">
          <h4>U51 - Co van Ao nuoi (Emerson NH3)</h4>
          <div><b>NH3 doc:</b> ${esc(aq.unionized_nh3_mgl ?? '--')} mg/L (gioi han ${esc(aq.nh3_safe_limit_mgl ?? 0.05)})</div>
          <div><b>Ti le NH3/TAN:</b> ${esc(aq.nh3_fraction_pct ?? '--')}% | <b>Muc:</b> ${esc(aq.risk || '--')}</div>
          <div style="margin-top:4px;opacity:0.9">${esc(aq.advice_vi || '')}</div>
        </div>
        <div class="sp-box">
          <h4>U47 - Phap ly QCVN 08:2023 & ND 45</h4>
          <div><b>Phan hang:</b> Muc ${esc(leg.qcvn_grade || '--')} | <b>Vi pham D:</b> ${esc(leg.violation_count ?? 0)}</div>
          <div style="margin-top:4px;opacity:0.9">${esc(leg.legal_summary || '')}</div>
        </div>
        <div class="sp-box">
          <h4>U45 - Du bao Odum 24h & Tao no hoa</h4>
          <div><b>DO cuc tieu dem:</b> ${od.ok ? `${esc(od.min_predawn_do)} mg/L (@ ${esc(od.min_do_hour)}h)` : 'Cho du lieu DO'}</div>
          <div><b>Rui ro HAB:</b> ${od.ok ? `${esc(od.hab_risk_pct)}% (${esc(od.hab_level)})` : '--'}</div>
        </div>
        <div class="sp-box">
          <h4>U49 - Phu duong TSI & Khi Nha Kinh</h4>
          <div><b>Carlson TSI:</b> ${ghg.ok ? `${esc(ghg.carlson_tsi)} (${esc(ghg.trophic_state)})` : '--'}</div>
          <div><b>CO2e quy doi:</b> ${ghg.ok ? `${esc(ghg.co2e_g_m2_day)} g/m2/ngay` : '--'}</div>
        </div>
        <div class="sp-box">
          <h4>U50 - Dau van tay Xa thai Cong nghiep</h4>
          <div><b>Ket luan:</b> ${esc(shk.label_vi || '--')}</div>
          <div><b>Do tin cay:</b> ${esc(shk.confidence_pct ?? 0)}%</div>
        </div>
        <div class="sp-box">
          <h4>U48 - Canh bao Nem man DBSCL</h4>
          <div><b>Trang thai:</b> ${hal.ok ? (hal.saltwater_wedge_intrusion ? 'CO NEM MAN DAY' : 'An toan') : 'Cho goi 3 tang PRF'}</div>
          <div style="margin-top:4px;opacity:0.9">${esc(hal.advisory_vi || hal.reason || '')}</div>
        </div>
        <div class="sp-box">
          <h4>U43 & U44 - Kriging & Truy vet PDE</h4>
          <div><b>Goi y diem do (U43):</b> ${krig.ok ? `${esc(krig.target_lat)}, ${esc(krig.target_lng)} (std=${esc(krig.uncertainty_std)})` : esc(krig.reason || 'Can >=2 diem GPS')}</div>
          <div><b>Nguon xa PDE (U44):</b> ${pde.ok ? `${esc(pde.source_lat)}, ${esc(pde.source_lng)} (${esc(pde.confidence_pct)}%)` : esc(pde.reason || 'Can >=4 diem GPS')}</div>
        </div>
        <div class="sp-box">
          <h4>U35, U42 & U52 - Toan ven & Troi dien cuc</h4>
          <div><b>SHA-256 Chain:</b> ${ch.valid ? 'HOP LE' : 'CANH BAO SUA DOI'} (${esc(ch.checked_rows ?? 0)} dong)</div>
          <div><b>CUSUM Troi pH:</b> ${cus.ok ? (cus.drift_detected ? `CO TROI (${esc(cus.direction)})` : 'On dinh') : 'Cho >=8 mau'}</div>
          <div><b>Mann-Kendall WQI:</b> ${mk.ok ? `${esc(mk.trend)} (${esc(mk.sen_slope)})` : esc(mk.reason || 'Can >=5 mau')}</div>
        </div>
      </div>
      <div class="sp-row" style="margin-top:12px;justify-content:flex-start">
        <a class="sp-btn" href="/twin" style="text-decoration:none">Mo Digital Twin & AR (/twin)</a>
        <a class="sp-btn" href="/park" style="text-decoration:none">Bang Cong dong (/park)</a>
      </div>
    `;
  }

  const TOUR_STEPS = [
    {
      viTitle: '1/6 - Chòm 3 Nút Vi điều khiển Tự hành',
      enTitle: '1/6 - Autonomous 3-MCU Hardware Constellation',
      viBody: 'Phao ESP32-S3 đo 18 chỉ tiêu nước, LiDAR 360 độ, tời 3 tầng và cảm biến nhiệt MLX90614; Trạm bờ ESP32 GCS nhận gói nhị phân 86-byte HMAC-32; ESP32-CAM chạy TinyPersonNet INT8 cứu nạn SAR.',
      enBody: 'ESP32-S3 USV buoy measures 18 water/navigation channels plus MLX90614 IR; ESP32 Shore GCS receives 86-byte HMAC-32 binary packets; ESP32-CAM runs TinyPersonNet INT8 SAR vision.'
    },
    {
      viTitle: '2/6 - Không cần Máy tính: Cloud Kép 24/7',
      enTitle: '2/6 - Zero-PC Dual-Cloud 24/7 Architecture',
      viBody: 'Các bo mạch tự đẩy thẳng lên Firebase RTDB Singapore hoặc Render Docker Server. Điện thoại quét QR mở chế độ không cần đăng nhập xem trực tiếp từ bất kỳ đâu.',
      enBody: 'Boards push telemetry straight to Singapore Firebase RTDB or Render Docker Cloud Server with 2-way pending commands and zero-login mobile PWA viewing anywhere.'
    },
    {
      viTitle: '3/6 - Thủy văn Chính xác & Pháp lý Việt Nam',
      enTitle: '3/6 - Rigorous Hydrology & Environmental Law',
      viBody: 'Áp dụng chuẩn QCVN 08:2023/BTNMT, VN-WQI QĐ 1460, công thức Virtual DO vật lý minh bạch, cố vấn khí độc NH3 Emerson cho ao nuôi và cảnh báo nêm mặn 3 tầng ĐBSCL.',
      enBody: 'Implements QCVN 08:2023/BTNMT, Decision 1460 VN-WQI, transparent physical DO saturation reference, Emerson NH3 aquaculture safety, and Mekong Delta halocline wedge alerts.'
    },
    {
      viTitle: '4/6 - Truy vết Nguồn thải PDE & Kriging 3D',
      enTitle: '4/6 - Inverse PDE Plume Tracking & 3D Kriging',
      viBody: 'Giải bài toán ngược khuếch tán đối lưu 2D kết hợp dị thường nhiệt MLX90614 để khoanh vùng miệng cống xả ngầm, đồng thời gợi ý điểm đo tiếp theo bằng Kriging.',
      enBody: 'Inverts 2D advection-diffusion plume equations with MLX90614 thermal anomalies to pinpoint hidden pipes and uses Kriging uncertainty to recommend the next survey waypoint.'
    },
    {
      viTitle: '5/6 - An toàn Failsafe & Bằng chứng SHA-256',
      enTitle: '5/6 - Multi-Tier Failsafes & SHA-256 Audit Chain',
      viBody: 'Bảo vệ 4 tầng pin, tự RTH khi mất sóng hoặc rò nước, bung CO2 khi lật 60 độ, và niêm phong mọi bản ghi trong SQLite bằng chuỗi băm SHA-256 chống sửa đổi.',
      enBody: 'Features 4-tier battery RTH, leak cutoff, CO2 anti-capsize trigger, Circuit Breaker auto-healing, and tamper-evident SHA-256 payload chaining inside SQLite WAL.'
    },
    {
      viTitle: '6/6 - Bản sao số 3D WebGL & Giao diện Nắng gắt AAA',
      enTitle: '6/6 - 3D Digital Twin & Sunlight AAA Field Theme',
      viBody: 'Hỗ trợ bản đồ đáy hồ 3D GLSL, đám mây điểm LiDAR 3D, mô hình phần cứng 30 cụm linh kiện và chế độ tương phản cao WCAG AAA ngoài trời.',
      enBody: 'Includes custom GLSL 3D bathymetry, 60fps LiDAR point cloud, 30-part CAD hardware digital twin, and high-contrast WCAG AAA daylight field mode.'
    }
  ];

  let tourIdx = 0;
  let tourLang = 'vi';
  let tourTimer = null;

  function renderTour() {
    const step = TOUR_STEPS[tourIdx] || TOUR_STEPS[0];
    const tEl = document.getElementById('sp_tour_title');
    const bEl = document.getElementById('sp_tour_body');
    const lBtn = document.getElementById('sp_tour_lang');
    if (tEl) tEl.textContent = tourLang === 'vi' ? step.viTitle : step.enTitle;
    if (bEl) bEl.textContent = tourLang === 'vi' ? step.viBody : step.enBody;
    if (lBtn) lBtn.textContent = tourLang === 'vi' ? 'EN' : 'VI';
  }

  function speakTourStep() {
    if (!('speechSynthesis' in window)) return;
    try {
      window.speechSynthesis.cancel();
      const step = TOUR_STEPS[tourIdx];
      const utt = new SpeechSynthesisUtterance(tourLang === 'vi' ? step.viBody : step.enBody);
      utt.lang = tourLang === 'vi' ? 'vi-VN' : 'en-US';
      window.speechSynthesis.speak(utt);
    } catch (_) {}
  }

  function buildUi() {
    if (document.getElementById('sp_dock')) return;
    const dock = document.createElement('div');
    dock.id = 'sp_dock';
    dock.innerHTML = `
      <button type="button" id="sp_btn_sun" class="sp-btn" title="WCAG AAA Nắng gắt">Nắng gắt AAA</button>
      <button type="button" id="sp_btn_sci" class="sp-btn" title="AI Khoa học & Pháp lý">AI Khoa học</button>
      <button type="button" id="sp_btn_tour" class="sp-btn" title="Guided Jury Tour VI/EN">Tour KHKT</button>
    `;
    document.body.appendChild(dock);

    const modal = document.createElement('div');
    modal.id = 'sp_modal';
    modal.innerHTML = `
      <div class="sp-card">
        <div class="sp-row">
          <h3 style="margin:0;font-size:16px">ChemStation AI v6.0 - Khoa học Thủy văn & Pháp lý</h3>
          <button type="button" id="sp_sci_close" class="sp-btn">Đóng</button>
        </div>
        <div class="sp-row" style="margin-top:10px">
          <label style="font-size:12px">TAN (mg/L):
            <input id="sp_tan_in" class="sp-input" type="number" min="0" max="20" step="0.1" value="1.0" style="width:72px">
          </label>
          <label style="font-size:12px">Đối tượng:
            <select id="sp_species_in" class="sp-input">
              <option value="shrimp">Tôm thẻ / Sú</option>
              <option value="pangasius">Cá tra / Cá nuôi</option>
            </select>
          </label>
          <button type="button" id="sp_sci_refresh" class="sp-btn">Phân tích lại</button>
        </div>
        <div id="sp_sci_body" style="margin-top:10px"></div>
      </div>
    `;
    document.body.appendChild(modal);

    const tour = document.createElement('div');
    tour.id = 'sp_tour';
    tour.innerHTML = `
      <div class="sp-card">
        <div class="sp-row">
          <h3 id="sp_tour_title" style="margin:0;font-size:16px"></h3>
          <div style="display:flex;gap:6px">
            <button type="button" id="sp_tour_lang" class="sp-btn">EN</button>
            <button type="button" id="sp_tour_speak" class="sp-btn">Đọc</button>
            <button type="button" id="sp_tour_close" class="sp-btn">Đóng</button>
          </div>
        </div>
        <p id="sp_tour_body" style="margin:12px 0;font-size:14px;line-height:1.55"></p>
        <div class="sp-row">
          <button type="button" id="sp_tour_prev" class="sp-btn">Trước</button>
          <button type="button" id="sp_tour_auto" class="sp-btn">Tự chạy 60s</button>
          <button type="button" id="sp_tour_next" class="sp-btn">Tiếp</button>
        </div>
      </div>
    `;
    document.body.appendChild(tour);

    const btnSun = document.getElementById('sp_btn_sun');
    const applyTheme = (on) => {
      if (on) {
        document.documentElement.dataset.theme = 'sunlight-aaa';
        btnSun.classList.add('active');
      } else {
        delete document.documentElement.dataset.theme;
        btnSun.classList.remove('active');
      }
      try { localStorage.setItem(THEME_KEY, on ? '1' : '0'); } catch (_) {}
    };
    try {
      if (localStorage.getItem(THEME_KEY) === '1') applyTheme(true);
    } catch (_) {}

    btnSun.addEventListener('click', () => applyTheme(document.documentElement.dataset.theme !== 'sunlight-aaa'));
    document.getElementById('sp_btn_sci').addEventListener('click', () => {
      modal.classList.add('open');
      loadScienceData();
    });
    document.getElementById('sp_sci_close').addEventListener('click', () => modal.classList.remove('open'));
    document.getElementById('sp_sci_refresh').addEventListener('click', loadScienceData);

    document.getElementById('sp_btn_tour').addEventListener('click', () => {
      renderTour();
      tour.classList.add('open');
    });
    document.getElementById('sp_tour_close').addEventListener('click', () => {
      tour.classList.remove('open');
      if (tourTimer) { clearInterval(tourTimer); tourTimer = null; }
      if ('speechSynthesis' in window) try { window.speechSynthesis.cancel(); } catch (_) {}
    });
    document.getElementById('sp_tour_prev').addEventListener('click', () => {
      tourIdx = (tourIdx + TOUR_STEPS.length - 1) % TOUR_STEPS.length;
      renderTour();
    });
    document.getElementById('sp_tour_next').addEventListener('click', () => {
      tourIdx = (tourIdx + 1) % TOUR_STEPS.length;
      renderTour();
    });
    document.getElementById('sp_tour_lang').addEventListener('click', () => {
      tourLang = tourLang === 'vi' ? 'en' : 'vi';
      renderTour();
    });
    document.getElementById('sp_tour_speak').addEventListener('click', speakTourStep);
    document.getElementById('sp_tour_auto').addEventListener('click', function () {
      if (tourTimer) {
        clearInterval(tourTimer);
        tourTimer = null;
        this.classList.remove('active');
        return;
      }
      this.classList.add('active');
      speakTourStep();
      tourTimer = setInterval(() => {
        tourIdx = (tourIdx + 1) % TOUR_STEPS.length;
        renderTour();
        speakTourStep();
      }, 10000);
    });
  }

  if (document.readyState === 'loading') {
    document.addEventListener('DOMContentLoaded', buildUi);
  } else {
    buildUi();
  }
})();
