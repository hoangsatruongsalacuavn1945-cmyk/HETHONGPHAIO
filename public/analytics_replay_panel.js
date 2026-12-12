(function (global) {
  'use strict';

  const PANEL_ID = 'chemAnalyticsDrawer';
  const BTN_ID = 'chemAnalyticsToggleBtn';
  const BANNER_ID = 'chemDemoShowcaseBanner';

  const state = {
    open: false,
    analytics: null,
    replayPoints: [],
    replayIdx: 0,
    playing: false,
    speed: 1,
    timer: null,
    pollTimer: null,
  };

  function getToken() {
    try {
      const core = global.UsvCore || global.USVCore;
      if (core && typeof core.getGcsToken === 'function') {
        return core.getGcsToken();
      }
      return (global.sessionStorage && global.sessionStorage.getItem('gcs_token')) || '';
    } catch (_) {
      return '';
    }
  }

  function promptAndStoreToken() {
    try {
      const core = global.UsvCore || global.USVCore;
      if (core && typeof core.promptGcsToken === 'function') {
        return core.promptGcsToken();
      }
      const cur = getToken();
      const val = global.prompt('Nhập mã xác thực quản trị GCS (X-GCS-Token):', cur);
      if (val && global.sessionStorage) {
        global.sessionStorage.setItem('gcs_token', val.trim());
        return val.trim();
      }
      return cur;
    } catch (_) {
      return '';
    }
  }

  function buildAuthHeaders(isJson) {
    const h = { 'X-Requested-With': 'USV-GCS' };
    if (isJson) h['Content-Type'] = 'application/json';
    const tok = getToken();
    if (tok) h['X-GCS-Token'] = tok;
    return h;
  }

  async function postWithAuth(url, payload) {
    let res = await fetch(url, {
      method: 'POST',
      credentials: 'same-origin',
      headers: buildAuthHeaders(true),
      body: JSON.stringify(payload || {}),
    });
    if (res.status === 401) {
      const tok = promptAndStoreToken();
      if (tok) {
        res = await fetch(url, {
          method: 'POST',
          credentials: 'same-origin',
          headers: buildAuthHeaders(true),
          body: JSON.stringify(payload || {}),
        });
      }
    }
    return res.json();
  }

  async function downloadWithAuth(url, filename, openInTab) {
    let res = await fetch(url, { credentials: 'same-origin', headers: buildAuthHeaders(false) });
    if (res.status === 401) {
      const tok = promptAndStoreToken();
      if (tok) {
        res = await fetch(url, { credentials: 'same-origin', headers: buildAuthHeaders(false) });
      }
    }
    if (!res.ok) {
      alert('Không thể xuất dữ liệu (HTTP ' + res.status + '). Vui lòng kiểm tra đăng nhập GCS.');
      return;
    }
    const blob = await res.blob();
    const objUrl = URL.createObjectURL(blob);
    if (openInTab) {
      global.open(objUrl, '_blank', 'noopener');
    } else {
      const a = document.createElement('a');
      a.href = objUrl;
      a.download = filename;
      document.body.appendChild(a);
      a.click();
      document.body.removeChild(a);
    }
    setTimeout(() => URL.revokeObjectURL(objUrl), 15000);
  }

  function el(tag, styles, text) {
    const node = document.createElement(tag);
    if (styles) Object.assign(node.style, styles);
    if (text != null) node.textContent = text;
    return node;
  }

  function clearChildren(node) {
    while (node.firstChild) node.removeChild(node.firstChild);
  }

  function ensureStyles() {
    if (document.getElementById('chemAnalyticsStyle')) return;
    const st = document.createElement('style');
    st.id = 'chemAnalyticsStyle';
    st.textContent = `
      #${BTN_ID} {
        position: fixed; bottom: 18px; right: 18px; z-index: 9998;
        background: linear-gradient(135deg, #0ea5e9, #1d4ed8); color: #fff;
        border: 1px solid rgba(255,255,255,0.28); border-radius: 999px;
        padding: 10px 16px; font: 700 13px/1.2 system-ui, sans-serif;
        cursor: pointer; box-shadow: 0 8px 24px rgba(14,165,233,0.4);
      }
      #${PANEL_ID} {
        position: fixed; top: 0; right: 0; width: 420px; max-width: 96vw; height: 100vh;
        z-index: 9999; background: #0f172a; color: #e2e8f0;
        border-left: 1px solid #334155; box-shadow: -8px 0 32px rgba(0,0,0,0.55);
        font: 13px/1.45 system-ui, sans-serif; display: none; flex-direction: column;
      }
      #${PANEL_ID}.open { display: flex; }
      #${BANNER_ID} {
        position: fixed; top: 8px; left: 50%; transform: translateX(-50%); z-index: 9997;
        background: #fef3c7; color: #92400e; border: 2px solid #d97706;
        padding: 6px 14px; border-radius: 8px; font: 700 12px/1.3 system-ui, sans-serif;
        display: none; box-shadow: 0 4px 14px rgba(0,0,0,0.3); pointer-events: none;
      }
      .chem-card { background: #1e293b; border: 1px solid #334155; border-radius: 10px; padding: 10px 12px; margin-bottom: 10px; }
      .chem-btn { background: #2563eb; color: #fff; border: 0; border-radius: 7px; padding: 6px 10px; font: 600 12px/1.2 system-ui, sans-serif; cursor: pointer; }
      .chem-btn:hover { background: #1d4ed8; }
      .chem-btn.alt { background: #334155; }
      .chem-input { width: 100%; box-sizing: border-box; background: #0f172a; color: #f8fafc; border: 1px solid #475569; border-radius: 6px; padding: 6px 8px; font-size: 12px; margin-top: 4px; }
    `;
    document.head.appendChild(st);
  }

  function renderCrossSection(canvas, points, curIdx) {
    if (!canvas) return;
    const ctx = canvas.getContext('2d');
    const w = canvas.width;
    const h = canvas.height;
    ctx.fillStyle = '#09111e';
    ctx.fillRect(0, 0, w, h);

    if (!points || !points.length) {
      ctx.fillStyle = '#94a3b8';
      ctx.font = '12px system-ui, sans-serif';
      ctx.fillText('Chưa có dữ liệu 3 tầng để vẽ mặt cắt dọc.', 14, h / 2);
      return;
    }

    const pt = points[Math.max(0, Math.min(curIdx, points.length - 1))];
    const prf = pt.prf || {};
    const layers = [
      { label: 'Mặt 0.3m', y: 24, d: prf.s || { do: pt.do, t: pt.temp } },
      { label: 'Giữa 1.0m', y: 66, d: prf.m || { do: pt.do, t: pt.temp } },
      { label: 'Đáy 1.8m', y: 108, d: prf.b || { do: pt.do, t: pt.temp } },
    ];

    layers.forEach((L) => {
      const doVal = Number(L.d.do || 0);
      const tVal = Number(L.d.t || pt.temp || 0);
      const ratio = Math.max(0.05, Math.min(1, doVal / 8.5));
      ctx.fillStyle = doVal < 3.5 ? '#dc2626' : (doVal < 5.0 ? '#d97706' : '#0ea5e9');
      ctx.fillRect(88, L.y - 10, Math.round((w - 150) * ratio), 18);
      ctx.fillStyle = '#cbd5e1';
      ctx.font = '11px system-ui, sans-serif';
      ctx.fillText(L.label, 8, L.y + 3);
      ctx.fillStyle = '#f8fafc';
      ctx.fillText(doVal.toFixed(2) + ' mg/L | ' + tVal.toFixed(1) + '°C', 94, L.y + 3);
    });
  }

  function updatePanelData(data) {
    state.analytics = data;
    const banner = document.getElementById(BANNER_ID);
    if (banner) {
      if (data && data.is_demo) {
        banner.textContent = data.demo_banner || 'CHẾ ĐỘ MÔ PHỎNG KHKT — KHÔNG PHẢI DỮ LIỆU THẬT';
        banner.style.display = 'block';
      } else {
        banner.style.display = 'none';
      }
    }

    const wqiEl = document.getElementById('chemWqiVal');
    const qcvnEl = document.getElementById('chemQcvnVal');
    const qualEl = document.getElementById('chemQualVal');
    const fcEl = document.getElementById('chemDoFcVal');
    const floodEl = document.getElementById('chemFloodVal');
    const stratEl = document.getElementById('chemStratVal');
    const alertList = document.getElementById('chemAlertList');
    if (!wqiEl || !data) return;

    const vn = data.vn_wqi || {};
    wqiEl.textContent = 'VN_WQI: ' + (vn.wqi != null ? vn.wqi : '--') + ' (' + (vn.grade || '--') + ')';
    wqiEl.style.color = vn.color || '#38bdf8';
    qcvnEl.textContent = 'QCVN 08: ' + (data.qcvn_label || '--');
    qualEl.textContent = 'Chất lượng mẫu: ' + ((data.quality && data.quality.flag) || '--');

    const fc = data.do_forecast || {};
    fcEl.textContent = fc.ready
      ? ('Dự báo DO: +2h=' + fc.do_2h + ' | +4h=' + fc.do_4h + ' | +6h=' + fc.do_6h + ' mg/L (' + fc.trend + ')')
      : 'Dự báo DO: Chờ thêm mẫu lịch sử';

    const fl = data.flood || {};
    floodEl.textContent = 'Ngập cục bộ: ' + (fl.level || '--') + ' (điểm ' + (fl.score || 0) + '/100) — ' + (fl.reason || '');

    const st = data.stratification || {};
    stratEl.textContent = st.valid
      ? ('Phân tầng: ' + st.risk_level + ' (ΔT=' + st.delta_t_surf_bot + '°C, ΔDO=' + st.delta_do_surf_bot + ' mg/L)')
      : 'Phân tầng 3 tầng: ' + (st.explanation || 'Chờ dữ liệu 3 tầng');

    if (alertList) {
      clearChildren(alertList);
      const alerts = data.alerts || [];
      if (!alerts.length) {
        alertList.appendChild(el('li', { color: '#34d399' }, 'Không phát hiện cảnh báo bất thường.'));
      } else {
        alerts.forEach((a) => {
          alertList.appendChild(el('li', {
            color: a.level === 'CRITICAL' ? '#f87171' : '#fbbf24',
            marginBottom: '4px',
          }, '[' + a.level + '] ' + a.title + ' — ' + a.detail));
        });
      }
      (data.actions || []).forEach((act) => {
        alertList.appendChild(el('li', { color: '#93c5fd', marginTop: '4px' }, 'Khuyến nghị: ' + act));
      });
    }
  }

  async function refreshAnalytics() {
    try {
      const r = await fetch('/api/analytics', { credentials: 'same-origin' });
      if (!r.ok) return;
      const d = await r.json();
      updatePanelData(d);
    } catch (_) {}
  }

  async function refreshReplay() {
    try {
      const r = await fetch('/api/replay', { credentials: 'same-origin' });
      if (!r.ok) return;
      const d = await r.json();
      state.replayPoints = Array.isArray(d.points) ? d.points : [];
      const slider = document.getElementById('chemReplaySlider');
      if (slider) {
        slider.max = String(Math.max(0, state.replayPoints.length - 1));
        state.replayIdx = Math.max(0, state.replayPoints.length - 1);
        slider.value = String(state.replayIdx);
      }
      applyReplayFrame();
    } catch (_) {}
  }

  function applyReplayFrame() {
    const pts = state.replayPoints;
    const canvas = document.getElementById('chemCrossSectionCanvas');
    const info = document.getElementById('chemReplayInfo');
    renderCrossSection(canvas, pts, state.replayIdx);
    if (!pts.length || !info) return;
    const pt = pts[Math.max(0, Math.min(state.replayIdx, pts.length - 1))];
    info.textContent = '#' + (state.replayIdx + 1) + '/' + pts.length + ' | ' + (pt.time || '') +
      ' | pH ' + Number(pt.ph || 0).toFixed(2) + ' | DO ' + Number(pt.do || 0).toFixed(2) +
      ' | NTU ' + Number(pt.ntu || 0).toFixed(1) + (pt.is_demo ? ' [DEMO]' : '');
    try {
      global.dispatchEvent(new CustomEvent('chemstation:replay_frame', { detail: pt }));
    } catch (_) {}
  }

  function buildUI() {
    ensureStyles();
    if (document.getElementById(BTN_ID)) return;

    const banner = el('div', null, '');
    banner.id = BANNER_ID;
    document.body.appendChild(banner);

    const toggleBtn = el('button', null, 'AI • Replay • Báo cáo');
    toggleBtn.id = BTN_ID;
    toggleBtn.type = 'button';
    document.body.appendChild(toggleBtn);

    const drawer = el('aside', null, null);
    drawer.id = PANEL_ID;

    const hdr = el('div', {
      padding: '12px 14px', borderBottom: '1px solid #334155',
      display: 'flex', justifyContent: 'space-between', alignItems: 'center',
      background: '#020617',
    });
    hdr.appendChild(el('strong', { fontSize: '14px', color: '#38bdf8' }, 'Trung tâm AI Thực địa & Báo cáo 1 Chạm'));
    const closeBtn = el('button', { background: '#334155', color: '#fff', border: '0', borderRadius: '6px', padding: '4px 10px', cursor: 'pointer' }, 'Đóng');
    closeBtn.onclick = () => { state.open = false; drawer.classList.remove('open'); };
    hdr.appendChild(closeBtn);
    drawer.appendChild(hdr);

    const body = el('div', { padding: '12px 14px', overflowY: 'auto', flex: '1' });

    // Card 1: AI & Water Status
    const c1 = el('div', { className: '' });
    c1.className = 'chem-card';
    const wqiEl = el('div', { fontSize: '15px', fontWeight: '700' }, 'VN_WQI: --');
    wqiEl.id = 'chemWqiVal';
    const qcvnEl = el('div', { fontSize: '12px', color: '#cbd5e1', marginTop: '2px' }, 'QCVN 08: --');
    qcvnEl.id = 'chemQcvnVal';
    const qualEl = el('div', { fontSize: '12px', color: '#94a3b8' }, 'Chất lượng mẫu: --');
    qualEl.id = 'chemQualVal';
    const fcEl = el('div', { fontSize: '12px', color: '#38bdf8', marginTop: '4px' }, 'Dự báo DO: --');
    fcEl.id = 'chemDoFcVal';
    const stratEl = el('div', { fontSize: '12px', color: '#fbbf24', marginTop: '3px' }, 'Phân tầng: --');
    stratEl.id = 'chemStratVal';
    const floodEl = el('div', { fontSize: '12px', color: '#fca5a5', marginTop: '3px' }, 'Ngập cục bộ: --');
    floodEl.id = 'chemFloodVal';
    const ul = el('ul', { paddingLeft: '16px', margin: '8px 0 0', fontSize: '12px' });
    ul.id = 'chemAlertList';
    c1.append(wqiEl, qcvnEl, qualEl, fcEl, stratEl, floodEl, ul);
    body.appendChild(c1);

    // Card 2: KHKT Showcase Mode
    const c2 = el('div');
    c2.className = 'chem-card';
    c2.appendChild(el('strong', null, 'Chế độ Trình diễn KHKT (Tách biệt dữ liệu thật)'));
    const demoRow = el('div', { display: 'flex', gap: '6px', marginTop: '6px', flexWrap: 'wrap' });
    const sel = document.createElement('select');
    sel.className = 'chem-input';
    sel.style.flex = '1';
    [
      ['off', 'Tắt mô phỏng (Dữ liệu thật)'],
      ['song_may_turnover', 'Kịch bản Hồ Sông Mây: Tụt DO đáy & Phân tầng'],
      ['urban_canal_flood', 'Kịch bản Kênh Đô Thị: Mưa lớn & Ngập cục bộ'],
      ['healthy_pond', 'Kịch bản Ao Nuôi Chuẩn QCVN 08'],
    ].forEach(([val, lbl]) => {
      const opt = document.createElement('option');
      opt.value = val;
      opt.textContent = lbl;
      sel.appendChild(opt);
    });
    const applyDemoBtn = el('button', { marginTop: '4px' }, 'Áp dụng');
    applyDemoBtn.className = 'chem-btn';
    applyDemoBtn.onclick = async () => {
      await postWithAuth('/api/demo_showcase', { scenario: sel.value });
      await refreshAnalytics();
      await refreshReplay();
    };
    demoRow.append(sel, applyDemoBtn);
    c2.appendChild(demoRow);
    body.appendChild(c2);

    // Card 3: Mission Replay + 2D Cross Section
    const c3 = el('div');
    c3.className = 'chem-card';
    c3.appendChild(el('strong', null, 'Phát lại hành trình & Mặt cắt dọc 3 tầng'));
    const cvs = document.createElement('canvas');
    cvs.id = 'chemCrossSectionCanvas';
    cvs.width = 365;
    cvs.height = 128;
    cvs.style.width = '100%';
    cvs.style.borderRadius = '6px';
    cvs.style.marginTop = '6px';
    const repInfo = el('div', { fontSize: '11px', color: '#94a3b8', marginTop: '4px' }, 'Chưa tải hành trình.');
    repInfo.id = 'chemReplayInfo';
    const slider = document.createElement('input');
    slider.id = 'chemReplaySlider';
    slider.type = 'range';
    slider.min = '0';
    slider.max = '0';
    slider.value = '0';
    slider.style.width = '100%';
    slider.oninput = () => {
      state.replayIdx = Number(slider.value || 0);
      applyReplayFrame();
    };
    const repBtns = el('div', { display: 'flex', gap: '6px', marginTop: '6px' });
    const playBtn = el('button', null, 'Phát / Dừng');
    playBtn.className = 'chem-btn';
    playBtn.onclick = () => {
      if (state.playing) {
        clearInterval(state.timer);
        state.playing = false;
      } else {
        state.playing = true;
        state.timer = setInterval(() => {
          if (!state.replayPoints.length) return;
          state.replayIdx = (state.replayIdx + 1) % state.replayPoints.length;
          slider.value = String(state.replayIdx);
          applyReplayFrame();
        }, Math.max(180, Math.round(900 / state.speed)));
      }
    };
    const reloadBtn = el('button', null, 'Tải lại');
    reloadBtn.className = 'chem-btn alt';
    reloadBtn.onclick = () => refreshReplay();
    repBtns.append(playBtn, reloadBtn);
    c3.append(cvs, repInfo, slider, repBtns);
    body.appendChild(c3);

    // Card 4: Field Notes + 1-Click Exports
    const c4 = el('div');
    c4.className = 'chem-card';
    c4.appendChild(el('strong', null, 'Ghi chú hiện trường & Xuất báo cáo 1 chạm'));
    const noteInput = document.createElement('input');
    noteInput.className = 'chem-input';
    noteInput.placeholder = 'Ghi chú màu nước, thời tiết, cá nổi đầu...';
    const noteSave = el('button', { marginTop: '6px', width: '100%' }, 'Lưu ghi chú hiện trường');
    noteSave.className = 'chem-btn alt';
    noteSave.onclick = async () => {
      if (!noteInput.value.trim()) return;
      await postWithAuth('/api/field_notes', { note: noteInput.value.trim() });
      noteInput.value = '';
      alert('Đã lưu ghi chú hiện trường!');
    };
    const expRow = el('div', { display: 'grid', gridTemplateColumns: '1fr 1fr', gap: '6px', marginTop: '8px' });
    [
      ['Xuất Excel (.xlsx)', '/api/export/xlsx', 'chemstation_report.xlsx', false],
      ['Báo cáo In / PDF', '/api/export/full_report_html', 'report.html', true],
      ['Xuất GeoJSON', '/api/export/geojson', 'chemstation_track.geojson', false],
      ['Xuất KML (GIS)', '/api/export/kml', 'chemstation_track.kml', false],
    ].forEach(([lbl, url, fname, tab]) => {
      const b = el('button', null, lbl);
      b.className = 'chem-btn';
      b.onclick = () => downloadWithAuth(url, fname, tab);
      expRow.appendChild(b);
    });
    c4.append(noteInput, noteSave, expRow);
    body.appendChild(c4);

    drawer.appendChild(body);
    document.body.appendChild(drawer);

    toggleBtn.onclick = () => {
      state.open = !state.open;
      drawer.classList.toggle('open', state.open);
      if (state.open) {
        refreshAnalytics();
        refreshReplay();
      }
    };

    refreshAnalytics();
    state.pollTimer = setInterval(refreshAnalytics, 4000);
  }

  if (document.readyState === 'loading') {
    document.addEventListener('DOMContentLoaded', buildUI);
  } else {
    buildUI();
  }
})(window);
