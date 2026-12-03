/* ============================================================================
 * CHEMSTATION AI — OMNI-MARINE MULTI-DOMAIN COMPUTER VISION ENGINE (v5.0)
 * Nhận diện đồng thời: MỌI VẬT THỂ (80 lớp COCO-SSD + CV Offline),
 * NGƯỜI (Trên bờ / Mặt biển / Dưới biển), BIỂN & MẶT NƯỚC (Sóng/Độ đục/Rác),
 * TRÊN BỜ (Đất/Cát/Cây/Công trình + Đường bờ), DƯỚI BIỂN (Cá/San hô/Cỏ biển/Đá ngầm/Rác chìm)
 * Tương thích: ESP32-CAM (MJPEG/Snapshot/Proxy), Webcam USB/Laptop, 3 Cảnh Mô Phỏng
 * ============================================================================ */
(function (global) {
  'use strict';

  const COCO_VI_DICT = {
    person: 'NGƯỜI', bicycle: 'XE ĐẠP', car: 'Ô TÔ', motorcycle: 'XE MÁY',
    airplane: 'MÁY BAY', bus: 'XE BUÝT', train: 'TÀU HỎA', truck: 'XE TẢI',
    boat: 'TÀU / THUYỀN', 'traffic light': 'ĐÈN GIAO THÔNG', 'fire hydrant': 'TRỤ CỨU HỎA',
    'stop sign': 'BIỂN BÁO DỪNG', 'parking meter': 'ĐỒNG HỒ ĐỖ XE', bench: 'GHẾ DÀI',
    bird: 'CHIM BIỂN / CHIM', cat: 'MÈO', dog: 'CHÓ', horse: 'NGỰA',
    sheep: 'CỪU', cow: 'BÒ', elephant: 'VOI', bear: 'GẤU', zebra: 'NGỰA VẰN', giraffe: 'HƯƠU CAO CỔ',
    backpack: 'BA LÔ', umbrella: 'Ô / DÙ', handbag: 'TÚI XÁCH', tie: 'CÀ VẠT',
    suitcase: 'VALI', frisbee: 'ĐĨA NÉM', skis: 'VÁN TRƯỢT', snowboard: 'VÁN TRƯỢT TUYẾT',
    'sports ball': 'BÓNG', kite: 'DIỀU', 'baseball bat': 'GẬY', 'baseball glove': 'GĂNG TAY',
    skateboard: 'VÁN TRƯỢT BÁNH', surfboard: 'VÁN LƯỚT SÓNG', 'tennis racket': 'VỢT',
    bottle: 'CHAI NHỰA / RÁC', 'wine glass': 'LY THỦY TINH', cup: 'CỐC / LY',
    fork: 'NĨA', knife: 'DAO', spoon: 'THÌA', bowl: 'BÁT / TÔ',
    banana: 'CHUỐI', apple: 'TÁO', sandwich: 'BÁNH MÌ', orange: 'CAM',
    broccoli: 'BÔNG CẢI', carrot: 'CÀ RỐT', 'hot dog': 'XÚC XÍCH', pizza: 'PIZZA',
    donut: 'BÁNH VÒNG', cake: 'BÁNH NGỌT', chair: 'GHẾ', couch: 'SOFA',
    'potted plant': 'CÂY CẢNH', bed: 'GIƯỜNG', 'dining table': 'BÀN', toilet: 'BỒN VỆ SINH',
    tv: 'MÀN HÌNH TV', laptop: 'LAPTOP', mouse: 'CHUỘT MÁY TÍNH', remote: 'ĐIỀU KHIỂN',
    keyboard: 'BÀN PHÍM', 'cell phone': 'ĐIỆN THOẠI', microwave: 'LÒ VI SÓNG', oven: 'LÒ NƯỚNG',
    toaster: 'MÁY NƯỚNG BÁNH', sink: 'CHẬU RỬA', refrigerator: 'TỦ LẠNH', book: 'SÁCH / TÀI LIỆU',
    clock: 'ĐỒNG HỒ', vase: 'BÌNH HOA', scissors: 'KÉO', 'teddy bear': 'GẤU BÔNG',
    'hair drier': 'MÁY SẤY TÓC', toothbrush: 'BÀN CHẢI'
  };

  function translateCocoClass(cls) {
    const key = String(cls || '').toLowerCase();
    return COCO_VI_DICT[key] || String(cls || 'VẬT THỂ').toUpperCase();
  }

  function safeGetStorage(k, fb = '') {
    try {
      const v = global.localStorage ? global.localStorage.getItem(k) : null;
      return v !== null ? v : fb;
    } catch (_) {
      return fb;
    }
  }

  function safeSetStorage(k, v) {
    try {
      if (global.localStorage) global.localStorage.setItem(k, String(v));
    } catch (_) {}
  }

  function isLocalGcsHost() {
    if (global.UsvCore && typeof global.UsvCore.isLocalGcsHost === 'function') {
      return global.UsvCore.isLocalGcsHost();
    }
    try {
      const p = global.location.protocol;
      if (p !== 'http:' && p !== 'https:') return false;
      const h = (global.location.hostname || '').toLowerCase();
      if (h === 'localhost' || h === '127.0.0.1' || h === '[::1]' || h === '::1') return true;
      if (h.startsWith('192.168.') || h.startsWith('10.')) return true;
      if (/^172\.(1[6-9]|2\d|3[01])\./.test(h)) return true;
      if (h.endsWith('.local')) return true;
      return false;
    } catch (_) {
      return false;
    }
  }

  function buildAuthHeaders(extra = {}) {
    const tok = (global.UsvCore && typeof global.UsvCore.getGcsToken === 'function')
      ? global.UsvCore.getGcsToken()
      : '';
    const hdr = Object.assign({ 'X-Requested-With': 'USV-GCS' }, extra);
    if (tok) hdr['X-GCS-Token'] = tok;
    return hdr;
  }

  async function fetchWithTimeout(url, opts = {}, ms = 3500) {
    const ctrl = new AbortController();
    const callerSignal = opts && opts.signal;
    const onCallerAbort = () => ctrl.abort();
    if (callerSignal) {
      if (callerSignal.aborted) ctrl.abort();
      else callerSignal.addEventListener('abort', onCallerAbort, { once: true });
    }
    const timer = setTimeout(() => ctrl.abort(), Math.max(300, Number(ms) || 3500));
    try {
      const fetchOpts = Object.assign({ cache: 'no-store' }, opts, { signal: ctrl.signal });
      return await fetch(url, fetchOpts);
    } finally {
      clearTimeout(timer);
      if (callerSignal) {
        try { callerSignal.removeEventListener('abort', onCallerAbort); } catch (_) {}
      }
    }
  }

  function deriveSnapshotUrl(url) {
    if (!url) return '';
    try {
      const u = new URL(url, global.location.href);
      if (u.port === '81' || u.pathname.endsWith('/stream')) {
        u.port = '';
        u.pathname = u.pathname.replace(/\/stream$/i, '/capture') || '/capture';
        if (!u.pathname.endsWith('/capture')) u.pathname = '/capture';
        u.search = '';
        return u.toString();
      }
      return url;
    } catch (_) {
      return url.replace(/:81(\/stream)?/i, '/capture');
    }
  }

  function deriveCamBaseUrl(url) {
    if (!url) return '';
    return String(url)
      .replace(/:81(\/stream)?(\?.*)?$/i, '')
      .replace(/\/(stream|capture|status|control)(\?.*)?$/i, '');
  }

  function escapeHtml(s) {
    return String(s || '')
      .replace(/&/g, '&amp;')
      .replace(/</g, '&lt;')
      .replace(/>/g, '&gt;')
      .replace(/"/g, '&quot;');
  }

  const state = {
    initialized: false,
    modalOpen: false,
    sourceMode: 'idle', // 'idle' | 'esp32' | 'webcam' | 'sim'
    domainMode: safeGetStorage('usv_vision_domain', 'auto'), // 'auto' | 'surface_shore' | 'underwater'
    simScene: 'shore_sea', // 'shore_sea' | 'sar_flood' | 'underwater'
    snapshotPoll: safeGetStorage('usv_cam_snap', '1') === '1',
    aiEnabled: true,
    dehazeEnabled: true,
    autoDropSar: false,
    flashLedOn: false,
    camUrl: safeGetStorage('usv_cam_url', 'http://192.168.4.20:81/stream'),
    snapTimer: null,
    snapBusy: false,
    simTimer: null,
    webcamStream: null,
    webcamRaf: 0,
    cocoModel: null,
    cocoLoading: false,
    cocoBusy: false,
    lastCocoTs: 0,
    lastWebcamAnalysisTs: 0,
    lastCocoPreds: [],
    prevLuma: null,
    scratchCv: null,
    lastTelemetryPostTs: 0,
    lastVictimAlertTs: 0,
    frameLuma: 120,
    glarePct: 0,
    dynamicMinScore: 0.35,
    lastInferMs: 0,
    sarConfirmStreak: 0,
    lastFrameArrivalPerfMs: 0,
    e2eSamples: [],
    latencyStats: {
      e2e_last_ms: 0,
      e2e_avg_ms: 0,
      e2e_p95_ms: 0,
      e2e_max_ms: 0,
      sar_alert_ms: 0
    },
    callbacks: {
      getTelemetry: () => ({ lat: 0, lng: 0, heading: 0, depth: 0, wqi: 0, speed: 0, roll: 0, pitch: 0 }),
      onVisionUpdate: null,
      onToast: null
    },
    lastResult: null
  };

  function notifyToast(msg, kind = 'info') {
    if (typeof state.callbacks.onToast === 'function') {
      try { state.callbacks.onToast(msg, kind); } catch (_) {}
    }
  }

  function loadScriptOnce(src) {
    return new Promise((resolve, reject) => {
      if (document.querySelector(`script[src="${src}"]`)) return resolve();
      const s = document.createElement('script');
      s.src = src;
      s.async = true;
      s.onload = resolve;
      s.onerror = (err) => {
        s.remove();
        reject(err);
      };
      document.head.appendChild(s);
    });
  }

  function ensureCocoSsdLoaded() {
    if (state.cocoModel || state.cocoLoading) return;
    if (typeof navigator !== 'undefined' && navigator.onLine === false) return;
    state.cocoLoading = true;
    const badge = document.getElementById('omniCocoBadge');
    if (badge) badge.textContent = 'TF.js COCO: ĐANG TẢI...';
    loadScriptOnce('https://cdn.jsdelivr.net/npm/@tensorflow/tfjs@4.17.0/dist/tf.min.js')
      .then(() => loadScriptOnce('https://cdn.jsdelivr.net/npm/@tensorflow-models/coco-ssd@2.2.3/dist/coco-ssd.min.js'))
      .then(() => (global.cocoSsd ? global.cocoSsd.load() : null))
      .then((model) => {
        if (model) {
          state.cocoModel = model;
          if (badge) {
            badge.textContent = 'AI DEEP (80 VẬT): ONLINE';
            badge.style.color = '#34d399';
          }
        }
      })
      .catch(() => {
        if (badge) badge.textContent = 'AI HYBRID CV (OFFLINE OK)';
      })
      .finally(() => { state.cocoLoading = false; });
  }

  function projectTargetGps(normX, normH) {
    const tele = (typeof state.callbacks.getTelemetry === 'function') ? (state.callbacks.getTelemetry() || {}) : {};
    const lat = Number(tele.lat || 0);
    const lng = Number(tele.lng || 0);
    const hdg = Number(tele.heading || tele.hdg || 0);
    const fovDeg = 62;
    const relBearing = (normX - 0.5) * fovDeg;
    const bearingDeg = ((hdg + relBearing) % 360 + 360) % 360;
    const distM = Math.max(2, Math.min(85, Math.round(2.4 / Math.max(0.06, normH))));
    if (!Number.isFinite(lat) || !Number.isFinite(lng) || (Math.abs(lat) < 0.001 && Math.abs(lng) < 0.001)) {
      return { lat: 0, lng: 0, hasGps: false, distM, bearingDeg: Math.round(bearingDeg) };
    }
    const rad = (bearingDeg * Math.PI) / 180;
    const dLat = (distM * Math.cos(rad)) / 111111;
    const dLng = (distM * Math.sin(rad)) / (111111 * Math.max(0.2, Math.cos((lat * Math.PI) / 180)));
    return {
      lat: +(lat + dLat).toFixed(6),
      lng: +(lng + dLng).toFixed(6),
      hasGps: true,
      distM,
      bearingDeg: Math.round(bearingDeg)
    };
  }

  function applyUnderwaterDehaze(ctx, W, H) {
    try {
      const frame = ctx.getImageData(0, 0, W, H);
      const d = frame.data;
      const step = 16;
      let sumR = 0, sumG = 0, sumB = 0, cnt = 0;
      for (let i = 0; i < d.length; i += 4 * step) {
        sumR += d[i];
        sumG += d[i + 1];
        sumB += d[i + 2];
        cnt++;
      }
      if (cnt === 0) return;
      const avgR = sumR / cnt, avgG = sumG / cnt, avgB = sumB / cnt;
      const compGain = Math.min(2.1, Math.max(0.0, ((avgG * 0.65 + avgB * 0.35) - avgR) / Math.max(24, avgG)));
      for (let i = 0; i < d.length; i += 4) {
        const r = d[i], g = d[i + 1], b = d[i + 2];
        // Bù suy hao kênh Đỏ theo chiều sâu quang học + tăng tương phản nhẹ
        let nr = r + compGain * (g - r) * 0.95 + 10;
        let ng = (g - 128) * 1.12 + 128;
        let nb = (b - 128) * 1.06 + 122;
        nr = (nr - 128) * 1.14 + 128;
        d[i]     = nr < 0 ? 0 : (nr > 255 ? 255 : nr);
        d[i + 1] = ng < 0 ? 0 : (ng > 255 ? 255 : ng);
        d[i + 2] = nb < 0 ? 0 : (nb > 255 ? 255 : nb);
      }
      ctx.putImageData(frame, 0, 0);
    } catch (_) {
      // Canvas tainted (direct cross-origin fallback without proxy) -> skip safely
    }
  }

  function rgbToHsv(r, g, b) {
    const rn = r / 255, gn = g / 255, bn = b / 255;
    const max = Math.max(rn, gn, bn), min = Math.min(rn, gn, bn);
    const d = max - min;
    let h = 0;
    if (d > 0.0001) {
      if (max === rn) h = ((gn - bn) / d + (gn < bn ? 6 : 0)) * 60;
      else if (max === gn) h = ((bn - rn) / d + 2) * 60;
      else h = ((rn - gn) / d + 4) * 60;
    }
    const s = max === 0 ? 0 : d / max;
    return { h, s, v: max };
  }

  function calcDynamicConfidenceThreshold(luma, glarePct, clarity) {
    let thr = 0.35;
    const isMurky = clarity < 45;
    const isDim = luma < 75;
    const isHighGlare = glarePct > 25;
    if (isMurky || isDim || isHighGlare) {
      if (isMurky) thr -= Math.min(0.08, 0.04 + ((45 - clarity) / 33) * 0.04);
      if (isDim) thr -= Math.min(0.08, 0.04 + ((75 - luma) / 75) * 0.04);
      if (isHighGlare) thr -= Math.min(0.08, 0.04 + ((glarePct - 25) / 35) * 0.04);
      thr = Math.max(0.27, thr);
    } else if (clarity > 75 && luma >= 95 && glarePct < 12) {
      const bonus = Math.min(0.07, 0.03 + ((clarity - 75) / 23) * 0.025 + ((12 - glarePct) / 12) * 0.015);
      thr = Math.min(0.42, 0.35 + bonus);
    }
    return Math.max(0.26, Math.min(0.48, Number(thr.toFixed(3))));
  }

  function segmentAndAnalyzeFrame(ctx, W, H, sourceLabel, drawCtx) {
    const oCtx = drawCtx || ctx;
    if (!state.scratchCv) {
      state.scratchCv = document.createElement('canvas');
      state.scratchCv.width = 160;
      state.scratchCv.height = 90;
    }
    const sw = 160, sh = 90;
    const sctx = state.scratchCv.getContext('2d', { willReadFrequently: true });
    sctx.drawImage(ctx.canvas, 0, 0, sw, sh);

    let imgData;
    try {
      imgData = sctx.getImageData(0, 0, sw, sh).data;
    } catch (_) {
      return {
        source: sourceLabel,
        domain: 'tainted',
        zones: { shore_pct: 0, water_pct: 0, underwater_pct: 0, sky_pct: 0 },
        objects: [],
        people: [],
        sea_state: 'TÁCH NỀN CORS (DÙNG PROXY)',
        clarity: 0
      };
    }

    if (!state.prevLuma || state.prevLuma.length !== sw * sh) {
      state.prevLuma = new Uint8Array(sw * sh);
    }

    const tele = (typeof state.callbacks.getTelemetry === 'function') ? (state.callbacks.getTelemetry() || {}) : {};
    const cols = 32, rows = 18, cw = 5, ch = 5;
    const gridClass = new Uint8Array(cols * rows); // 0=water, 1=shore, 2=underwater, 3=sky
    const shorelineY = new Int16Array(cols).fill(-1);

    let skyCells = 0, shoreCells = 0, waterCells = 0, underCells = 0;
    let whitecapCells = 0, turbidSum = 0, motionTotal = 0, contrastSum = 0;
    let lumaSum = 0, glareCount = 0, sampledPx = 0;

    // Semantic cell storage for offline object clustering
    const cells = [];

    for (let gy = 0; gy < rows; gy++) {
      for (let gx = 0; gx < cols; gx++) {
        let sumR = 0, sumG = 0, sumB = 0, gradSum = 0;
        let vestPx = 0, skinPx = 0, motionPx = 0, fishPx = 0, coralPx = 0, kelpPx = 0, darkPx = 0, brightPx = 0;
        let n = 0;
        for (let py = gy * ch; py < (gy + 1) * ch; py++) {
          for (let px = gx * cw; px < (gx + 1) * cw; px++) {
            const p = py * sw + px;
            const i = p * 4;
            const r = imgData[i], g = imgData[i + 1], b = imgData[i + 2];
            sumR += r; sumG += g; sumB += b;
            n++;

            const yL = 0.299 * r + 0.587 * g + 0.114 * b;
            lumaSum += yL;
            if (yL > 235) glareCount++;
            sampledPx++;
            const prevY = state.prevLuma[p];
            state.prevLuma[p] = yL & 255;
            if (Math.abs(yL - prevY) > 15) motionPx++;

            if (px > gx * cw) {
              const pi = (p - 1) * 4;
              const pr = imgData[pi], pg = imgData[pi + 1], pb = imgData[pi + 2];
              gradSum += Math.abs(r - pr) + Math.abs(g - pg) + Math.abs(b - pb);
            }

            if (yL > 218) brightPx++;
            if (yL < 55) darkPx++;

            // Áo phao / Phao cứu sinh cam / vàng nổi bật
            if ((r > 165 && g > 55 && g < 195 && (r - b) > 65) || (r > 185 && g > 155 && b < 95)) {
              vestPx++;
            } else {
              // Da người (YCbCr)
              const cb = 128 - 0.1687 * r - 0.3313 * g + 0.5 * b;
              const cr = 128 + 0.5 * r - 0.4187 * g - 0.0813 * b;
              if (yL > 55 && cb >= 77 && cb <= 128 && cr >= 134 && cr <= 176) skinPx++;
            }

            // San hô / Sinh vật biển sắc màu dưới nước
            if ((r > 155 && b > 105 && g < 135) || (r > 175 && g > 85 && b < 110)) coralPx++;
            // Cỏ biển / Tảo lục
            if ((2 * g - r - b) > 26 && g > 65) kelpPx++;
            // Vảy cá phản quang bạc / cam vàng chuyển động
            if (yL > 150 && (b > g * 0.9 || (r > 180 && g > 110 && b < 95))) fishPx++;
          }
        }

        const mr = sumR / n, mg = sumG / n, mb = sumB / n;
        const avgGrad = gradSum / Math.max(1, n - ch);
        contrastSum += avgGrad;
        motionTotal += motionPx;
        const { h, s, v } = rgbToHsv(mr, mg, mb);
        const exG = 2 * mg - mr - mb;
        const warmness = mr - mb;

        let cls = 0; // water
        const depthNow = Number(tele.depth || tele.dep || 0);
        const forcedUnder = state.domainMode === 'underwater' || (state.domainMode === 'auto' && depthNow > 0.28);

        if (forcedUnder) {
          cls = 2;
          underCells++;
        } else if (gy <= 6 && ((s < 0.32 && v > 0.58) || (h >= 185 && h <= 245 && v > 0.62 && avgGrad < 24))) {
          cls = 3; // sky
          skyCells++;
        } else if (
          exG > 20 || // thảm thực vật / cây xanh ven bờ
          (warmness > 20 && (gy < 10 || avgGrad > 26)) || // đất/cát/bờ kè ấm màu
          (gy <= 5 && avgGrad > 36) // công trình/nhà trên bờ phía chân trời
        ) {
          cls = 1; // shore
          shoreCells++;
          shorelineY[gx] = gy;
        } else if (mb + mg > 2.35 * Math.max(10, mr) && gy >= 2 && s > 0.35 && skyCells < 10 && shoreCells < 12) {
          // Ảnh chụp ngập hoàn toàn dưới nước (kênh đỏ suy hao rất mạnh toàn khung)
          cls = 2;
          underCells++;
        } else {
          cls = 0; // mặt nước / biển
          waterCells++;
          if (brightPx >= 5 && avgGrad > 24) whitecapCells++;
          if (warmness > 12 || exG > 8) turbidSum += 1;
        }

        gridClass[gy * cols + gx] = cls;
        cells.push({
          gx, gy, cls, mr, mg, mb, avgGrad,
          vestPx, skinPx, motionPx, fishPx, coralPx, kelpPx, darkPx, brightPx,
          scorePerson: vestPx * 3.2 + skinPx * 2.1 + Math.min(motionPx, 16)
        });
      }
    }

    const total = cols * rows;
    const isUnderwaterFrame = (state.domainMode === 'underwater') || (underCells / total > 0.58);
    if (isUnderwaterFrame && state.dehazeEnabled) {
      applyUnderwaterDehaze(ctx, W, H);
    }

    const zones = {
      shore_pct: Math.round((shoreCells / total) * 100),
      water_pct: Math.round((waterCells / total) * 100),
      underwater_pct: Math.round((isUnderwaterFrame ? Math.max(underCells, total - shoreCells - skyCells) : underCells) / total * 100),
      sky_pct: Math.round((skyCells / total) * 100)
    };

    const seaIdx = whitecapCells;
    const seaState = isUnderwaterFrame
      ? 'MÔI TRƯỜNG NGẦM / DƯỚI BIỂN'
      : (seaIdx >= 14 ? 'SÓNG MẠNH / BIỂN ĐỘNG (CẤP 4+)' : (seaIdx >= 5 ? 'SÓNG NHẸ / BỌT TRẮNG (CẤP 2-3)' : 'MẶT NƯỚC ÊM (CẤP 0-1)'));
    const clarity = Math.max(12, Math.min(98, Math.round(45 + (contrastSum / total) * 1.15 - (turbidSum / Math.max(1, waterCells || 1)) * 35)));
    const frameLuma = Math.round(lumaSum / Math.max(1, sampledPx));
    const glarePct = Math.round((glareCount / Math.max(1, sampledPx)) * 100);
    const dynamicMinScore = calcDynamicConfidenceThreshold(frameLuma, glarePct, clarity);
    state.frameLuma = frameLuma;
    state.glarePct = glarePct;
    state.dynamicMinScore = dynamicMinScore;

    // ---- Nhận diện Vật thể & Sinh vật theo miền (kết hợp COCO-SSD 80 lớp + Hybrid CV Offline) ----
    const detections = [];
    const cocoRecent = (state.lastCocoPreds || []).filter(p => (performance.now() - p._ts) < 1700);

    // Helper gom cụm ô lân cận thành bounding box
    function clusterCells(predFn, label, category, domainTag, color, minCells = 2, maxBoxes = 3) {
      const visited = new Uint8Array(cols * rows);
      const boxes = [];
      for (let idx = 0; idx < cells.length; idx++) {
        if (visited[idx] || !predFn(cells[idx])) continue;
        const queue = [cells[idx]];
        visited[idx] = 1;
        let minX = cells[idx].gx, maxX = cells[idx].gx, minY = cells[idx].gy, maxY = cells[idx].gy;
        let cnt = 0, scoreAcc = 0, shoreVote = 0, waterVote = 0, underVote = 0;
        while (queue.length > 0) {
          const c = queue.pop();
          cnt++;
          scoreAcc += c.avgGrad + c.motionPx * 2 + c.vestPx * 3 + c.coralPx * 2 + c.kelpPx * 1.5;
          if (c.cls === 1) shoreVote++; else if (c.cls === 2) underVote++; else if (c.cls === 0) waterVote++;
          for (let dy = -1; dy <= 1; dy++) {
            for (let dx = -1; dx <= 1; dx++) {
              const nx = c.gx + dx, ny = c.gy + dy;
              if (nx < 0 || nx >= cols || ny < 0 || ny >= rows) continue;
              const nIdx = ny * cols + nx;
              if (!visited[nIdx] && predFn(cells[nIdx])) {
                visited[nIdx] = 1;
                queue.push(cells[nIdx]);
                minX = Math.min(minX, nx); maxX = Math.max(maxX, nx);
                minY = Math.min(minY, ny); maxY = Math.max(maxY, ny);
              }
            }
          }
        }
        if (cnt >= minCells) {
          const rx = (minX * cw / sw) * W;
          const ry = (minY * ch / sh) * H;
          const rw = Math.max(38, ((maxX - minX + 1) * cw / sw) * W);
          const rh = Math.max(34, ((maxY - minY + 1) * ch / sh) * H);
          const conf = Math.min(96, Math.max(54, Math.round(50 + scoreAcc / Math.max(1, cnt) * 0.72)));
          let autoDom = domainTag;
          if (autoDom === 'AUTO') {
            autoDom = isUnderwaterFrame ? 'DƯỚI BIỂN' : (shoreVote > waterVote ? 'TRÊN BỜ' : 'MẶT NƯỚC');
          }
          boxes.push({
            label,
            category,
            domain: autoDom,
            conf,
            bbox: [rx, ry, rw, rh],
            color,
            source: 'CV-HYBRID',
            proj: projectTargetGps((rx + rw * 0.5) / W, rh / H)
          });
        }
      }
      boxes.sort((a, b) => (b.bbox[2] * b.bbox[3]) - (a.bbox[2] * a.bbox[3]));
      boxes.slice(0, maxBoxes).forEach(b => detections.push(b));
    }

    // 1. Luôn ưu tiên COCO-SSD 80 lớp vật thể thật từ TensorFlow.js (khi model sẵn sàng)
    for (const pred of cocoRecent) {
      if (!pred.bbox || pred.score < 0.36) continue;
      const [rx, ry, rw, rh] = pred.bbox;
      const cxCell = Math.max(0, Math.min(cols - 1, Math.floor(((rx + rw * 0.5) / W) * cols)));
      const cyCell = Math.max(0, Math.min(rows - 1, Math.floor(((ry + rh * 0.75) / H) * rows)));
      const cellDom = gridClass[cyCell * cols + cxCell];
      const clsRaw = String(pred.class || '').toLowerCase();
      let viLabel = translateCocoClass(clsRaw);
      let domainTag = isUnderwaterFrame ? 'DƯỚI BIỂN' : (cellDom === 1 ? 'TRÊN BỜ' : (cellDom === 3 ? 'TRÊN KHÔNG' : 'MẶT BIỂN/NƯỚC'));
      let color = '#38bdf8';

      if (clsRaw === 'person') {
        if (isUnderwaterFrame) {
          viLabel = 'THỢ LẶN / NGƯỜI DƯỚI BIỂN';
          color = '#22d3ee';
        } else if (cellDom === 1) {
          viLabel = 'NGƯỜI TRÊN BỜ';
          color = '#a3e635';
        } else {
          viLabel = 'NGƯỜI TRÊN BIỂN / NẠN NHÂN';
          color = '#ef4444';
        }
      } else if (clsRaw === 'boat' || clsRaw === 'surfboard') {
        domainTag = 'MẶT BIỂN/NƯỚC';
        color = '#f59e0b';
      } else if (clsRaw === 'bottle' || clsRaw === 'cup' || clsRaw === 'backpack') {
        viLabel = `${viLabel} (VẬT NỔI/RÁC)`;
        color = '#fb7185';
      }

      detections.push({
        label: viLabel,
        category: clsRaw,
        domain: domainTag,
        conf: Math.round(pred.score * 100),
        bbox: [rx, ry, rw, rh],
        color,
        source: 'COCO-SSD',
        proj: projectTargetGps((rx + rw * 0.5) / W, rh / H)
      });
    }

    // 2. Lớp CV bổ sung bắt người mặc áo phao / người bơi nếu COCO chưa load hoặc offline
    const hasCocoPerson = detections.some(d => d.category === 'person');
    if (!hasCocoPerson) {
      clusterCells(
        (c) => (c.vestPx >= 4 || (c.skinPx >= 6 && c.motionPx >= 3) || c.scorePerson >= 28),
        isUnderwaterFrame ? 'THỢ LẶN / NGƯỜI DƯỚI NƯỚC' : 'NGƯỜI / NẠN NHÂN',
        'person',
        'AUTO',
        '#ef4444',
        2,
        2
      );
      // Cập nhật nhãn chính xác theo vùng bờ vs nước
      detections.forEach((d) => {
        if (d.category === 'person' && d.source === 'CV-HYBRID') {
          if (d.domain === 'TRÊN BỜ') {
            d.label = 'NGƯỜI TRÊN BỜ';
            d.color = '#a3e635';
          } else if (d.domain === 'DƯỚI BIỂN') {
            d.label = 'THỢ LẶN / NGƯỜI DƯỚI BIỂN';
            d.color = '#22d3ee';
          } else {
            d.label = 'NGƯỜI TRÊN BIỂN / NẠN NHÂN';
            d.color = '#ef4444';
          }
        }
      });
    }

    // 3. Phát hiện đối tượng đặc thù theo môi trường:
    if (isUnderwaterFrame) {
      clusterCells(
        (c) => c.motionPx >= 4 && c.fishPx >= 4 && c.gy >= 2 && c.gy <= 14,
        'CÁ & SINH VẬT BIỂN',
        'fish',
        'DƯỚI BIỂN',
        '#38bdf8',
        2,
        3
      );
      clusterCells(
        (c) => c.coralPx >= 5 && c.gy >= 8,
        'RẠN SAN HÔ',
        'coral',
        'ĐÁY BIỂN',
        '#f472b6',
        3,
        2
      );
      clusterCells(
        (c) => c.kelpPx >= 6 && c.gy >= 9,
        'THẢM CỎ BIỂN / TẢO',
        'seagrass',
        'ĐÁY BIỂN',
        '#34d399',
        3,
        2
      );
      clusterCells(
        (c) => c.darkPx >= 10 && c.avgGrad > 36 && c.gy >= 11,
        'ĐÁ NGẦM / TRẦM TÍCH',
        'rock',
        'ĐÁY BIỂN',
        '#94a3b8',
        4,
        2
      );
      clusterCells(
        (c) => c.brightPx >= 7 && c.motionPx <= 3 && c.gy >= 10 && c.coralPx < 4,
        'RÁC CHÌM / VẬT THỂ LẠ',
        'debris_sub',
        'ĐÁY BIỂN',
        '#fbbf24',
        2,
        2
      );
    } else {
      // Tàu thuyền / vật thể lớn trên mặt biển nếu COCO không bắt được
      if (!detections.some(d => d.category === 'boat')) {
        clusterCells(
          (c) => c.cls === 0 && c.avgGrad > 34 && c.gy >= 5 && c.gy <= 12 && c.darkPx >= 6 && c.brightPx >= 2,
          'TÀU THUYỀN / VẬT NỔI LỚN',
          'boat_cv',
          'MẶT BIỂN',
          '#f59e0b',
          5,
          2
        );
      }
      // Rác thải / tảo nổi mặt nước
      clusterCells(
        (c) => c.cls === 0 && c.gy >= 8 && (c.kelpPx >= 8 || (c.brightPx >= 6 && c.avgGrad > 28 && c.vestPx < 3)),
        'RÁC NỔI / ĐÁM TẢO BIỂN',
        'surface_debris',
        'MẶT NƯỚC',
        '#10b981',
        3,
        2
      );
      // Vật thể bay / Chim biển / Drone trong vùng bầu trời
      if (skyCells >= 12) {
        clusterCells(
          (c) => c.cls === 3 && (c.motionPx >= 4 || c.darkPx >= 4) && c.gy >= 1 && c.gy <= 5,
          'VẬT THỂ BAY / CHIM / DRONE',
          'sky_object',
          'BẦU TRỜI',
          '#60a5fa',
          2,
          2
        );
      }
      // Vật thể / cây cối / công trình / người trên bờ
      if (shoreCells >= 12) {
        clusterCells(
          (c) => c.cls === 1 && (2 * c.mg - c.mr - c.mb) > 22 && c.gy >= 2 && c.gy <= 12,
          'CÂY XANH / THẢM THỰC VẬT',
          'shore_veg',
          'TRÊN BỜ',
          '#22c55e',
          3,
          2
        );
        clusterCells(
          (c) => c.cls === 1 && c.avgGrad > 38 && c.gy >= 3 && c.gy <= 10,
          'VẬT THỂ / CÔNG TRÌNH TRÊN BỜ',
          'shore_object',
          'TRÊN BỜ',
          '#c084fc',
          4,
          2
        );
      }
    }

    // ---- Vẽ lớp Overlay AI lên Canvas (Đường bờ biển, Bounding Boxes, Telemetry HUD) ----
    if (oCtx !== ctx) {
      oCtx.clearRect(0, 0, W, H);
      const rawImg = document.getElementById('omniCamRawImg');
      if (rawImg) {
        rawImg.style.filter = (isUnderwaterFrame && state.dehazeEnabled)
          ? 'contrast(1.14) saturate(1.25) brightness(1.06)'
          : 'none';
      }
    }
    oCtx.save();
    // Vẽ đường ranh giới Bờ - Biển (Shoreline Boundary) khi khung hình có cả Bờ & Nước
    if (!isUnderwaterFrame && zones.shore_pct >= 8 && zones.water_pct >= 8) {
      oCtx.strokeStyle = 'rgba(250, 204, 21, 0.82)';
      oCtx.lineWidth = 2;
      oCtx.setLineDash([6, 4]);
      oCtx.beginPath();
      let started = false;
      for (let gx = 0; gx < cols; gx++) {
        let lastShore = -1;
        for (let gy = 0; gy < rows - 1; gy++) {
          if (gridClass[gy * cols + gx] === 1 && gridClass[(gy + 1) * cols + gx] === 0) {
            lastShore = gy + 1;
          }
        }
        if (lastShore > 0) {
          const sxPos = ((gx + 0.5) / cols) * W;
          const syPos = (lastShore / rows) * H;
          if (!started) { oCtx.moveTo(sxPos, syPos); started = true; }
          else oCtx.lineTo(sxPos, syPos);
        }
      }
      oCtx.stroke();
      oCtx.setLineDash([]);
    }

    // Vẽ Bounding Box + Nhãn tiếng Việt chi tiết cho từng đối tượng
    for (const det of detections) {
      const [rx, ry, rw, rh] = det.bbox;
      oCtx.strokeStyle = det.color;
      oCtx.lineWidth = det.category === 'person' ? 3 : 2;
      oCtx.strokeRect(rx, ry, rw, rh);

      const tag = `${det.label} ${det.conf}% · ~${det.proj.distM}m [${det.domain}]`;
      oCtx.font = 'bold 10px monospace';
      const tw = Math.min(W - 8, oCtx.measureText(tag).width + 10);
      const lx = Math.max(2, Math.min(W - tw - 2, rx));
      const ly = ry >= 20 ? ry - 18 : ry + 2;
      oCtx.fillStyle = det.category === 'person' && det.domain !== 'TRÊN BỜ'
        ? 'rgba(220, 38, 38, 0.90)'
        : 'rgba(2, 6, 23, 0.82)';
      oCtx.fillRect(lx, ly, tw, 17);
      oCtx.fillStyle = '#ffffff';
      oCtx.fillText(tag, lx + 5, ly + 12);
    }

    // Banner phân tích 4 miền (Trên bờ · Biển · Dưới biển · Bầu trời) ở mép trên
    oCtx.fillStyle = 'rgba(2, 6, 23, 0.72)';
    oCtx.fillRect(6, 6, Math.min(W - 12, 470), 22);
    oCtx.fillStyle = '#67e8f9';
    oCtx.font = 'bold 10px monospace';
    oCtx.fillText(
      `AI 4-MIỀN | BỜ:${zones.shore_pct}% · BIỂN:${zones.water_pct}% · DƯỚI BIỂN:${zones.underwater_pct}% · TRỜI:${zones.sky_pct}% | ${detections.length} VẬT THỂ`,
      12,
      20
    );
    oCtx.restore();

    const waterPeople = detections.filter(d => d.category === 'person' && d.domain !== 'TRÊN BỜ');
    const bestVictim = waterPeople[0] || null;
    if (waterPeople.length > 0 && bestVictim && bestVictim.conf >= 65) {
      state.sarConfirmStreak = (state.sarConfirmStreak || 0) + 1;
    } else {
      state.sarConfirmStreak = 0;
    }
    if (state.lastFrameArrivalPerfMs > 0) {
      const e2eMs = Math.max(1, Math.round(performance.now() - state.lastFrameArrivalPerfMs));
      state.e2eSamples.push(e2eMs);
      if (state.e2eSamples.length > 60) state.e2eSamples.shift();
      const sorted = state.e2eSamples.slice().sort((a, b) => a - b);
      const sum = state.e2eSamples.reduce((acc, v) => acc + v, 0);
      const p95Idx = Math.min(sorted.length - 1, Math.max(0, Math.ceil(sorted.length * 0.95) - 1));
      state.latencyStats = {
        ...state.latencyStats,
        e2e_last_ms: e2eMs,
        e2e_avg_ms: Math.round(sum / state.e2eSamples.length),
        e2e_p95_ms: sorted[p95Idx],
        e2e_max_ms: sorted[sorted.length - 1]
      };
    }
    const victimObj = bestVictim ? {
      conf: bestVictim.conf,
      lat: bestVictim.proj.lat,
      lng: bestVictim.proj.lng,
      hasGps: bestVictim.proj.hasGps,
      distM: bestVictim.proj.distM,
      bearingDeg: bestVictim.proj.bearingDeg
    } : null;
    const result = {
      source: sourceLabel,
      domain: isUnderwaterFrame ? 'underwater' : (zones.shore_pct > 15 ? 'shore_sea' : 'sea'),
      zones,
      sea_state: seaState,
      clarity,
      dynamic_threshold: dynamicMinScore,
      frame_luma: frameLuma,
      glare_pct: glarePct,
      sar_streak: state.sarConfirmStreak,
      latency: { ...state.latencyStats, infer_ms: state.lastInferMs },
      objects: detections,
      people_count: detections.filter(d => d.category === 'person').length,
      water_people_count: waterPeople.length,
      victim: victimObj,
      best_victim: victimObj ? { conf: victimObj.conf, proj: victimObj } : null,
      ts: Date.now()
    };
    state.lastResult = result;
    updateVisionHud(result);

    if (typeof state.callbacks.onVisionUpdate === 'function') {
      try { state.callbacks.onVisionUpdate(result); } catch (_) {}
    }

    // Tự động kích hoạt báo cáo /api/vision_report & cứu hộ nạn nhân nếu bật Tự Bung Phao
    if (isLocalGcsHost()) {
      const nowMs = Date.now();
      if (nowMs - state.lastTelemetryPostTs >= 2500) {
        state.lastTelemetryPostTs = nowMs;
        fetchWithTimeout('/api/vision_report', {
          method: 'POST',
          credentials: 'same-origin',
          headers: buildAuthHeaders({ 'Content-Type': 'application/json' }),
          body: JSON.stringify({
            people_count: result.people_count,
            domain: result.domain,
            sea_state: result.sea_state,
            underwater_clarity: result.clarity,
            dynamic_threshold: result.dynamic_threshold,
            frame_luma: result.frame_luma,
            glare_pct: result.glare_pct,
            sar_streak: result.sar_streak,
            latency: result.latency,
            zones: result.zones,
            victim_conf: bestVictim ? bestVictim.conf : 0,
            victim_lat: bestVictim ? bestVictim.proj.lat : 0,
            victim_lng: bestVictim ? bestVictim.proj.lng : 0,
            objects: detections.slice(0, 12).map(o => ({ label: o.label, conf: o.conf, domain: o.domain, distM: o.proj.distM }))
          })
        }, 3500).catch(() => {});
      }
      if (state.autoDropSar && bestVictim && bestVictim.conf >= 72 && state.sarConfirmStreak >= 3 && (nowMs - state.lastVictimAlertTs >= 8000)) {
        state.lastVictimAlertTs = nowMs;
        triggerSarVictimNow(true);
      }
    }

    return result;
  }

  function runOmniAnalysisOnCanvas(ctx, W, H, sourceLabel, drawCtx) {
    if (!state.aiEnabled) {
      if (drawCtx && drawCtx !== ctx) drawCtx.clearRect(0, 0, W, H);
      const st = document.getElementById('omniAiSummaryBadge');
      if (st) st.textContent = 'AI VISION: TẠM TẮT (CHỈ XEM VIDEO LIVE)';
      return null;
    }
    if (state.cocoModel && !state.cocoBusy && (performance.now() - state.lastCocoTs) > 450) {
      state.lastCocoTs = performance.now();
      state.cocoBusy = true;
      try {
        const inferStart = performance.now();
        state.cocoModel.detect(ctx.canvas, 12, state.dynamicMinScore || 0.35).then((preds) => {
          const ts = performance.now();
          state.lastInferMs = Math.round(ts - inferStart);
          state.lastCocoPreds = (preds || []).map(p => ({ ...p, _ts: ts }));
        }).catch(() => {}).finally(() => {
          state.cocoBusy = false;
        });
      } catch (_) {
        state.cocoBusy = false;
      }
    }
    return segmentAndAnalyzeFrame(ctx, W, H, sourceLabel, drawCtx);
  }

  function updateVisionHud(res) {
    const elShore = document.getElementById('omniZoneShore');
    const elWater = document.getElementById('omniZoneWater');
    const elUnder = document.getElementById('omniZoneUnder');
    const elSky   = document.getElementById('omniZoneSky');
    if (elShore) elShore.textContent = res.zones.shore_pct + '%';
    if (elWater) elWater.textContent = res.zones.water_pct + '%';
    if (elUnder) elUnder.textContent = res.zones.underwater_pct + '%';
    if (elSky)   elSky.textContent   = res.zones.sky_pct + '%';

    const seaEl = document.getElementById('omniSeaState');
    if (seaEl) seaEl.textContent = `${res.sea_state} • Độ trong: ${res.clarity}% • Ngưỡng AI: ${Math.round((state.dynamicMinScore || 0.35) * 100)}% • E2E: ${state.latencyStats.e2e_avg_ms}ms (P95:${state.latencyStats.e2e_p95_ms}ms · AI:${state.lastInferMs}ms)`;

    const badge = document.getElementById('omniAiSummaryBadge');
    if (badge) {
      if (res.water_people_count > 0) {
        badge.textContent = `🚨 PHÁT HIỆN ${res.water_people_count} NGƯỜI TRÊN BIỂN (${res.victim ? res.victim.conf : 85}%)`;
        badge.style.background = 'rgba(220,38,38,0.28)';
        badge.style.color = '#fca5a5';
        badge.style.borderColor = '#ef4444';
      } else if (res.objects.length > 0) {
        badge.textContent = `✅ NHẬN DIỆN ${res.objects.length} ĐỐI TƯỢNG (${res.domain.toUpperCase()})`;
        badge.style.background = 'rgba(6,182,212,0.18)';
        badge.style.color = '#67e8f9';
        badge.style.borderColor = '#06b6d4';
      } else {
        badge.textContent = 'ĐANG QUÉT ĐA MÔI TRƯỜNG...';
        badge.style.background = 'rgba(15,23,42,0.9)';
        badge.style.color = '#94a3b8';
        badge.style.borderColor = '#334155';
      }
    }

    const listEl = document.getElementById('omniDetectionsList');
    if (listEl) {
      if (!res.objects.length) {
        listEl.innerHTML = '<div style="color:#64748b">Chưa thấy đối tượng nổi bật trong khung hình...</div>';
      } else {
        listEl.innerHTML = res.objects.slice(0, 8).map((o) => {
          const gpsStr = o.proj.hasGps ? `${o.proj.lat.toFixed(5)}, ${o.proj.lng.toFixed(5)}` : 'Chờ GPS';
          return `<div style="display:flex;justify-content:space-between;align-items:center;padding:4px 7px;border-radius:6px;background:rgba(15,23,42,0.85);border-left:3px solid ${o.color};margin-bottom:4px">` +
            `<span><b style="color:${o.color}">${escapeHtml(o.label)}</b> <span style="color:#94a3b8">[${escapeHtml(o.domain)}]</span></span>` +
            `<span style="color:#e2e8f0">${o.conf}% · ~${o.proj.distM}m · <span style="color:#38bdf8">${gpsStr}</span></span>` +
          `</div>`;
        }).join('');
      }
    }
  }

  function drawSimFrame() {
    const cv = document.getElementById('omniVisionCanvas');
    if (!cv || !cv.getContext) return;
    state.lastFrameArrivalPerfMs = performance.now();
    const ctx = cv.getContext('2d');
    const W = cv.width, H = cv.height, t = performance.now() * 0.0022;

    if (state.simScene === 'underwater') {
      // 3. Cảnh Dưới Đáy Biển: nước xanh thẫm, tia sáng caustic, san hô, cỏ biển, cá bơi, đá ngầm, rác chìm, lồng tời
      const g = ctx.createLinearGradient(0, 0, 0, H);
      g.addColorStop(0, '#04394e');
      g.addColorStop(0.55, '#03293a');
      g.addColorStop(1, '#021721');
      ctx.fillStyle = g;
      ctx.fillRect(0, 0, W, H);

      // Tia sáng khúc xạ mặt biển
      for (let i = 0; i < 6; i++) {
        ctx.fillStyle = 'rgba(56, 189, 248, 0.06)';
        ctx.beginPath();
        const x0 = 60 + i * 95 + Math.sin(t + i) * 18;
        ctx.moveTo(x0, 0); ctx.lineTo(x0 + 36, 0); ctx.lineTo(x0 - 20, H); ctx.lineTo(x0 - 65, H);
        ctx.closePath(); ctx.fill();
      }
      // Đáy cát & đá ngầm
      ctx.fillStyle = '#334155';
      ctx.beginPath();
      ctx.moveTo(0, H - 52);
      ctx.quadraticCurveTo(110, H - 90, 210, H - 50);
      ctx.quadraticCurveTo(360, H - 30, W, H - 62);
      ctx.lineTo(W, H); ctx.lineTo(0, H);
      ctx.fill();

      // Thảm cỏ biển (Seagrass)
      ctx.strokeStyle = '#10b981'; ctx.lineWidth = 4;
      for (let x = 28; x < 185; x += 14) {
        ctx.beginPath();
        ctx.moveTo(x, H - 40);
        ctx.quadraticCurveTo(x + Math.sin(t * 2 + x) * 10, H - 90, x + Math.sin(t * 2.5 + x) * 16, H - 125);
        ctx.stroke();
      }
      // Rạn san hô hồng/cam rực rỡ
      ctx.fillStyle = '#f43f5e';
      ctx.beginPath(); ctx.arc(465, H - 58, 34, Math.PI, 0); ctx.fill();
      ctx.fillStyle = '#fb923c';
      ctx.beginPath(); ctx.arc(510, H - 54, 24, Math.PI, 0); ctx.fill();
      // Đàn cá bơi chuyển động
      const fx = ((t * 58) % (W + 120)) - 60;
      const fy = 135 + Math.sin(t * 2.5) * 18;
      ctx.fillStyle = '#fbbf24';
      ctx.beginPath(); ctx.ellipse(fx, fy, 26, 11, 0, 0, Math.PI * 2); ctx.fill();
      ctx.beginPath(); ctx.moveTo(fx - 24, fy); ctx.lineTo(fx - 38, fy - 10); ctx.lineTo(fx - 38, fy + 10); ctx.fill();
      // Rác chai nhựa / vật thể chìm sáng ở đáy
      ctx.fillStyle = '#e2e8f0';
      ctx.fillRect(285, H - 46, 36, 14);
      ctx.fillStyle = '#38bdf8';
      ctx.fillRect(296, H - 44, 14, 10);
    } else if (state.simScene === 'sar_flood') {
      // 2. Cảnh Cứu Hộ Nạn Nhân Trên Biển / Nước Lũ (áo phao cam vẫy tay)
      const g = ctx.createLinearGradient(0, 0, 0, H);
      g.addColorStop(0, '#0f2736');
      g.addColorStop(0.28, '#1e3a4c');
      g.addColorStop(1, '#102521');
      ctx.fillStyle = g;
      ctx.fillRect(0, 0, W, H);
      ctx.strokeStyle = 'rgba(148, 163, 184, 0.28)';
      ctx.lineWidth = 1.6;
      for (let y = 100; y < H; y += 22) {
        ctx.beginPath();
        for (let x = 0; x <= W; x += 20) {
          const wy = y + Math.sin(x * 0.025 + t + y * 0.04) * 5;
          if (x === 0) ctx.moveTo(x, wy); else ctx.lineTo(x, wy);
        }
        ctx.stroke();
      }
      const vx = 320 + Math.sin(t * 0.65) * 90;
      const vy = 215 + Math.cos(t * 0.9) * 10;
      const arm = Math.sin(t * 4.5) * 14;
      ctx.fillStyle = '#f97316'; // Áo phao cam cứu hộ
      ctx.fillRect(vx - 19, vy - 12, 38, 30);
      ctx.fillStyle = '#e2a889'; // Đầu & cánh tay (da người YCbCr)
      ctx.beginPath(); ctx.arc(vx, vy - 24, 14, 0, Math.PI * 2); ctx.fill();
      ctx.strokeStyle = '#e2a889'; ctx.lineWidth = 7;
      ctx.beginPath(); ctx.moveTo(vx - 18, vy - 2); ctx.lineTo(vx - 38, vy - 24 + arm); ctx.stroke();
      ctx.beginPath(); ctx.moveTo(vx + 18, vy - 2); ctx.lineTo(vx + 38, vy - 24 - arm); ctx.stroke();
    } else {
      // 1. Cảnh Hỗn Hợp Trên Bờ + Mặt Biển + Thuyền + Người Bơi + Rác Nổi
      const skyG = ctx.createLinearGradient(0, 0, 0, 110);
      skyG.addColorStop(0, '#0c4a6e'); skyG.addColorStop(1, '#38bdf8');
      ctx.fillStyle = skyG; ctx.fillRect(0, 0, W, 105);

      // Bờ đất, bãi cát & thảm thực vật bên trái/trên bờ
      ctx.fillStyle = '#ca8a4b';
      ctx.beginPath();
      ctx.moveTo(0, 82); ctx.lineTo(290, 96); ctx.lineTo(185, 210); ctx.lineTo(0, 210);
      ctx.closePath(); ctx.fill();
      ctx.fillStyle = '#15803d';
      ctx.fillRect(0, 70, 240, 32);

      // Mặt biển xanh sóng
      const seaG = ctx.createLinearGradient(0, 100, 0, H);
      seaG.addColorStop(0, '#0284c7'); seaG.addColorStop(1, '#082f49');
      ctx.fillStyle = seaG;
      ctx.beginPath();
      ctx.moveTo(275, 96); ctx.lineTo(W, 96); ctx.lineTo(W, H); ctx.lineTo(0, H); ctx.lineTo(0, 200); ctx.lineTo(185, 200);
      ctx.closePath(); ctx.fill();

      // Sóng biển & bọt trắng
      ctx.strokeStyle = 'rgba(224, 242, 254, 0.35)';
      ctx.lineWidth = 2;
      for (let y = 120; y < H; y += 26) {
        ctx.beginPath();
        for (let x = 160; x <= W; x += 22) {
          const wy = y + Math.sin(x * 0.03 + t + y * 0.05) * 4;
          if (x === 160) ctx.moveTo(x, wy); else ctx.lineTo(x, wy);
        }
        ctx.stroke();
      }
      // Người đứng trên bờ
      ctx.fillStyle = '#e2a889';
      ctx.beginPath(); ctx.arc(82, 108, 9, 0, Math.PI * 2); ctx.fill();
      ctx.fillStyle = '#facc15'; ctx.fillRect(72, 118, 20, 28);
      // Thuyền tuần tra ngoài biển
      const bx = 450 + Math.sin(t * 0.5) * 35;
      ctx.fillStyle = '#dc2626';
      ctx.beginPath(); ctx.moveTo(bx - 42, 168); ctx.lineTo(bx + 42, 168); ctx.lineTo(bx + 30, 188); ctx.lineTo(bx - 30, 188); ctx.closePath(); ctx.fill();
      ctx.fillStyle = '#f8fafc'; ctx.fillRect(bx - 16, 148, 32, 20);
      // Người bơi / áo phao dưới biển
      const sx = 310 + Math.cos(t * 0.8) * 30;
      ctx.fillStyle = '#f97316'; ctx.fillRect(sx - 15, 238, 30, 22);
      ctx.fillStyle = '#e2a889'; ctx.beginPath(); ctx.arc(sx, 226, 11, 0, Math.PI * 2); ctx.fill();
      // Đám tảo/rác nổi
      ctx.fillStyle = '#16a34a';
      ctx.beginPath(); ctx.ellipse(490, 285, 42, 14, 0.1, 0, Math.PI * 2); ctx.fill();
    }

    runOmniAnalysisOnCanvas(ctx, W, H, 'SIM-' + state.simScene.toUpperCase());
  }

  function deriveStreamUrl(url) {
    if (!url) return '';
    if (url.includes('/stream')) return url;
    if (url.endsWith('/capture')) {
      try {
        const u = new URL(url, global.location.href);
        u.port = '81';
        u.pathname = '/stream';
        u.search = '';
        return u.toString();
      } catch (_) {
        return url.replace(/\/capture.*$/i, ':81/stream');
      }
    }
    return url;
  }

  function hideAuthBanner() {
    const el = document.getElementById('omniAuthOverlay');
    if (el) el.style.display = 'none';
  }

  function showAuthBanner(msg, title) {
    const el = document.getElementById('omniAuthOverlay');
    const hdr = document.getElementById('omniAuthOverlayTitle');
    const txt = document.getElementById('omniAuthOverlayMsg');
    if (hdr) hdr.textContent = title || '🔒 HỖ TRỢ KẾT NỐI CAMERA & GCS';
    if (txt && msg) txt.textContent = msg;
    if (el) el.style.display = 'flex';
  }

  function stopAllStreams() {
    if (state.snapTimer) { clearInterval(state.snapTimer); state.snapTimer = null; }
    if (state.simTimer) { clearInterval(state.simTimer); state.simTimer = null; }
    if (state.webcamRaf) { cancelAnimationFrame(state.webcamRaf); state.webcamRaf = 0; }
    if (state.activeSnapLoader) {
      try {
        state.activeSnapLoader.onload = null;
        state.activeSnapLoader.onerror = null;
        state.activeSnapLoader.src = '';
      } catch (_) {}
      state.activeSnapLoader = null;
    }
    if (state.webcamStream) {
      try { state.webcamStream.getTracks().forEach(tr => tr.stop()); } catch (_) {}
      state.webcamStream = null;
    }
    const img = document.getElementById('omniCamRawImg');
    if (img) {
      img.onload = null;
      img.onerror = null;
      img.removeAttribute('src');
      img.style.filter = 'none';
      img.style.display = 'none';
      img.classList.add('hidden');
    }
    const vid = document.getElementById('omniCamVideo');
    if (vid) {
      try { vid.pause(); } catch (_) {}
      vid.srcObject = null;
      vid.style.display = 'none';
      vid.classList.add('hidden');
    }
    hideAuthBanner();
    state.snapBusy = false;
    state.sarConfirmStreak = 0;
  }

  function startFastSnapshotLoop(url, useProxy, st, img, cv) {
    if (state.snapTimer) { clearInterval(state.snapTimer); state.snapTimer = null; }
    img.style.display = 'none';
    img.classList.add('hidden');
    cv.style.display = 'block';
    cv.classList.remove('hidden');
    let failSeq = 0;
    let noCorsFallback = false;
    const snapSrc = () => {
      if (useProxy && state.proxySupported !== false) {
        return '/api/cam_proxy?url=' + encodeURIComponent(url) + '&_t=' + Date.now();
      }
      const sUrl = deriveSnapshotUrl(url);
      return sUrl + (sUrl.includes('?') ? '&' : '?') + '_t=' + Date.now();
    };
    const handleFailure = (isTimeout) => {
      if (!state.modalOpen || state.sourceMode !== 'esp32') return;
      if (!useProxy && !noCorsFallback && !isTimeout) {
        noCorsFallback = true;
        if (st) st.textContent = 'Thử nạp ảnh ESP32-CAM trực tiếp không cần CORS...';
        return;
      }
      failSeq++;
      if (useProxy && failSeq >= 2 && state.proxySupported !== false) {
        state.proxySupported = false;
        failSeq = 0;
        if (st) st.textContent = 'Chuyển sang ESP32-CAM /capture trực tiếp...';
        return;
      }
      if (st) {
        st.textContent = (isTimeout ? 'Hết thời gian kết nối' : 'Không kết nối được') +
          ' ESP32-CAM (' + url + ') — kiểm tra Wi-Fi & nguồn';
      }
      if (failSeq >= 2) {
        showAuthBanner(
          'Không thể tải hình từ ESP32-CAM (' + url + '). Hãy kiểm tra nguồn/Wi-Fi ESP32-CAM, nhấn Thử lại, hoặc chọn Cam Laptop/USB / Mô phỏng AI.',
          '📡 KHÔNG KẾT NỐI ĐƯỢC ESP32-CAM'
        );
      }
    };
    const pullFrame = () => {
      if (!state.modalOpen || state.sourceMode !== 'esp32') return;
      if (state.snapBusy) return;
      state.snapBusy = true;
      const useRawImg = noCorsFallback;
      const loader = useRawImg ? img : new Image();
      state.activeSnapLoader = useRawImg ? null : loader;
      if (useRawImg) {
        loader.removeAttribute('crossOrigin');
        img.classList.remove('hidden');
        img.style.display = 'block';
      } else {
        loader.crossOrigin = 'anonymous';
      }
      const timeoutTimer = setTimeout(() => {
        loader.onload = null;
        loader.onerror = null;
        if (!useRawImg) loader.src = '';
        if (state.activeSnapLoader === loader) state.activeSnapLoader = null;
        state.snapBusy = false;
        handleFailure(true);
      }, 2200);
      loader.onload = () => {
        clearTimeout(timeoutTimer);
        state.snapBusy = false;
        if (state.activeSnapLoader === loader) state.activeSnapLoader = null;
        if (!state.modalOpen || state.sourceMode !== 'esp32') return;
        state.lastFrameArrivalPerfMs = performance.now();
        failSeq = 0;
        hideAuthBanner();
        if (useProxy) state.proxySupported = true;
        const ctx = cv.getContext('2d');
        if (useRawImg) {
          ctx.clearRect(0, 0, cv.width, cv.height);
          if (st) st.textContent = 'ESP32-CAM Live (Không CORS — hiển thị ảnh trực tiếp): ' + url;
        } else {
          ctx.drawImage(loader, 0, 0, cv.width, cv.height);
          runOmniAnalysisOnCanvas(ctx, cv.width, cv.height, 'ESP32-CAM FAST');
        }
      };
      loader.onerror = () => {
        clearTimeout(timeoutTimer);
        loader.onload = null;
        loader.onerror = null;
        if (!useRawImg) loader.src = '';
        if (state.activeSnapLoader === loader) state.activeSnapLoader = null;
        state.snapBusy = false;
        handleFailure(false);
      };
      loader.src = snapSrc();
    };
    pullFrame();
    state.snapTimer = setInterval(pullFrame, state.snapshotPoll ? 220 : 120);
  }

  async function applyEsp32CamUrl(url) {
    stopAllStreams();
    state.sourceMode = url ? 'esp32' : 'idle';
    const img = document.getElementById('omniCamRawImg');
    const cv = document.getElementById('omniVisionCanvas');
    const st = document.getElementById('omniCamStatus');
    if (!url || !img || !cv) {
      if (cv) { cv.style.display = 'block'; cv.classList.remove('hidden'); drawSimFrame(); }
      if (st) st.textContent = 'Chưa đặt URL ESP32-CAM — chọn Cam Laptop hoặc Mô phỏng AI Đa Môi Trường';
      return;
    }

    // Mixed Content guard on HTTPS non-local hosts (e.g. Firebase Hosting)
    const isHttpsNonLocal = Boolean(global.location && global.location.protocol === 'https:' && !isLocalGcsHost());
    if (isHttpsNonLocal && /^http:\/\//i.test(url)) {
      if (st) st.textContent = 'Trang HTTPS Cloud không thể tải trực tiếp Camera HTTP nội bộ (' + url + '). Chuyển sang Mô phỏng AI hoặc dùng Webcam!';
      notifyToast('Mixed Content: Mở qua Trạm Bờ GCS (http://localhost:8080) để xem ESP32-CAM LAN, hoặc dùng Webcam/Mô phỏng.', 'warning');
      toggleSimulation(true);
      return;
    }

    const isDirectEspGcsAp = /^192\.168\.4\./.test(global.location.hostname || '') || (global.location.hostname || '').endsWith('.local');
    let useProxy = isLocalGcsHost() && !isDirectEspGcsAp && state.proxySupported !== false;
    let proxySkippedAuth = false;

    if (useProxy && global.UsvCore && typeof global.UsvCore.checkGcsAuthStatus === 'function') {
      let authed = await global.UsvCore.checkGcsAuthStatus();
      if (!state.modalOpen) return;
      if (!authed && typeof global.UsvCore.getGcsToken === 'function' && global.UsvCore.getGcsToken()) {
        authed = await global.UsvCore.loginGcsSession();
        if (!state.modalOpen) return;
      }
      if (!authed) {
        // Chưa đăng nhập Token GCS: tự chuyển sang kết nối trực tiếp ESP32-CAM thay vì khóa màn hình
        useProxy = false;
        proxySkippedAuth = true;
      }
    }
    if (!state.modalOpen) return;

    ensureCocoSsdLoaded();

    if (state.snapshotPoll) {
      startFastSnapshotLoop(url, useProxy, st, img, cv);
      if (st) {
        st.textContent = useProxy
          ? ('ESP32-CAM AI (Snapshot Proxy): ' + url)
          : ('ESP32-CAM AI (Snapshot trực tiếp' + (proxySkippedAuth ? ' - chưa đăng nhập Proxy GCS' : '') + '): ' + url);
      }
      return;
    }

    // Luồng VIDEO TRỰC TUYẾN 25-30 FPS: <img> chạy native MJPEG bên dưới, Canvas trong suốt vẽ khung AI bên trên!
    const streamTarget = deriveStreamUrl(url);
    const liveSrc = useProxy
      ? '/api/cam_stream?url=' + encodeURIComponent(streamTarget)
      : streamTarget;

    if (!state.frameBufCanvas) {
      state.frameBufCanvas = document.createElement('canvas');
      state.frameBufCanvas.width = cv.width || 640;
      state.frameBufCanvas.height = cv.height || 360;
    }
    const oCtx = cv.getContext('2d');
    oCtx.clearRect(0, 0, cv.width, cv.height);

    img.classList.remove('hidden');
    img.style.display = 'block';
    cv.classList.remove('hidden');
    cv.style.display = 'block';
    if (useProxy) img.crossOrigin = 'anonymous';
    else img.removeAttribute('crossOrigin');

    let taintedAiProxy = false;
    let streamErrored = false;
    img.onerror = () => {
      if (streamErrored || state.sourceMode !== 'esp32' || !state.modalOpen || state.snapshotPoll) return;
      streamErrored = true;
      if (st) st.textContent = 'Stream :81 gián đoạn -> chuyển sang chế độ truyền khung nhanh /capture (8 FPS)...';
      startFastSnapshotLoop(url, useProxy, st, img, cv);
    };
    img.src = liveSrc + (liveSrc.includes('?') ? '&' : '?') + '_t=' + Date.now();
    if (st) {
      st.textContent = useProxy
        ? ('LIVE VIDEO 25-30 FPS (Proxy Zero-Delay): ' + streamTarget)
        : ('Trực tiếp ESP32-CAM' + (proxySkippedAuth ? ' (Chưa đăng nhập Proxy GCS)' : '') + ': ' + streamTarget);
    }

    // Tách luồng AI chạy độc lập 150ms/lần không làm nghẽn khung hình Video Live!
    state.snapTimer = setInterval(() => {
      if (!state.modalOpen || state.sourceMode !== 'esp32' || streamErrored) return;
      if (!state.aiEnabled) {
        oCtx.clearRect(0, 0, cv.width, cv.height);
        return;
      }
      if (taintedAiProxy) {
        if (state.snapBusy) return;
        state.snapBusy = true;
        const pImg = new Image();
        state.activeSnapLoader = pImg;
        pImg.crossOrigin = 'anonymous';
        const watchdogTimer = setTimeout(() => {
          pImg.onload = null;
          pImg.onerror = null;
          pImg.src = '';
          if (state.activeSnapLoader === pImg) state.activeSnapLoader = null;
          state.snapBusy = false;
        }, 2200);
        pImg.onload = () => {
          clearTimeout(watchdogTimer);
          state.snapBusy = false;
          if (state.activeSnapLoader === pImg) state.activeSnapLoader = null;
          if (!state.modalOpen || state.sourceMode !== 'esp32') return;
          state.lastFrameArrivalPerfMs = performance.now();
          const fCtx = state.frameBufCanvas.getContext('2d', { willReadFrequently: true });
          fCtx.drawImage(pImg, 0, 0, state.frameBufCanvas.width, state.frameBufCanvas.height);
          runOmniAnalysisOnCanvas(fCtx, state.frameBufCanvas.width, state.frameBufCanvas.height, 'ESP32-CAM LIVE', oCtx);
        };
        pImg.onerror = () => {
          clearTimeout(watchdogTimer);
          pImg.onload = null;
          pImg.onerror = null;
          pImg.src = '';
          if (state.activeSnapLoader === pImg) state.activeSnapLoader = null;
          state.snapBusy = false;
        };
        const aiSnapUrl = useProxy ? ('/api/cam_proxy?url=' + encodeURIComponent(url)) : deriveSnapshotUrl(url);
        pImg.src = aiSnapUrl + (aiSnapUrl.includes('?') ? '&' : '?') + '_t=' + Date.now();
        return;
      }
      if (img.naturalWidth > 0 && img.naturalHeight > 0) {
        try {
          state.lastFrameArrivalPerfMs = performance.now();
          const fCtx = state.frameBufCanvas.getContext('2d', { willReadFrequently: true });
          fCtx.drawImage(img, 0, 0, state.frameBufCanvas.width, state.frameBufCanvas.height);
          const res = runOmniAnalysisOnCanvas(fCtx, state.frameBufCanvas.width, state.frameBufCanvas.height, 'ESP32-CAM LIVE', oCtx);
          if (res && res.domain === 'tainted') taintedAiProxy = true;
        } catch (_) {
          taintedAiProxy = true;
        }
      }
    }, 150);
  }

  async function toggleWebcam(forceOn) {
    const vid = document.getElementById('omniCamVideo');
    const img = document.getElementById('omniCamRawImg');
    const cv  = document.getElementById('omniVisionCanvas');
    const st  = document.getElementById('omniCamStatus');
    if (state.sourceMode === 'webcam' && !forceOn) {
      stopAllStreams();
      state.sourceMode = 'idle';
      applyEsp32CamUrl(state.camUrl);
      return;
    }
    stopAllStreams();
    hideAuthBanner();
    if (!navigator.mediaDevices || !navigator.mediaDevices.getUserMedia) {
      const originWarn = 'Trình duyệt chỉ cấp quyền Webcam trên http://localhost:8080 hoặc HTTPS.';
      if (st) st.textContent = originWarn;
      showAuthBanner(originWarn, '⚠️ TRÌNH DUYỆT CHẶN WEBCAM');
      notifyToast(originWarn, 'error');
      return;
    }
    try {
      try {
        state.webcamStream = await navigator.mediaDevices.getUserMedia({
          video: { facingMode: { ideal: 'environment' }, width: { ideal: 640 }, height: { ideal: 360 } },
          audio: false
        });
      } catch (_) {
        state.webcamStream = await navigator.mediaDevices.getUserMedia({ video: true, audio: false });
      }
      if (!state.modalOpen) {
        stopAllStreams();
        return;
      }
      if (img) { img.style.display = 'none'; img.classList.add('hidden'); }
      if (vid) {
        vid.srcObject = state.webcamStream;
        vid.classList.remove('hidden');
        vid.style.display = 'block';
        await vid.play().catch(() => {});
      }
      if (cv) {
        cv.classList.remove('hidden');
        cv.style.display = 'block';
      }
      if (!state.frameBufCanvas && cv) {
        state.frameBufCanvas = document.createElement('canvas');
        state.frameBufCanvas.width = cv.width || 640;
        state.frameBufCanvas.height = cv.height || 360;
      }
      const oCtx = cv ? cv.getContext('2d') : null;
      if (oCtx && cv) oCtx.clearRect(0, 0, cv.width, cv.height);

      state.sourceMode = 'webcam';
      ensureCocoSsdLoaded();
      if (st) st.textContent = 'Webcam / Camera Thiết Bị Live + AI Nhận Diện 4 Miền';
      state.lastWebcamAnalysisTs = 0;
      const step = (now) => {
        if (!state.webcamStream || !state.modalOpen || state.sourceMode !== 'webcam') return;
        if (vid && cv && oCtx && vid.readyState >= 2 && (now - state.lastWebcamAnalysisTs) >= 140) {
          state.lastWebcamAnalysisTs = now;
          state.lastFrameArrivalPerfMs = performance.now();
          if (state.aiEnabled && state.frameBufCanvas) {
            const fCtx = state.frameBufCanvas.getContext('2d', { willReadFrequently: true });
            fCtx.drawImage(vid, 0, 0, state.frameBufCanvas.width, state.frameBufCanvas.height);
            runOmniAnalysisOnCanvas(fCtx, state.frameBufCanvas.width, state.frameBufCanvas.height, 'WEBCAM', oCtx);
          } else {
            oCtx.clearRect(0, 0, cv.width, cv.height);
          }
        }
        state.webcamRaf = requestAnimationFrame(step);
      };
      state.webcamRaf = requestAnimationFrame(step);
    } catch (err) {
      const msg = 'Không mở được Cam Laptop/USB (' + (err && err.name ? err.name + ': ' : '') + (err && err.message ? err.message : err) + '). Hãy cấp quyền Camera cho trình duyệt hoặc mở qua http://localhost:8080.';
      if (st) st.textContent = msg;
      showAuthBanner(msg, '📹 KHÔNG MỞ ĐƯỢC WEBCAM');
      notifyToast('Không mở được Camera: ' + (err && err.message ? err.message : err), 'error');
    }
  }

  function toggleSimulation(forceOn) {
    const img = document.getElementById('omniCamRawImg');
    const cv = document.getElementById('omniVisionCanvas');
    const st = document.getElementById('omniCamStatus');
    if (state.simTimer && !forceOn) {
      stopAllStreams();
      state.sourceMode = 'idle';
      applyEsp32CamUrl(state.camUrl);
      return;
    }
    stopAllStreams();
    state.sourceMode = 'sim';
    ensureCocoSsdLoaded();
    if (img) { img.style.display = 'none'; img.classList.add('hidden'); }
    if (cv) { cv.style.display = 'block'; cv.classList.remove('hidden'); }
    drawSimFrame();
    state.simTimer = setInterval(drawSimFrame, 110);
    if (st) st.textContent = 'Mô Phỏng AI Đa Môi Trường (' + state.simScene + ')';
  }

  async function sendCamHardwareCtrl(varName, val) {
    const base = deriveCamBaseUrl(state.camUrl);
    if (!base) {
      notifyToast('Hãy nhập URL ESP32-CAM trước!', 'warn');
      return;
    }
    try {
      const res = await fetchWithTimeout(`${base}/control?var=${encodeURIComponent(varName)}&val=${encodeURIComponent(val)}`, {
        method: 'POST',
        mode: 'cors',
        headers: buildAuthHeaders()
      }, 3500);
      if (res.status === 401) {
        notifyToast('ESP32-CAM yêu cầu Token quản trị (X-GCS-Token) để chỉnh Flash/Chế độ.', 'warn');
        return;
      }
      if (!res.ok) {
        notifyToast(`ESP32-CAM trả lỗi HTTP ${res.status} khi chỉnh ${varName}`, 'warn');
        return;
      }
      notifyToast(`ESP32-CAM: ${varName}=${val}`, 'success');
    } catch (_) {
      notifyToast('Không gửi được lệnh /control trực tiếp tới ESP32-CAM', 'warn');
    }
  }

  async function triggerSarVictimNow(fromAuto = false) {
    if (!isLocalGcsHost()) {
      notifyToast('Cảnh báo SOS tại chỗ (Nút Bung Phao CO2 chỉ khả dụng khi kết nối Trạm Bờ GCS)', 'warn');
      return;
    }
    const v = state.lastResult && state.lastResult.victim;
    const tele = (typeof state.callbacks.getTelemetry === 'function') ? (state.callbacks.getTelemetry() || {}) : {};
    const lat = (v && v.hasGps) ? v.lat : Number(tele.lat || 0);
    const lng = (v && v.hasGps) ? v.lng : Number(tele.lng || 0);
    const conf = v ? v.conf : 90;
    const sarStart = performance.now();
    try {
      const res = await fetchWithTimeout('/api/sar_victim', {
        method: 'POST',
        credentials: 'same-origin',
        headers: buildAuthHeaders({ 'Content-Type': 'application/json' }),
        body: JSON.stringify({ conf, lat, lng, drop: 1 })
      }, 3500);
      const ct = (res.headers.get('content-type') || '').toLowerCase();
      if (res.ok && !ct.includes('text/html')) {
        notifyToast(fromAuto ? 'AI AUTO-SAR: Đã bung phao cứu sinh!' : 'Đã phát lệnh Cứu Hộ SOS + Bung Phao CO2!', 'success');
      } else {
        notifyToast('Cảnh báo tại chỗ (Trạm Bờ chưa nối USB/AP hoặc chưa xác thực Token)', 'warn');
      }
    } catch (_) {
      notifyToast('Cảnh báo SOS cục bộ (không kết nối tới GCS)', 'warn');
    } finally {
      state.latencyStats.sar_alert_ms = Math.max(1, Math.round(performance.now() - sarStart));
    }
  }

  function downloadCapturePng() {
    const cv = document.getElementById('omniVisionCanvas');
    const img = document.getElementById('omniCamRawImg');
    const vid = document.getElementById('omniCamVideo');
    if (!cv) return;
    try {
      let dataUrl = '';
      if (vid && vid.style.display !== 'none' && vid.readyState >= 2) {
        const comp = document.createElement('canvas');
        comp.width = cv.width || 640;
        comp.height = cv.height || 360;
        const cctx = comp.getContext('2d');
        cctx.drawImage(vid, 0, 0, comp.width, comp.height);
        cctx.drawImage(cv, 0, 0, comp.width, comp.height);
        dataUrl = comp.toDataURL('image/png');
      } else if (img && img.style.display !== 'none' && img.naturalWidth > 0) {
        const comp = document.createElement('canvas');
        comp.width = cv.width || 640;
        comp.height = cv.height || 360;
        const cctx = comp.getContext('2d');
        cctx.drawImage(img, 0, 0, comp.width, comp.height);
        cctx.drawImage(cv, 0, 0, comp.width, comp.height);
        dataUrl = comp.toDataURL('image/png');
      } else {
        dataUrl = cv.toDataURL('image/png');
      }
      const a = document.createElement('a');
      a.href = dataUrl;
      a.download = `USV_AI_VISION_${Date.now()}.png`;
      a.click();
    } catch (_) {
      notifyToast('Không thể chụp PNG từ luồng cross-origin trực tiếp (hãy dùng Proxy)', 'warn');
    }
  }

  function ensureModalInjected() {
    if (document.getElementById('omniVisionModal')) return;
    const html = `
<div id="omniVisionModal" style="display:none;position:fixed;inset:0;z-index:9999;background:rgba(2,6,23,0.88);backdrop-filter:blur(8px);padding:12px;overflow-y:auto;font-family:ui-monospace,SFMono-Regular,Menlo,monospace;font-size:12px;color:#e2e8f0">
  <style>#omniVisionModal .hidden{display:none!important}</style>
  <div style="max-width:860px;margin:12px auto;background:#0b1222;border:1px solid #0284c7;border-radius:14px;padding:16px;box-shadow:0 20px 60px rgba(0,0,0,0.75)">
    <div style="display:flex;justify-content:space-between;align-items:center;border-bottom:1px solid #1e293b;padding-bottom:10px;margin-bottom:10px;gap:8px;flex-wrap:wrap">
      <div>
        <div style="font-size:15px;font-weight:700;color:#38bdf8">📷 ESP32-CAM &amp; AI VISION ĐA MÔI TRƯỜNG (VIDEO 30FPS · BỜ · BIỂN · DƯỚI NƯỚC)</div>
        <div style="font-size:11px;color:#94a3b8">Video MJPEG Zero-Copy + COCO-SSD 80 lớp + Phân vùng 4 miền + Khử mờ dưới nước + Dự phóng GPS</div>
      </div>
      <button type="button" id="omniBtnClose" style="background:#ef4444;color:#fff;border:none;border-radius:8px;padding:6px 12px;font-weight:700;cursor:pointer">✕ ĐÓNG</button>
    </div>

    <div style="display:flex;gap:6px;flex-wrap:wrap;margin-bottom:8px">
      <input id="omniCamUrlInp" type="url" placeholder="http://192.168.4.20:81/stream" style="flex:1;min-width:210px;padding:8px 10px;border-radius:8px;border:1px solid #334155;background:#020617;color:#7dd3fc">
      <button type="button" id="omniBtnSaveUrl" style="background:#059669;color:#fff;border:none;border-radius:8px;padding:8px 12px;font-weight:700;cursor:pointer">Lưu &amp; Xem ESP32-CAM</button>
      <button type="button" id="omniBtnWebcam" style="background:#4f46e5;color:#fff;border:none;border-radius:8px;padding:8px 12px;font-weight:700;cursor:pointer">📹 Cam Laptop/USB</button>
      <button type="button" id="omniBtnSim" style="background:#d97706;color:#fff;border:none;border-radius:8px;padding:8px 12px;font-weight:700;cursor:pointer">🧪 Mô Phỏng AI</button>
    </div>

    <div style="display:flex;gap:8px;flex-wrap:wrap;align-items:center;justify-content:space-between;background:#0f172a;border:1px solid #1e293b;border-radius:10px;padding:8px 10px;margin-bottom:8px;font-size:11px">
      <div style="display:flex;gap:8px;flex-wrap:wrap;align-items:center">
        <select id="omniDomainSel" style="padding:4px 8px;border-radius:6px;background:#020617;color:#38bdf8;border:1px solid #334155">
          <option value="auto">🔄 Miền: Tự động (Bờ/Biển/Dưới nước)</option>
          <option value="surface_shore">🏖️ Trên Bờ &amp; Mặt Biển</option>
          <option value="underwater">🤿 Dưới Đáy Biển / Ngầm</option>
        </select>
        <select id="omniSimSceneSel" style="padding:4px 8px;border-radius:6px;background:#020617;color:#fbbf24;border:1px solid #334155">
          <option value="shore_sea">🌊 Cảnh 1: Mặt Biển &amp; Bờ (Tàu, Người, Rác)</option>
          <option value="sar_flood">🚨 Cảnh 2: Cứu Hộ Nạn Nhân (Áo phao SOS)</option>
          <option value="underwater">🤿 Cảnh 3: Dưới Đáy Biển (Cá, San hô, Cỏ biển, Rác)</option>
        </select>
        <label style="cursor:pointer"><input id="omniChkAi" type="checkbox" checked> AI Quét</label>
        <label style="cursor:pointer;color:#34d399"><input id="omniChkDehaze" type="checkbox" checked> Khử mờ dưới biển</label>
        <label style="cursor:pointer"><input id="omniChkSnap" type="checkbox"> Snapshot</label>
        <label style="cursor:pointer;color:#fb7185"><input id="omniChkAutoSar" type="checkbox"> Tự Bung Phao</label>
      </div>
      <span id="omniCocoBadge" style="color:#94a3b8">COCO-SSD + Hybrid CV</span>
    </div>

    <div style="position:relative;border-radius:12px;overflow:hidden;background:#020617;border:1px solid #1e293b;height:330px;display:flex;align-items:center;justify-content:center;margin-bottom:8px">
      <img id="omniCamRawImg" alt="ESP32-CAM Live" class="hidden" style="display:none;width:100%;height:100%;object-fit:contain;z-index:1">
      <video id="omniCamVideo" autoplay playsinline muted class="hidden" style="display:none;width:100%;height:100%;object-fit:contain;z-index:1"></video>
      <canvas id="omniVisionCanvas" width="640" height="360" style="position:absolute;inset:0;width:100%;height:100%;object-fit:contain;pointer-events:none;z-index:2;background:transparent"></canvas>
      <div id="omniAuthOverlay" style="display:none;position:absolute;inset:0;z-index:4;background:rgba(2,6,23,0.92);flex-direction:column;align-items:center;justify-content:center;gap:12px;padding:18px;text-align:center">
        <div id="omniAuthOverlayTitle" style="font-size:13px;font-weight:700;color:#fbbf24">🔒 HỖ TRỢ KẾT NỐI CAMERA &amp; GCS</div>
        <div id="omniAuthOverlayMsg" style="font-size:11px;color:#cbd5e1;max-width:460px;line-height:1.5">Cần xác thực Token GCS hoặc chọn nguồn Camera khác.</div>
        <div style="display:flex;gap:8px;flex-wrap:wrap;justify-content:center">
          <button type="button" id="omniBtnAuthRetry" style="background:#059669;color:#fff;border:none;border-radius:8px;padding:8px 12px;font-weight:700;cursor:pointer">🔄 Thử lại ESP32-CAM</button>
          <button type="button" id="omniBtnAuthWebcam" style="background:#4f46e5;color:#fff;border:none;border-radius:8px;padding:8px 12px;font-weight:700;cursor:pointer">📹 Cam Laptop/USB</button>
          <button type="button" id="omniBtnLoginToken" style="background:#0284c7;color:#fff;border:none;border-radius:8px;padding:8px 14px;font-weight:700;cursor:pointer">🔑 Đăng nhập Token GCS</button>
          <button type="button" id="omniBtnAuthFallbackSim" style="background:#334155;color:#fff;border:none;border-radius:8px;padding:8px 12px;font-weight:700;cursor:pointer">🧪 Xem Mô Phỏng AI</button>
        </div>
      </div>
    </div>

    <div style="display:grid;grid-template-columns:repeat(4,1fr);gap:6px;margin-bottom:8px;text-align:center">
      <div style="background:#0f172a;border:1px solid #1e293b;border-radius:8px;padding:6px"><div style="font-size:10px;color:#94a3b8">🏖️ TRÊN BỜ</div><b id="omniZoneShore" style="color:#a3e635;font-size:14px">0%</b></div>
      <div style="background:#0f172a;border:1px solid #1e293b;border-radius:8px;padding:6px"><div style="font-size:10px;color:#94a3b8">🌊 BIỂN / MẶT NƯỚC</div><b id="omniZoneWater" style="color:#38bdf8;font-size:14px">0%</b></div>
      <div style="background:#0f172a;border:1px solid #1e293b;border-radius:8px;padding:6px"><div style="font-size:10px;color:#94a3b8">🤿 DƯỚI BIỂN</div><b id="omniZoneUnder" style="color:#2dd4bf;font-size:14px">0%</b></div>
      <div style="background:#0f172a;border:1px solid #1e293b;border-radius:8px;padding:6px"><div style="font-size:10px;color:#94a3b8">☁️ BẦU TRỜI</div><b id="omniZoneSky" style="color:#cbd5e1;font-size:14px">0%</b></div>
    </div>

    <div style="display:flex;justify-content:space-between;align-items:center;gap:8px;flex-wrap:wrap;margin-bottom:8px">
      <span id="omniAiSummaryBadge" style="padding:4px 10px;border-radius:8px;border:1px solid #334155;background:#0f172a;color:#e2e8f0;font-weight:700">SẴN SÀNG QUÉT</span>
      <span id="omniSeaState" style="color:#38bdf8;font-size:11px">--</span>
      <span id="omniCamStatus" style="color:#94a3b8;font-size:11px">--</span>
    </div>

    <div id="omniDetectionsList" style="max-height:115px;overflow-y:auto;background:#020617;border:1px solid #1e293b;border-radius:8px;padding:6px;margin-bottom:8px"></div>

    <div style="display:flex;gap:6px;flex-wrap:wrap;justify-content:space-between">
      <div style="display:flex;gap:6px;flex-wrap:wrap">
        <button type="button" id="omniBtnFast30" style="background:#10b981;color:#022c22;border:none;border-radius:8px;padding:6px 10px;font-weight:700;cursor:pointer">⚡ 30FPS</button>
        <button type="button" id="omniBtnMid25" style="background:#0284c7;color:#fff;border:none;border-radius:8px;padding:6px 10px;font-weight:700;cursor:pointer">🎬 25FPS HD</button>
        <button type="button" id="omniBtnVgaHq" style="background:#334155;color:#fff;border:none;border-radius:8px;padding:6px 10px;font-weight:700;cursor:pointer">🔍 VGA Nét</button>
        <button type="button" id="omniBtnFlash" style="background:#334155;color:#fde047;border:none;border-radius:8px;padding:6px 10px;font-weight:700;cursor:pointer">💡 Đèn Flash CAM</button>
        <button type="button" id="omniBtnUwPreset" style="background:#0e7490;color:#fff;border:none;border-radius:8px;padding:6px 10px;font-weight:700;cursor:pointer">🤿 Preset Dưới Nước</button>
        <button type="button" id="omniBtnPng" style="background:#1e293b;color:#38bdf8;border:1px solid #0284c7;border-radius:8px;padding:6px 10px;font-weight:700;cursor:pointer">📥 Chụp PNG</button>
      </div>
      <button type="button" id="omniBtnSarDrop" style="background:#dc2626;color:#fff;border:none;border-radius:8px;padding:6px 14px;font-weight:700;cursor:pointer">🚨 CỨU HỘ SOS + BUNG PHAO CO2</button>
    </div>
  </div>
</div>`;
    document.body.insertAdjacentHTML('beforeend', html);

    document.getElementById('omniBtnClose').onclick = closeModal;
    document.getElementById('omniBtnAuthRetry').onclick = () => {
      hideAuthBanner();
      if (state.camUrl) applyEsp32CamUrl(state.camUrl);
    };
    document.getElementById('omniBtnAuthWebcam').onclick = () => {
      if (state.sourceMode === 'webcam') state.sourceMode = 'idle';
      toggleWebcam();
    };
    document.getElementById('omniBtnLoginToken').onclick = async () => {
      if (!global.UsvCore) return;
      const tok = global.UsvCore.promptGcsToken('Nhập mã X-GCS-Token (xem trong gcs_local_config.json hoặc cửa sổ chạy gcs_web_server.py):');
      if (!tok) return;
      const ok = await global.UsvCore.loginGcsSession(tok);
      if (ok) {
        hideAuthBanner();
        notifyToast('Đăng nhập phiên GCS thành công!', 'success');
        if (state.modalOpen && state.camUrl) applyEsp32CamUrl(state.camUrl);
      } else {
        notifyToast('Mã Token GCS không đúng hoặc mất kết nối!', 'error');
      }
    };
    document.getElementById('omniBtnAuthFallbackSim').onclick = () => {
      hideAuthBanner();
      toggleSimulation(true);
    };
    document.getElementById('omniBtnSaveUrl').onclick = async () => {
      const url = (document.getElementById('omniCamUrlInp').value || '').trim();
      state.camUrl = url;
      safeSetStorage('usv_cam_url', url);
      if (isLocalGcsHost()) {
        fetchWithTimeout('/api/cam_config', {
          method: 'POST',
          credentials: 'same-origin',
          headers: buildAuthHeaders({ 'Content-Type': 'application/json' }),
          body: JSON.stringify({ stream_url: url, snapshot_url: deriveSnapshotUrl(url), mode: state.domainMode })
        }, 3500).catch(() => {});
      }
      await applyEsp32CamUrl(url);
      notifyToast(url ? 'Đã lưu URL ESP32-CAM' : 'Đã xóa URL Camera', 'success');
    };
    document.getElementById('omniBtnWebcam').onclick = () => toggleWebcam(false);
    document.getElementById('omniBtnSim').onclick = () => toggleSimulation(false);
    document.getElementById('omniBtnPng').onclick = downloadCapturePng;
    document.getElementById('omniBtnSarDrop').onclick = () => triggerSarVictimNow(false);

    const domainSel = document.getElementById('omniDomainSel');
    domainSel.value = state.domainMode;
    domainSel.onchange = () => {
      state.domainMode = domainSel.value;
      safeSetStorage('usv_vision_domain', state.domainMode);
    };

    const sceneSel = document.getElementById('omniSimSceneSel');
    sceneSel.value = state.simScene;
    sceneSel.onchange = () => {
      state.simScene = sceneSel.value;
      if (state.simScene === 'underwater') {
        state.domainMode = 'underwater';
        domainSel.value = 'underwater';
      } else {
        state.domainMode = 'auto';
        domainSel.value = 'auto';
      }
      if (state.sourceMode !== 'sim') toggleSimulation(true);
    };

    const chkAi = document.getElementById('omniChkAi');
    chkAi.onchange = () => { state.aiEnabled = chkAi.checked; };
    const chkDehaze = document.getElementById('omniChkDehaze');
    chkDehaze.onchange = () => { state.dehazeEnabled = chkDehaze.checked; };
    const chkSnap = document.getElementById('omniChkSnap');
    chkSnap.checked = state.snapshotPoll;
    chkSnap.onchange = () => {
      state.snapshotPoll = chkSnap.checked;
      safeSetStorage('usv_cam_snap', state.snapshotPoll ? '1' : '0');
      if (state.sourceMode === 'esp32') applyEsp32CamUrl(state.camUrl);
    };
    const chkAutoSar = document.getElementById('omniChkAutoSar');
    chkAutoSar.onchange = () => { state.autoDropSar = chkAutoSar.checked; };

    document.getElementById('omniBtnFast30').onclick = () => sendCamHardwareCtrl('speed_preset', 0);
    document.getElementById('omniBtnMid25').onclick  = () => sendCamHardwareCtrl('speed_preset', 1);
    document.getElementById('omniBtnVgaHq').onclick  = () => sendCamHardwareCtrl('speed_preset', 2);
    document.getElementById('omniBtnFlash').onclick = () => {
      state.flashLedOn = !state.flashLedOn;
      sendCamHardwareCtrl('led', state.flashLedOn ? 140 : 0);
    };
    let uwPresetOn = false;
    document.getElementById('omniBtnUwPreset').onclick = () => {
      uwPresetOn = !uwPresetOn;
      state.domainMode = uwPresetOn ? 'underwater' : 'auto';
      domainSel.value = state.domainMode;
      sendCamHardwareCtrl('underwater', uwPresetOn ? 1 : 0);
    };
  }

  async function openModal() {
    ensureModalInjected();
    state.modalOpen = true;
    document.getElementById('omniVisionModal').style.display = 'block';
    if (isLocalGcsHost()) {
      try {
        const res = await fetchWithTimeout('/api/cam_config', { credentials: 'same-origin', headers: buildAuthHeaders() }, 3500);
        if (!state.modalOpen) return;
        if (res.ok) {
          const j = await res.json();
          if (!state.modalOpen) return;
          const srvUrl = (j && j.config && (j.config.stream_url || j.config.snapshot_url)) || (j && j.url) || '';
          if (srvUrl) {
            state.camUrl = String(srvUrl);
            safeSetStorage('usv_cam_url', state.camUrl);
          }
        }
      } catch (_) {}
    }
    if (!state.modalOpen) return;
    const inp = document.getElementById('omniCamUrlInp');
    if (inp) inp.value = state.camUrl;
    if (state.camUrl && state.sourceMode === 'idle') {
      await applyEsp32CamUrl(state.camUrl);
    } else if (state.sourceMode === 'idle') {
      toggleSimulation(true);
    }
  }

  function closeModal() {
    state.modalOpen = false;
    stopAllStreams();
    state.sourceMode = 'idle';
    const img = document.getElementById('omniCamRawImg');
    if (img) img.removeAttribute('src');
    const modal = document.getElementById('omniVisionModal');
    if (modal) modal.style.display = 'none';
  }

  function configure(opts = {}) {
    if (typeof opts.getTelemetry === 'function') state.callbacks.getTelemetry = opts.getTelemetry;
    if (typeof opts.onVisionUpdate === 'function') state.callbacks.onVisionUpdate = opts.onVisionUpdate;
    if (typeof opts.onToast === 'function') state.callbacks.onToast = opts.onToast;
    state.initialized = true;
  }

  // ---- Tự động chụp ảnh khi phát hiện vật cản bất thường (< 60cm) ----
  let lastObstacleSnapMs = 0;
  async function notifyObstacleEvent(distCm, headingDeg) {
    const now = Date.now();
    if (now - lastObstacleSnapMs < 10000) return null;
    lastObstacleSnapMs = now;
    try {
      const snapUrl = state.camUrl ? deriveSnapshotUrl(state.camUrl) : '';
      const fetchUrl = isLocalGcsHost()
        ? '/api/cam_proxy'
        : (snapUrl ? `${snapUrl}${snapUrl.includes('?') ? '&' : '?'}t=${now}` : '');
      if (fetchUrl) {
        const res = await fetchWithTimeout(fetchUrl, { credentials: 'same-origin', headers: buildAuthHeaders() }, 3500);
        if (res.ok) {
          const blob = await res.blob();
          if (state.lastObstacleSnap && state.lastObstacleSnap.url) {
            try { URL.revokeObjectURL(state.lastObstacleSnap.url); } catch (_) {}
          }
          const objUrl = URL.createObjectURL(blob);
          state.lastObstacleSnap = { url: objUrl, distCm, headingDeg, ts: now };
          notifyToast(`📸 Đã chụp ảnh ESP32-CAM vật cản (${Math.round(distCm || 0)}cm @ ${Math.round(headingDeg || 0)}°)`, 'warning');
          return state.lastObstacleSnap;
        }
      }
    } catch (_) {}
    notifyToast(`🚧 Cảnh báo vật cản gần ${Math.round(distCm || 0)}cm — mở Cam AI để quan sát`, 'warning');
    return null;
  }

  // ---- Chia lưới khảo sát Lawnmower Zig-Zag chuẩn KHKT quanh vùng nước ----
  function generateLawnmowerGrid(centerLat, centerLng, widthM = 40, heightM = 40, spacingM = 10) {
    const lat0 = Number(centerLat) || 21.05482;
    const lng0 = Number(centerLng) || 105.82145;
    const w = Math.max(10, Math.min(300, Number(widthM) || 40));
    const h = Math.max(10, Math.min(300, Number(heightM) || 40));
    const sp = Math.max(4, Math.min(80, Number(spacingM) || 10));
    const mPerDegLat = 111320.0;
    const mPerDegLng = 111320.0 * Math.max(0.2, Math.cos((lat0 * Math.PI) / 180));
    const lanes = Math.max(2, Math.min(14, Math.floor(h / sp) + 1));
    const wps = [];
    for (let i = 0; i < lanes; i++) {
      const dy = -h / 2 + (i * h) / Math.max(1, lanes - 1);
      const dxA = (i % 2 === 0) ? -w / 2 : w / 2;
      const dxB = -dxA;
      wps.push({
        lat: +(lat0 + dy / mPerDegLat).toFixed(6),
        lng: +(lng0 + dxA / mPerDegLng).toFixed(6)
      });
      wps.push({
        lat: +(lat0 + dy / mPerDegLat).toFixed(6),
        lng: +(lng0 + dxB / mPerDegLng).toFixed(6)
      });
      if (wps.length >= 28) break;
    }
    return wps;
  }

  async function sendGridWaypointsToBuoy(wps) {
    if (!Array.isArray(wps) || wps.length === 0) return false;
    if (!isLocalGcsHost()) {
      notifyToast('Chỉ gửi lưới trực tiếp qua Trạm Bờ GCS Web Server (localhost:8080 hoặc 192.168.4.1)', 'warning');
      return false;
    }
    try {
      const res = await fetchWithTimeout('/api/survey_grid', {
        method: 'POST',
        credentials: 'same-origin',
        headers: buildAuthHeaders({ 'Content-Type': 'application/json' }),
        body: JSON.stringify({ waypoints: wps, start: true })
      }, 3500);
      const ct = (res.headers.get('content-type') || '').toLowerCase();
      if (res.ok && !ct.includes('text/html')) {
        const data = ct.includes('application/json') ? await res.json().catch(() => null) : null;
        const sentCount = (data && Number.isFinite(Number(data.count))) ? Number(data.count) : wps.length;
        notifyToast(`🚀 Đã nạp lưới ${sentCount} điểm Zig-Zag & kích hoạt tự hành!`, 'success');
        return true;
      }
    } catch (_) {}
    notifyToast('Chỉ gửi lưới trực tiếp qua Trạm Bờ GCS Web Server (localhost:8080 hoặc 192.168.4.1)', 'warning');
    return false;
  }

  global.OmniVisionAI = {
    configure,
    openModal,
    closeModal,
    runOmniAnalysisOnCanvas,
    projectTargetGps,
    notifyObstacleEvent,
    generateLawnmowerGrid,
    sendGridWaypointsToBuoy,
    getLastSnapshot: () => state.lastObstacleSnap || null
  };
})(window);
