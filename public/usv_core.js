/* ============================================================================
 * USV AQUA-SENTINEL — SHARED FRONTEND CORE MODULE (window.UsvCore)
 * Single Source of Truth for Telemetry Normalization, Hydrology (QCVN 08:2023),
 * Battery SOC (1S-4S), Security/Auth Headers, and Safe Fetch/Command Dispatch.
 * ============================================================================ */
(function (global) {
  'use strict';

  const DEFAULT_HOME = Object.freeze({ lat: 21.05482, lng: 105.82145 });
  const GAS_DEFAULT_URL = (typeof localStorage !== 'undefined' && localStorage.getItem('usv_gas_url')) || '';
  const SHEETS_EDIT_URL = 'https://docs.google.com/spreadsheets/d/188ibulljtyfxsrM7BwbESRmD0rsrUSVqY60F3cL4FII/edit';
  const FIREBASE_RTDB_URLS = Object.freeze([
    'https://usv-aqua-sentinel-default-rtdb.asia-southeast1.firebasedatabase.app',
    'https://usv-aqua-sentinel-default-rtdb.firebaseio.com'
  ]);
  const RTDB_URL_STORAGE_KEY = 'usv_rtdb_url';

  function escapeHtml(str) {
    return String(str == null ? '' : str)
      .replace(/&/g, '&amp;')
      .replace(/</g, '&lt;')
      .replace(/>/g, '&gt;')
      .replace(/"/g, '&quot;')
      .replace(/'/g, '&#39;');
  }

  function finiteOrNull(val, min, max) {
    if (val === undefined || val === null || (typeof val === 'string' && val.trim() === '')) {
      return null;
    }
    const n = Number(val);
    if (!Number.isFinite(n)) return null;
    if (typeof min === 'number' && n < min) return null;
    if (typeof max === 'number' && n > max) return null;
    return n;
  }

  function calcBatteryCellCount(v) {
    const volt = finiteOrNull(v);
    if (volt === null || volt <= 0.1) return 3;
    if (volt <= 4.55) return 1;
    if (volt <= 8.65) return 2;
    if (volt <= 12.95) return 3;
    return 4;
  }

  function calcDistanceMeters(lat1, lon1, lat2, lon2) {
    const la1 = Number(lat1), lo1 = Number(lon1), la2 = Number(lat2), lo2 = Number(lon2);
    if (!Number.isFinite(la1) || !Number.isFinite(lo1) || !Number.isFinite(la2) || !Number.isFinite(lo2)) return 0;
    const R = 6371000;
    const dLat = (la2 - la1) * Math.PI / 180;
    const dLon = (lo2 - lo1) * Math.PI / 180;
    const a = Math.sin(dLat / 2) * Math.sin(dLat / 2) +
              Math.cos(la1 * Math.PI / 180) * Math.cos(la2 * Math.PI / 180) *
              Math.sin(dLon / 2) * Math.sin(dLon / 2);
    const c = 2 * Math.atan2(Math.sqrt(a), Math.sqrt(1 - a));
    return Math.round(R * c);
  }

  function getCompassDirection(deg) {
    const dirs = ['Bắc (N)', 'Đông Bắc (NE)', 'Đông (E)', 'Đông Nam (SE)', 'Nam (S)', 'Tây Nam (SW)', 'Tây (W)', 'Tây Bắc (NW)'];
    const normDeg = (((Number(deg) || 0) % 360) + 360) % 360;
    return dirs[Math.round(normDeg / 45) % 8];
  }

  function parseCloudTimestamp(rawTs) {
    if (rawTs === undefined || rawTs === null) return null;
    if (rawTs instanceof Date) {
      const ms = rawTs.getTime();
      return Number.isFinite(ms) ? ms : null;
    }
    if (typeof rawTs === 'number') {
      if (!Number.isFinite(rawTs) || rawTs <= 0) return null;
      return rawTs < 1e12 ? rawTs * 1000 : rawTs;
    }
    const s = String(rawTs).trim();
    if (!s) return null;
    if (/^\d+(\.\d+)?$/.test(s)) {
      const num = Number(s);
      if (!Number.isFinite(num) || num <= 0) return null;
      return num < 1e12 ? num * 1000 : num;
    }
    // Vietnamese dd/MM/yyyy HH:mm[:ss] (+07:00)
    const vnMatch = s.match(/^(\d{1,2})\/(\d{1,2})\/(\d{4})(?:[,\sT]+(\d{1,2}):(\d{2})(?::(\d{2}))?)?/);
    if (vnMatch) {
      const dd = vnMatch[1].padStart(2, '0');
      const mm = vnMatch[2].padStart(2, '0');
      const yyyy = vnMatch[3];
      const hh = (vnMatch[4] || '00').padStart(2, '0');
      const mi = (vnMatch[5] || '00').padStart(2, '0');
      const ss = (vnMatch[6] || '00').padStart(2, '0');
      const parsed = Date.parse(`${yyyy}-${mm}-${dd}T${hh}:${mi}:${ss}+07:00`);
      return Number.isFinite(parsed) ? parsed : null;
    }
    // ISO-like without timezone: treat YYYY-MM-DD HH:mm:ss as +07:00
    const ymdNoTz = s.match(/^(\d{4}-\d{2}-\d{2})[\sT](\d{2}:\d{2}(?::\d{2})?(?:\.\d+)?)$/);
    if (ymdNoTz) {
      const parsed = Date.parse(`${ymdNoTz[1]}T${ymdNoTz[2]}+07:00`);
      if (Number.isFinite(parsed)) return parsed;
    }
    const isoParsed = Date.parse(s);
    return Number.isFinite(isoParsed) ? isoParsed : null;
  }

  function isFreshTimestamp(rawTs, maxAgeMs = 120000) {
    const ms = parseCloudTimestamp(rawTs);
    if (ms === null) return false;
    const age = Date.now() - ms;
    return age <= maxAgeMs && age >= -300000;
  }

  function calcBatterySoc(v, forcedCells = 3) {
    const volt = finiteOrNull(v);
    if (volt === null || volt < 1.0) return 0;
    const cells = (forcedCells && forcedCells >= 1 && forcedCells <= 4)
      ? forcedCells
      : calcBatteryCellCount(volt);
    const perCell = volt / cells;
    const curveV = [3.20, 3.45, 3.60, 3.70, 3.78, 3.88, 3.98, 4.08, 4.18];
    const curveP = [0, 10, 22, 38, 52, 67, 80, 91, 100];
    if (perCell <= curveV[0]) return 0;
    if (perCell >= curveV[curveV.length - 1]) return 100;
    for (let i = 1; i < curveV.length; i++) {
      if (perCell <= curveV[i]) {
        const k = (perCell - curveV[i - 1]) / (curveV[i] - curveV[i - 1]);
        return Math.round(curveP[i - 1] + k * (curveP[i] - curveP[i - 1]));
      }
    }
    return 100;
  }

  function calcHenryFreshwaterDoSat(tempC) {
    const tRaw = finiteOrNull(tempC);
    const t = Math.max(5.0, Math.min(45.0, (tRaw !== null && tRaw > 1.0) ? tRaw : 28.0));
    const sat = 14.652 - 0.41022 * t + 0.007991 * t * t - 0.000077774 * t * t * t;
    return +Math.max(2.0, Math.min(14.8, sat)).toFixed(2);
  }

  function estimateVirtualDo(temp, tds, ph, ntu) {
    const tVal = finiteOrNull(temp) ?? 0;
    const tdsVal = finiteOrNull(tds) ?? 0;
    const phVal = finiteOrNull(ph) ?? 0;
    const ntuVal = finiteOrNull(ntu) ?? 0;
    if (tVal <= 0.1 && phVal <= 0.1 && tdsVal <= 0.1 && ntuVal <= 0.1) return 0.0;
    const t = Math.max(5.0, Math.min(45.0, tVal > 1.0 ? tVal : 28.0));
    const p = phVal > 0.5 ? phVal : 7.0;
    let doSat = 14.652 - 0.41022 * t + 0.007991 * t * t - 0.000077774 * (t * t * t);
    const sPpt = Math.max(0.0, Math.min(40.0, tdsVal * 0.001));
    doSat -= sPpt * (0.0841 - 0.00256 * t + 0.0000374 * t * t);
    doSat = Math.max(2.0, Math.min(14.8, doSat));
    const turbPen = Math.max(0.0, Math.min(2.8, ntuVal * 0.0022));
    const phDev = Math.abs(p - 7.35);
    const phPen = phDev > 0.6 ? ((phDev - 0.6) * 0.42) : 0.0;
    return +Math.max(1.50, Math.min(14.00, doSat * 0.96 - turbPen - phPen)).toFixed(2);
  }

  function calcWqi(ph, doVal, tds, ntu, temp) {
    const phN = finiteOrNull(ph) ?? 0;
    const doN = finiteOrNull(doVal) ?? 0;
    const tdsN = finiteOrNull(tds) ?? 0;
    const ntuN = finiteOrNull(ntu) ?? 0;
    const tempN = finiteOrNull(temp) ?? 0;
    if (phN <= 0.1 && tdsN <= 0.1 && ntuN <= 0.1 && tempN <= 0.1) return 0;

    let wqiPh = 100.0;
    if (phN > 0.1) {
      if (phN < 5.5 || phN > 9.0) wqiPh = 10.0;
      else if (phN < 6.5) wqiPh = 50.0 + ((phN - 5.5) / 1.0) * 50.0;
      else if (phN > 8.5) wqiPh = 50.0 + ((9.0 - phN) / 0.5) * 50.0;
    }

    const doSat = calcHenryFreshwaterDoSat(tempN);
    const doPct = doN > 0.05 ? Math.round((doN / doSat) * 100.0) : 0;
    let wqiDo = 100.0;
    if (doN > 0.1) {
      if (doPct < 20) wqiDo = 10.0;
      else if (doPct < 50) wqiDo = 25.0 + (doPct - 20) * (25.0 / 30.0);
      else if (doPct < 75) wqiDo = 50.0 + (doPct - 50);
      else if (doPct < 88) wqiDo = 75.0 + (doPct - 75) * (25.0 / 13.0);
    }

    let wqiNtu = 100.0;
    if (ntuN > 0.1) {
      if (ntuN <= 5.0) wqiNtu = 100.0;
      else if (ntuN <= 25.0) wqiNtu = 100.0 - (ntuN - 5.0);
      else if (ntuN <= 75.0) wqiNtu = 80.0 - (ntuN - 25.0) * 0.6;
      else if (ntuN <= 200.0) wqiNtu = 50.0 - (ntuN - 75.0) * 0.2;
      else wqiNtu = 15.0;
    }

    let wqiTds = 100.0;
    if (tdsN > 0.1) {
      if (tdsN <= 300.0) wqiTds = 100.0;
      else if (tdsN <= 600.0) wqiTds = 100.0 - (tdsN - 300.0) * (20.0 / 300.0);
      else if (tdsN <= 1200.0) wqiTds = 80.0 - (tdsN - 600.0) * (35.0 / 600.0);
      else wqiTds = 30.0;
    }

    let total = 0.0, wSum = 0.0;
    if (phN > 0.1) { total += wqiPh * 0.25; wSum += 0.25; }
    if (doN > 0.1) { total += wqiDo * 0.30; wSum += 0.30; }
    if (ntuN > 0.1) { total += wqiNtu * 0.25; wSum += 0.25; }
    if (tdsN > 0.1) { total += wqiTds * 0.20; wSum += 0.20; }
    if (wSum <= 0.0) return 0;
    return Math.max(10, Math.min(100, Math.round(total / wSum)));
  }

  function calcQcvn08Grade(ph, doVal, ntu, tds) {
    const phN = finiteOrNull(ph) ?? 0;
    const doN = finiteOrNull(doVal) ?? 0;
    const ntuN = finiteOrNull(ntu) ?? 0;
    const tdsN = finiteOrNull(tds) ?? 0;
    if (phN <= 0.1 && tdsN <= 0.1 && ntuN <= 0.1 && doN <= 0.1) return '--';

    const order = { A: 1, B: 2, C: 3, D: 4 };
    let worst = 'A';
    const bump = (c) => { if (order[c] > order[worst]) worst = c; };

    if (phN > 0.1) {
      if (phN < 6.0 || phN > 8.5) bump('D');
      else if (phN < 6.5) bump('B');
    }
    if (doN > 0.1) {
      if (doN < 4.0) bump('D');
      else if (doN < 5.0) bump('C');
      else if (doN < 6.0) bump('B');
    }
    if (ntuN > 0.1) {
      if (ntuN > 100.0) bump('D');
      else if (ntuN > 50.0) bump('C');
      else if (ntuN > 20.0) bump('B');
    }
    if (tdsN > 0.1) {
      if (tdsN > 1200.0) bump('D');
      else if (tdsN > 750.0) bump('C');
      else if (tdsN > 450.0) bump('B');
    }
    return worst;
  }

  function getQcvnText(gradeOrPh, doVal, ntu, tds, adf = 0) {
    let grade = '--';
    if (typeof gradeOrPh === 'string') {
      grade = gradeOrPh.trim().toUpperCase();
    } else {
      const ph = finiteOrNull(gradeOrPh) ?? 0;
      const tdsN = finiteOrNull(tds) ?? 0;
      if ((finiteOrNull(adf) ?? 0) > 0) {
        return {
          grade: 'ERR',
          label: 'LỖI CẢM BIẾN (Bão hòa ADC)',
          shortLabel: 'LỖI ADC',
          advice: 'Kiểm tra kênh ADC ADS1115 trên phao USV.',
          color: '#ef4444',
          badgeClass: 'bg-red-500/25 text-red-300 border-red-500/60'
        };
      }
      if (ph > 0.1 && (ph < 1.0 || ph > 13.5 || (Math.abs(ph - 3.76) <= 0.03 && tdsN < 15))) {
        return {
          grade: 'ERR',
          label: 'LỖI ĐẦU DÒ pH',
          shortLabel: 'LỖI pH',
          advice: 'Đầu dò pH hở mạch hoặc bão hòa — kiểm tra kết nối GPIO.',
          color: '#f59e0b',
          badgeClass: 'bg-amber-500/25 text-amber-300 border-amber-500/60'
        };
      }
      grade = calcQcvn08Grade(ph, doVal, ntu, tdsN);
    }

    const map = {
      A: {
        grade: 'Mức A',
        rawGrade: 'A',
        label: 'MỨC A: TỐT (Sinh hoạt QCVN 08:2023)',
        shortLabel: 'SINH HOẠT TỐT',
        advice: 'QCVN 08:2023 Mức A — Dùng cho cấp nước sinh hoạt (pH 6.5-8.5, DO ≥ 6.0 mg/L).',
        color: '#06b6d4',
        badgeClass: 'bg-cyan-500/20 text-cyan-300 border-cyan-400/50'
      },
      B: {
        grade: 'Mức B',
        rawGrade: 'B',
        label: 'MỨC B: TRUNG BÌNH (Thủy sản / Nông nghiệp)',
        shortLabel: 'THỦY SẢN & NN',
        advice: 'QCVN 08:2023 Mức B — Bảo tồn thủy sinh & tưới tiêu (DO ≥ 5.0 mg/L).',
        color: '#22c55e',
        badgeClass: 'bg-emerald-500/20 text-emerald-300 border-emerald-400/50'
      },
      C: {
        grade: 'Mức C',
        rawGrade: 'C',
        label: 'MỨC C: XẤU (Giao thông thủy)',
        shortLabel: 'GIAO THÔNG THỦY',
        advice: 'QCVN 08:2023 Mức C — Giao thông thủy & tưới hạn chế (DO ≥ 4.0 mg/L).',
        color: '#eab308',
        badgeClass: 'bg-yellow-500/20 text-yellow-300 border-yellow-400/50'
      },
      D: {
        grade: 'Mức D',
        rawGrade: 'D',
        label: 'MỨC D: Ô NHIỄM NẶNG (Vượt chuẩn QCVN!)',
        shortLabel: 'Ô NHIỄM NẶNG',
        advice: 'CẢNH BÁO QCVN 08:2023 Mức D — Nước ô nhiễm nặng, cần xử lý khẩn cấp!',
        color: '#ef4444',
        badgeClass: 'bg-red-500/25 text-red-300 border-red-500/60'
      },
      '--': {
        grade: '--',
        rawGrade: '--',
        label: 'CHƯA ĐO',
        shortLabel: 'CHỜ DỮ LIỆU',
        advice: 'Đang chờ dữ liệu cảm biến hợp lệ từ phao quan trắc.',
        color: '#94a3b8',
        badgeClass: 'bg-slate-800/70 text-slate-300 border-slate-700'
      }
    };
    return map[grade] || map['--'];
  }

  function normalizePrfLayer(layer, defaultDepth) {
    if (!layer || typeof layer !== 'object') {
      return { v: false, depth: defaultDepth, ph: null, tds: null, ntu: null, temp: null, do: null, ec: null, wqi: null };
    }
    const ph = finiteOrNull(layer.ph);
    const tds = finiteOrNull(layer.tds);
    const ntu = finiteOrNull(layer.ntu);
    const temp = finiteOrNull(layer.t ?? layer.temp);
    const rawDo = finiteOrNull(layer.do ?? layer.do_mgl);
    const validFlag = layer.v !== undefined ? Boolean(layer.v) : ((ph !== null && ph > 0.1) || (temp !== null && temp > 0.1));
    if (!validFlag) {
      return { v: false, depth: defaultDepth, ph: null, tds: null, ntu: null, temp: null, do: null, ec: null, wqi: null };
    }
    const doVal = (rawDo !== null && rawDo > 0)
      ? +rawDo.toFixed(2)
      : (temp !== null && temp > 1.0)
        ? estimateVirtualDo(temp, tds ?? 0, ph ?? 0, ntu ?? 0)
        : null;
    const ecVal = finiteOrNull(layer.ec) ?? (tds !== null ? Math.round(tds * 2.0) : null);
    const wqiVal = finiteOrNull(layer.wqi) ?? calcWqi(ph ?? 0, doVal ?? 0, tds ?? 0, ntu ?? 0, temp ?? 0);
    return {
      v: true,
      depth: defaultDepth,
      ph: ph !== null ? +ph.toFixed(2) : null,
      tds: tds !== null ? Math.round(tds) : null,
      ntu: ntu !== null ? +ntu.toFixed(1) : null,
      temp: temp !== null ? +temp.toFixed(1) : null,
      do: doVal,
      ec: ecVal !== null ? Math.round(ecVal) : null,
      wqi: wqiVal || null
    };
  }

  function normalizeTelemetry(input) {
    if (!input || typeof input !== 'object') return null;

    // Handle Google Apps Script status response
    if (input.sheets && input.sheets.Telemetry_Realtime && Array.isArray(input.sheets.Telemetry_Realtime.last)) {
      const r = input.sheets.Telemetry_Realtime.last;
      if (r.length === 0) return null;
      const flags2 = finiteOrNull(r[22]) ?? 0;
      const latest = (input.latestTelemetry && typeof input.latestTelemetry === 'object') ? input.latestTelemetry : {};
      const rawTs = r[0] || '';
      const fresh = isFreshTimestamp(rawTs, 120000);
      const flat = {
        ts: rawTs,
        online: fresh,
        stale: !fresh,
        port: '4G-CLOUD',
        src: String(latest.src || (r.length > 26 ? r[26] : '') || '').trim(),
        seq: finiteOrNull(r[1]),
        ph: finiteOrNull(r[2]),
        do: finiteOrNull(r[3]),
        tds: finiteOrNull(r[4]),
        ec: finiteOrNull(r[5]),
        ntu: finiteOrNull(r[6]),
        temp: finiteOrNull(r[7]),
        dep: finiteOrNull(r[8]),
        watt: finiteOrNull(r[9]),
        amp: finiteOrNull(r[10]),
        bat: finiteOrNull(r[11]),
        roll: finiteOrNull(r[12]),
        pitch: finiteOrNull(r[13]),
        hdg: finiteOrNull(r[14]),
        lat: finiteOrNull(r[15]),
        lng: finiteOrNull(r[16]),
        sats: finiteOrNull(r[17]),
        spd: finiteOrNull(r[18]),
        alt: finiteOrNull(r[19]),
        homed: finiteOrNull(r[20]),
        tgthdg: finiteOrNull(r[21]),
        flags2: flags2,
        rssi: finiteOrNull(r[23]),
        wqi: finiteOrNull(r[25]),
        ct1: (flags2 & 0x0020) ? 1 : 0,
        hwm: finiteOrNull(latest.hwm) ?? 0,
        s3_bflags: finiteOrNull(latest.s3_bflags ?? latest.bflags) ?? 0,
        dist_f: finiteOrNull(latest.dist_f ?? latest.dist ?? latest.distf) ?? 0,
        dht_ok: latest.dht_ok,
        air_temp: latest.air_temp,
        air_hum: latest.air_hum,
        dew_point: latest.dew_point,
        hull_cond_warn: latest.hull_cond_warn,
        hcsr04_ok: latest.hcsr04_ok,
        hcsr04_cm: latest.hcsr04_cm,
        rear_obs_stop: latest.rear_obs_stop,
        ads1115: latest.ads1115,
        ads_mv: latest.ads_mv,
        lidar_ok: latest.lidar_ok,
        lidar_cm: latest.lidar_cm,
        lidar_hz: latest.lidar_hz,
        lidar_pwm: latest.lidar_pwm,
        sonar_ok: latest.sonar_ok,
        sonar_f_cm: latest.sonar_f_cm,
        dist_src: latest.dist_src,
        cam_online: latest.cam_online,
        cam_ai: latest.cam_ai,
        nodes: latest.nodes,
        thermal_obj_c: latest.thermal_obj_c,
        thermal_amb_c: latest.thermal_amb_c,
        thermal_max_c: latest.thermal_max_c,
        thermal_delta_water_c: latest.thermal_delta_water_c ?? latest.thermal_dt_c,
        thermal_sensor: latest.thermal_sensor,
        has_thermal: latest.has_thermal,
        s3_temp: latest.s3_temp ?? latest.s3t,
        s3_heap: latest.s3_heap,
        gcs_temp: latest.gcs_temp ?? latest.gcst,
        gcs_heap: latest.gcs_heap
      };
      if (input.sheets.Profile_3Tang && Array.isArray(input.sheets.Profile_3Tang.last)) {
        const pr = input.sheets.Profile_3Tang.last;
        if (pr.length >= 16) {
          flat.prf = {
            s: { v: (finiteOrNull(pr[1]) ?? 0) > 0.1 || (finiteOrNull(pr[4]) ?? 0) > 0.1, ph: pr[1], tds: pr[2], ntu: pr[3], t: pr[4], do: pr[5] },
            m: { v: (finiteOrNull(pr[6]) ?? 0) > 0.1 || (finiteOrNull(pr[9]) ?? 0) > 0.1, ph: pr[6], tds: pr[7], ntu: pr[8], t: pr[9], do: pr[10] },
            b: { v: (finiteOrNull(pr[11]) ?? 0) > 0.1 || (finiteOrNull(pr[14]) ?? 0) > 0.1, ph: pr[11], tds: pr[12], ntu: pr[13], t: pr[14], do: pr[15] }
          };
        }
      }
      return normalizeTelemetry(flat);
    }

    const d = (input.data && typeof input.data === 'object' && !Array.isArray(input.data)) ? input.data : input;
    const flags2 = finiteOrNull(d.flags2) ?? 0;
    const alr = finiteOrNull(d.alr) ?? 0;
    const s3Bflags = finiteOrNull(d.s3_bflags ?? d.bflags) ?? 0;
    const distF = finiteOrNull(d.dist_f ?? d.dist ?? d.distf) ?? 0;
    const ct1 = (d.ct1 !== undefined || d.ct1_bottom !== undefined)
      ? (Number(d.ct1 ?? d.ct1_bottom) ? 1 : 0)
      : (((flags2 & 0x0020) || (alr & 0x10)) ? 1 : 0);

    const ph = finiteOrNull(d.ph);
    const tds = finiteOrNull(d.tds);
    const ntu = finiteOrNull(d.ntu);
    const temp = finiteOrNull(d.temp ?? d.water_temp);
    const rawDo = finiteOrNull(d.do ?? d.do_mgl);
    const doVal = (rawDo !== null && rawDo > 0)
      ? +rawDo.toFixed(2)
      : (temp !== null && temp > 1.0)
        ? estimateVirtualDo(temp, tds ?? 0, ph ?? 0, ntu ?? 0)
        : null;
    const ec = finiteOrNull(d.ec) ?? (tds !== null ? Math.round(tds * 2.0) : null);
    const bat = finiteOrNull(d.bat ?? d.batt_v);
    const batCells = calcBatteryCellCount(bat);
    const batPct = finiteOrNull(d.batpct ?? d.batt_pct) ?? (bat !== null ? calcBatterySoc(bat, batCells) : null);
    const amp = finiteOrNull(d.amp ?? d.load_a);
    const watt = finiteOrNull(d.watt ?? d.power_w) ?? ((bat !== null && amp !== null) ? +(bat * amp).toFixed(2) : null);
    const depth = finiteOrNull(d.dep ?? d.depth ?? d.winch_depth);
    const ct2 = (d.ct2 !== undefined || d.ct2_home !== undefined)
      ? (Number(d.ct2 ?? d.ct2_home) ? 1 : 0)
      : ((depth !== null && depth < 0.05) ? 1 : 0);
    const rawRssi = finiteOrNull(d.rssi);
    const rawCsq = finiteOrNull(d.csq);
    let rssiDbm = null, csq = null;
    if (rawRssi !== null && rawRssi < 0) {
      rssiDbm = Math.round(rawRssi);
    }
    if (rawCsq !== null && rawCsq > 0 && rawCsq <= 31) {
      csq = Math.round(rawCsq);
    } else if (rawRssi !== null && rawRssi > 0 && rawRssi <= 31) {
      csq = Math.round(rawRssi);
    }
    if (rssiDbm === null && csq !== null && csq > 0 && csq <= 31) {
      rssiDbm = -113 + 2 * csq;
    }

    const rawWqi = finiteOrNull(d.wqi);
    const computedWqi = (rawWqi !== null && rawWqi > 0)
      ? Math.round(rawWqi)
      : calcWqi(ph ?? 0, doVal ?? 0, tds ?? 0, ntu ?? 0, temp ?? 0);
    const wqi = computedWqi > 0 ? computedWqi : null;
    const qcvn = d.qcvn || calcQcvn08Grade(ph ?? 0, doVal ?? 0, ntu ?? 0, tds ?? 0);

    let prf = {
      s: normalizePrfLayer(null, 0.3),
      m: normalizePrfLayer(null, 1.0),
      b: normalizePrfLayer(null, 1.8)
    };
    if (Array.isArray(d.prf)) {
      prf = {
        s: normalizePrfLayer(d.prf[0], 0.3),
        m: normalizePrfLayer(d.prf[1], 1.0),
        b: normalizePrfLayer(d.prf[2], 1.8)
      };
    } else if (d.prf && typeof d.prf === 'object') {
      prf = {
        s: normalizePrfLayer(d.prf.s || d.prf.surface, 0.3),
        m: normalizePrfLayer(d.prf.m || d.prf.middle, 1.0),
        b: normalizePrfLayer(d.prf.b || d.prf.bottom, 1.8)
      };
    }

    const hdgRaw = finiteOrNull(d.hdg ?? d.heading);
    const hdg = hdgRaw !== null ? (((Math.round(hdgRaw) % 360) + 360) % 360) : null;
    const lat = finiteOrNull(d.lat);
    const lng = finiteOrNull(d.lng);

    const rawTs = d.ts || '';
    const hasParsedTs = parseCloudTimestamp(rawTs) !== null;
    const freshTs = hasParsedTs ? isFreshTimestamp(rawTs, 120000) : null;
    const online = d.online !== undefined ? Boolean(d.online) : (freshTs === true);
    const stale = d.stale !== undefined ? Boolean(d.stale) : (!online || freshTs === false);

    const s3Temp = finiteOrNull(d.s3_temp ?? d.s3t);
    const s3Heap = finiteOrNull(d.s3_heap);
    const gcsTemp = finiteOrNull(d.gcs_temp ?? d.gcst);
    const gcsHeap = finiteOrNull(d.gcs_heap);
    const thermalObjC = finiteOrNull(d.thermal_obj_c ?? d.obj_c);
    const thermalAmbC = finiteOrNull(d.thermal_amb_c ?? d.amb_c);
    const thermalMaxC = finiteOrNull(d.thermal_max_c ?? d.max_c);
    const rawThermalDelta = finiteOrNull(d.thermal_delta_water_c ?? d.thermal_dt_c ?? d.delta_water_c);
    const thermalDeltaWaterC = rawThermalDelta !== null
      ? +rawThermalDelta.toFixed(2)
      : ((thermalObjC !== null && temp !== null && temp > 0.1) ? +(thermalObjC - temp).toFixed(2) : null);
    const thermalSensor = (d.thermal_sensor != null && String(d.thermal_sensor).trim())
      ? String(d.thermal_sensor).trim()
      : null;

    const normNodeEntry = (rawNode, fallbackOnline, fallbackTier, fallbackRssi, fallbackTemp, fallbackHeap, fallbackFrames) => {
      const n = (rawNode && typeof rawNode === 'object' && !Array.isArray(rawNode)) ? rawNode : null;
      const isUp = n ? Boolean(n.online !== undefined ? n.online : (String(n.state || n.status || '').toUpperCase() === 'ONLINE')) : Boolean(fallbackOnline);
      const rawState = n && (n.state || n.status) ? String(n.state || n.status).toUpperCase() : (isUp ? 'ONLINE' : 'OFFLINE');
      const state = (rawState === 'ONLINE' || rawState === 'DEGRADED' || rawState === 'OFFLINE') ? rawState : (isUp ? 'ONLINE' : 'OFFLINE');
      return Object.assign({}, n || {}, {
        online: isUp,
        state: state,
        age_s: n ? finiteOrNull(n.age_s) : null,
        link_tier: (n && n.link_tier) ? String(n.link_tier) : (fallbackTier || null),
        rssi: n ? finiteOrNull(n.rssi) : finiteOrNull(fallbackRssi),
        frames: n ? finiteOrNull(n.frames ?? n.frames_rx) : finiteOrNull(fallbackFrames),
        temp_c: n ? finiteOrNull(n.temp_c ?? n.temp) : finiteOrNull(fallbackTemp),
        heap_b: n ? finiteOrNull(n.heap_b ?? n.heap) : finiteOrNull(fallbackHeap)
      });
    };

    const rawNodes = (d.nodes && typeof d.nodes === 'object' && !Array.isArray(d.nodes)) ? d.nodes : null;
    const nodes = {
      esp32_s3: normNodeEntry(rawNodes && (rawNodes.esp32_s3 || rawNodes.buoy || rawNodes.s3), online, d.link_tier || d.port || '4G/LORA', rssiDbm, s3Temp, s3Heap, finiteOrNull(d.seq)),
      esp32_gcs: normNodeEntry(rawNodes && (rawNodes.esp32_gcs || rawNodes.gcs), Boolean((gcsTemp !== null && gcsTemp > 0) || (gcsHeap !== null && gcsHeap > 0) || (d.port && String(d.port) !== '4G-CLOUD' && online)), d.port || 'LORA_GCS', rssiDbm, gcsTemp, gcsHeap, finiteOrNull(d.crc_ok)),
      esp32_cam: normNodeEntry(rawNodes && (rawNodes.esp32_cam || rawNodes.cam), Boolean(d.cam_online), 'WIFI_CAM', null, null, null, finiteOrNull(d.cam_frames_rx)),
      server: normNodeEntry(rawNodes && rawNodes.server, Boolean(d.sync_ts || online || d.port), 'GCS_HTTP', null, null, null, finiteOrNull(d.ingest_rx_count))
    };

    return {
      ts: rawTs,
      online: online,
      stale: stale,
      port: d.port || 'AUTO',
      src: String(d.src || '').trim(),
      ip: d.ip || '',
      seq: finiteOrNull(d.seq),
      ph: ph !== null ? +ph.toFixed(2) : null,
      do: doVal,
      tds: tds !== null ? Math.round(tds) : null,
      ec: ec !== null ? Math.round(ec) : null,
      ntu: ntu !== null ? +ntu.toFixed(1) : null,
      temp: temp !== null ? +temp.toFixed(1) : null,
      dep: depth !== null ? +depth.toFixed(2) : null,
      depth: depth !== null ? +depth.toFixed(2) : null,
      bat: bat !== null ? +bat.toFixed(2) : null,
      bat_cells: batCells,
      batpct: batPct !== null ? Math.round(batPct) : null,
      amp: amp !== null ? +amp.toFixed(2) : null,
      watt: watt !== null ? +watt.toFixed(2) : null,
      solv: finiteOrNull(d.solv),
      solw: finiteOrNull(d.solw),
      bstv: finiteOrNull(d.bstv),
      roll: finiteOrNull(d.roll),
      pitch: finiteOrNull(d.pitch),
      hdg: hdg,
      lat: lat !== null ? +lat.toFixed(6) : null,
      lng: lng !== null ? +lng.toFixed(6) : null,
      gps_fix: Boolean(d.gps_fix || (lat !== null && lng !== null && (Math.abs(lat) > 0.001 || Math.abs(lng) > 0.001))),
      sats: finiteOrNull(d.sats ?? d.gps_sats),
      spd: finiteOrNull(d.spd ?? d.speed),
      hdop: finiteOrNull(d.hdop),
      alt: finiteOrNull(d.alt),
      homed: finiteOrNull(d.homed),
      tgthdg: finiteOrNull(d.tgthdg),
      stage: finiteOrNull(d.stage),
      ct1: ct1,
      ct2: ct2,
      flags2: flags2,
      alr: alr,
      s3_bflags: s3Bflags,
      bflags: s3Bflags,
      dist_f: distF,
      distf: distF,
      dist_l: finiteOrNull(d.dist_l) ?? 0,
      dist_r: finiteOrNull(d.dist_r) ?? 0,
      hwm: finiteOrNull(d.hwm) ?? 0,
      adf: finiteOrNull(d.adf) ?? 0,
      s3t: s3Temp,
      s3_temp: s3Temp,
      s3_heap: s3Heap,
      gcst: gcsTemp,
      gcs_temp: gcsTemp,
      gcs_heap: gcsHeap,
      mtmp: finiteOrNull(d.mtmp),
      ph_mv: finiteOrNull(d.ph_mv),
      ph_slope_pct: finiteOrNull(d.ph_slope_pct),
      mah: finiteOrNull(d.mah),
      rmin: finiteOrNull(d.rmin),
      lora_prof: finiteOrNull(d.lora_prof),
      lora_ready: d.lora_ready !== undefined ? Boolean(d.lora_ready) : (rssiDbm !== null && rssiDbm < 0),
      link_tier: d.link_tier ? String(d.link_tier) : null,
      link_mode: d.link_mode ? String(d.link_mode) : null,
      crc_ok: finiteOrNull(d.crc_ok),
      crc_err: finiteOrNull(d.crc_err),
      pkt_drop: finiteOrNull(d.pkt_drop),
      pdr_pct: finiteOrNull(d.pdr_pct),
      mot_l: finiteOrNull(d.mot_l),
      mot_r: finiteOrNull(d.mot_r),
      rudder: finiteOrNull(d.rudder ?? d.rud),
      gear: finiteOrNull(d.gear),
      auto: Boolean(d.auto),
      rth: Boolean(d.rth),
      anchor: Boolean(d.anchor),
      obs_avoid: Boolean(d.obs_avoid),
      cam_flash: Boolean(d.cam_flash),
      geofence_violated: Boolean(d.geofence_violated),
      rssi: rssiDbm,
      csq: csq,
      snr: finiteOrNull(d.snr),
      wqi: wqi,
      vn_wqi: finiteOrNull(d.vn_wqi) ?? wqi,
      vn_wqi_grade: d.vn_wqi_grade ? String(d.vn_wqi_grade) : null,
      vn_wqi_color: d.vn_wqi_color ? String(d.vn_wqi_color) : null,
      quality_flag: d.quality_flag ? String(d.quality_flag) : null,
      qcvn: qcvn,
      qcvn_label: d.qcvn_label ? String(d.qcvn_label) : null,
      strat_risk: d.strat_risk ? String(d.strat_risk) : null,
      strat_delta_t: finiteOrNull(d.strat_delta_t),
      strat_delta_do: finiteOrNull(d.strat_delta_do),
      flood_level: d.flood_level ? String(d.flood_level) : null,
      flood_score: finiteOrNull(d.flood_score),
      prf: prf,
      dht_ok: Boolean(d.dht_ok),
      air_temp: finiteOrNull(d.air_temp),
      air_hum: finiteOrNull(d.air_hum),
      dew_point: finiteOrNull(d.dew_point),
      hull_cond_warn: Boolean(d.hull_cond_warn),
      hcsr04_ok: Boolean(d.hcsr04_ok),
      hcsr04_cm: finiteOrNull(d.hcsr04_cm),
      rear_obs_stop: Boolean(d.rear_obs_stop),
      ads1115: Boolean(d.ads1115),
      ads_mv: Array.isArray(d.ads_mv) ? d.ads_mv.map((v) => finiteOrNull(v)) : null,
      lidar_ok: Boolean(d.lidar_ok),
      lidar_cm: finiteOrNull(d.lidar_cm),
      lidar_hz: finiteOrNull(d.lidar_hz),
      lidar_pwm: finiteOrNull(d.lidar_pwm),
      sonar_ok: Boolean(d.sonar_ok),
      sonar_f_cm: finiteOrNull(d.sonar_f_cm),
      dist_src: (d.dist_src != null && String(d.dist_src).trim()) ? String(d.dist_src).trim() : null,
      has_thermal: Boolean(d.has_thermal || thermalObjC !== null || thermalMaxC !== null),
      thermal_obj_c: thermalObjC,
      thermal_amb_c: thermalAmbC,
      thermal_max_c: thermalMaxC,
      thermal_delta_water_c: thermalDeltaWaterC,
      thermal_sensor: thermalSensor,
      nodes: nodes,
      cam_online: Boolean(d.cam_online),
      cam_frames_rx: finiteOrNull(d.cam_frames_rx),
      cam_ai: (d.cam_ai && typeof d.cam_ai === 'object' && !Array.isArray(d.cam_ai)) ? d.cam_ai : null,
      is_demo: Boolean(d.is_demo),
      demo_scenario: d.demo_scenario ? String(d.demo_scenario) : 'off',
      demo_banner: d.demo_banner ? String(d.demo_banner) : ''
    };
  }

  const CLOUD_SERVER_STORAGE_KEY = 'usv_cloud_server';

  function sanitizeCloudServerBase(rawUrl) {
    const s = String(rawUrl == null ? '' : rawUrl).trim();
    if (!s || s.toLowerCase() === 'off' || s.toLowerCase() === 'clear') return '';
    try {
      const parsed = new URL(s);
      if (parsed.protocol !== 'http:' && parsed.protocol !== 'https:') return '';
      return parsed.origin + parsed.pathname.replace(/\/+$/, '');
    } catch (_) {
      return '';
    }
  }

  function setCloudServerBase(url) {
    const clean = sanitizeCloudServerBase(url);
    try {
      if (global.localStorage) {
        if (clean) global.localStorage.setItem(CLOUD_SERVER_STORAGE_KEY, clean);
        else global.localStorage.removeItem(CLOUD_SERVER_STORAGE_KEY);
      }
    } catch (_) {}
    return clean;
  }

  function getCloudServerBase() {
    try {
      if (global.location && global.location.search) {
        const usp = new URLSearchParams(global.location.search);
        if (usp.has('server')) {
          const qVal = usp.get('server') || '';
          const clean = sanitizeCloudServerBase(qVal);
          if (qVal.trim().toLowerCase() === 'off' || qVal.trim().toLowerCase() === 'clear') {
            return setCloudServerBase('');
          }
          if (clean) return setCloudServerBase(clean);
        }
      }
    } catch (_) {}
    try {
      const stored = global.localStorage ? global.localStorage.getItem(CLOUD_SERVER_STORAGE_KEY) : '';
      return sanitizeCloudServerBase(stored);
    } catch (_) {
      return '';
    }
  }

  function buildApiUrl(path) {
    const raw = String(path == null ? '' : path).trim();
    if (/^https?:\/\//i.test(raw)) return raw;
    const normPath = raw.startsWith('/') ? raw : ('/' + raw);
    const base = getCloudServerBase();
    return base ? (base + normPath) : normPath;
  }

  function sanitizeRtdbBase(url) {
    const raw = String(url == null ? '' : url).trim().replace(/\/+$/, '');
    if (!raw || !/^https:\/\/[a-zA-Z0-9.-]+(?:\.firebasedatabase\.app|\.firebaseio\.com)(?:\/.*)?$/i.test(raw)) {
      return '';
    }
    try {
      const u = new URL(raw);
      return u.origin;
    } catch (_) {
      return '';
    }
  }

  function setFirebaseRtdbBase(url) {
    const raw = String(url == null ? '' : url).trim().toLowerCase();
    if (raw === 'off' || raw === 'clear' || raw === '') {
      try { if (global.localStorage) global.localStorage.removeItem(RTDB_URL_STORAGE_KEY); } catch (_) {}
      return '';
    }
    const clean = sanitizeRtdbBase(url);
    try {
      if (global.localStorage && clean) global.localStorage.setItem(RTDB_URL_STORAGE_KEY, clean);
    } catch (_) {}
    return clean;
  }

  function getFirebaseRtdbBase() {
    try {
      if (global.location && global.location.search) {
        const usp = new URLSearchParams(global.location.search);
        if (usp.has('rtdb')) {
          const qVal = usp.get('rtdb') || '';
          if (qVal.trim().toLowerCase() === 'off' || qVal.trim().toLowerCase() === 'clear') {
            return setFirebaseRtdbBase('');
          }
          const clean = sanitizeRtdbBase(qVal);
          if (clean) return setFirebaseRtdbBase(clean);
        }
      }
    } catch (_) {}
    try {
      const stored = global.localStorage ? global.localStorage.getItem(RTDB_URL_STORAGE_KEY) : '';
      const cleanStored = sanitizeRtdbBase(stored);
      if (cleanStored) return cleanStored;
    } catch (_) {}
    return FIREBASE_RTDB_URLS[0];
  }

  function isFirebaseHosted() {
    try {
      const h = (global.location && global.location.hostname || '').toLowerCase();
      return h.endsWith('.web.app') || h.endsWith('.firebaseapp.com');
    } catch (_) {
      return false;
    }
  }

  function isLocalGcsHost() {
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

  function getGcsToken() {
    try {
      const sess = global.sessionStorage ? global.sessionStorage.getItem('gcs_token') : '';
      if (sess) return sess;
      const legacy = global.localStorage ? global.localStorage.getItem('gcs_token') : '';
      if (legacy) {
        if (global.sessionStorage) global.sessionStorage.setItem('gcs_token', legacy);
        global.localStorage.removeItem('gcs_token');
        return legacy;
      }
      return '';
    } catch (_) {
      return '';
    }
  }

  function setGcsToken(t) {
    try {
      const clean = String(t == null ? '' : t).trim();
      try {
        if (global.localStorage) global.localStorage.removeItem('gcs_token');
      } catch (_) {}
      if (global.sessionStorage) {
        if (clean) global.sessionStorage.setItem('gcs_token', clean);
        else global.sessionStorage.removeItem('gcs_token');
      }
      return clean;
    } catch (_) {
      return '';
    }
  }

  function promptGcsToken(msg) {
    try {
      const cur = getGcsToken();
      const entered = global.prompt(msg || 'Nhập mã xác thực quản trị GCS (X-GCS-Token):', cur);
      if (entered === null) return cur;
      return setGcsToken(entered);
    } catch (_) {
      return getGcsToken();
    }
  }

  async function loginGcsSession(token) {
    const cloudBase = getCloudServerBase();
    if (!isLocalGcsHost() && !cloudBase) return false;
    const clean = String(token != null ? token : getGcsToken() || '').trim();
    if (!clean) return false;
    try {
      const res = await fetch(buildApiUrl('/api/login'), {
        method: 'POST',
        credentials: cloudBase ? 'omit' : 'same-origin',
        headers: {
          'Content-Type': 'application/json',
          'X-Requested-With': 'USV-GCS'
        },
        body: JSON.stringify({ token: clean }),
        cache: 'no-store'
      });
      if (res.ok) {
        setGcsToken(clean);
        return true;
      }
    } catch (_) {}
    return false;
  }

  async function checkGcsAuthStatus() {
    const cloudBase = getCloudServerBase();
    if (!isLocalGcsHost() && !cloudBase) return false;
    try {
      const tok = getGcsToken();
      const hdrs = tok ? { 'X-GCS-Token': tok } : {};
      const res = await fetch(buildApiUrl('/api/auth_status'), {
        credentials: cloudBase ? 'omit' : 'same-origin',
        headers: hdrs,
        cache: 'no-store'
      });
      if (res.ok) {
        const data = await res.json();
        if (data && typeof data.authenticated === 'boolean') return data.authenticated;
        if (data && typeof data.authorized === 'boolean') return data.authorized;
        return Boolean(data && data.ok);
      }
      if (res.status === 404) {
        const cfgRes = await fetch(buildApiUrl('/api/config'), {
          credentials: cloudBase ? 'omit' : 'same-origin',
          headers: hdrs,
          cache: 'no-store'
        });
        if (cfgRes.ok) {
          const cfg = await cfgRes.json();
          return Boolean(cfg && cfg.authorized);
        }
      }
    } catch (_) {}
    return false;
  }

  async function safeFetchJson(url, opts = {}, timeoutMs = 4000) {
    const ctrl = new AbortController();
    const callerSignal = opts && opts.signal;
    const onCallerAbort = () => ctrl.abort();
    if (callerSignal) {
      if (callerSignal.aborted) ctrl.abort();
      else callerSignal.addEventListener('abort', onCallerAbort, { once: true });
    }
    const timer = setTimeout(() => ctrl.abort(), Math.max(300, Number(timeoutMs) || 4000));
    try {
      const fetchOpts = Object.assign({ cache: 'no-store' }, opts, { signal: ctrl.signal });
      const res = await fetch(url, fetchOpts);
      const ct = (res.headers.get('content-type') || '').toLowerCase();
      if (!res.ok) {
        const err = new Error(`HTTP ${res.status}`);
        err.status = res.status;
        throw err;
      }
      if (!ct.includes('application/json') && !ct.includes('text/json')) {
        throw new Error(`Unexpected content-type: ${ct || 'unknown'}`);
      }
      return await res.json();
    } finally {
      clearTimeout(timer);
      if (callerSignal) {
        try { callerSignal.removeEventListener('abort', onCallerAbort); } catch (_) {}
      }
    }
  }

  async function sendHardwareCmd(paramsOrPath, endpoints) {
    const raw = String(paramsOrPath || '').trim();
    if (!raw) return { ok: false, reason: 'empty', message: 'Lệnh rỗng' };

    const queryStr = raw.replace(/^\/api\/cmd\??/, '').replace(/^\?/, '');
    const payloadObj = {};
    try {
      const usp = new URLSearchParams(queryStr);
      for (const [k, v] of usp.entries()) {
        payloadObj[k] = v;
      }
    } catch (_) {}

    const cloudBase = getCloudServerBase();
    const defaultEps = cloudBase
      ? [buildApiUrl('/api/cmd'), '/api/cmd', 'http://localhost:8080/api/cmd', 'http://192.168.4.1/api/cmd']
      : ['/api/cmd', 'http://localhost:8080/api/cmd', 'http://192.168.4.1/api/cmd'];
    const list = Array.isArray(endpoints) && endpoints.length ? endpoints : defaultEps;
    const isHttps = global.location && global.location.protocol === 'https:';
    const localGcs = isLocalGcsHost();
    const hasServerBase = Boolean(cloudBase);
    const token = getGcsToken();

    let mixedBlocked = false;
    let lastStatus = 0;

    for (const ep of list) {
      if (!localGcs && ep.startsWith('/api/')) {
        continue;
      }
      if (isHttps && ((!localGcs && !/^https:\/\//i.test(ep) && /^http:\/\//i.test(ep)) || /^http:\/\/(localhost|127\.0\.0\.1|192\.168\.|10\.|172\.(1[6-9]|2\d|3[01])\.|[^/]+\.local)/i.test(ep))) {
        mixedBlocked = true;
        console.warn('[UsvCore] Bỏ qua endpoint HTTP nội bộ trên trang HTTPS (Mixed Content):', ep);
        continue;
      }

      const headers = {
        'Content-Type': 'application/json',
        'X-Requested-With': 'USV-GCS'
      };
      if (token) headers['X-GCS-Token'] = token;

      const targetUrl = (queryStr && !ep.includes('?')) ? `${ep}?${queryStr}` : ep;
      const ctrl = new AbortController();
      const timer = setTimeout(() => ctrl.abort(), 2200);
      try {
        const res = await fetch(targetUrl, {
          method: 'POST',
          credentials: (ep.startsWith('/') ? 'same-origin' : 'omit'),
          headers,
          body: JSON.stringify(payloadObj),
          signal: ctrl.signal,
          cache: 'no-store'
        });
        clearTimeout(timer);
        const ct = (res.headers.get('content-type') || '').toLowerCase();
        if (ct.includes('text/html')) {
          continue;
        }
        lastStatus = res.status;
        if (res.ok) {
          let payload = null;
          if (ct.includes('application/json')) {
            try { payload = await res.json(); } catch (_) {}
          }
          return { ok: true, endpoint: ep, status: res.status, data: payload };
        }
        if (res.status === 401 || res.status === 403) {
          return {
            ok: false,
            status: res.status,
            reason: 'unauthorized',
            message: 'Thiếu hoặc sai X-GCS-Token (hãy cấu hình mã quản trị GCS)'
          };
        }
      } catch (_) {
        clearTimeout(timer);
      }
    }

    if ((!localGcs && !hasServerBase) || mixedBlocked) {
      return {
        ok: false,
        reason: mixedBlocked ? 'mixed_content' : 'firebase_cloud_readonly',
        status: lastStatus,
        message: 'Trang HTTPS/Cloud không thể gửi lệnh trực tiếp tới IP nội bộ. Hãy mở Trạm Bờ GCS qua http://localhost:8080 hoặc http://192.168.4.1'
      };
    }

    return {
      ok: false,
      reason: 'unreachable',
      status: lastStatus,
      message: 'Không kết nối được Trạm Bờ GCS (/api/cmd)'
    };
  }

  // =========================================================================
  // PURE-JS SHA-256 + HMAC-SHA256 + KEYED CRC-8 (OFFLINE / PLAIN-HTTP SAFE)
  // =========================================================================
  const CHEM_HMAC_KEY_STORAGE = 'usv_hmac_key';
  const CHEM_HMAC_KEY_DEFAULT = 'ChemStation-2026'; // CHEM_HMAC_KEY protocol framing key
  let _hmacSeqCounter = Math.floor(Date.now() / 1000) % 100000;

  function utf8ToBytes(str) {
    const s = String(str == null ? '' : str);
    if (typeof TextEncoder !== 'undefined') {
      return new TextEncoder().encode(s);
    }
    const out = [];
    for (let i = 0; i < s.length; i++) {
      let c = s.charCodeAt(i);
      if (c < 0x80) {
        out.push(c);
      } else if (c < 0x800) {
        out.push(0xC0 | (c >> 6), 0x80 | (c & 0x3F));
      } else if (c >= 0xD800 && c <= 0xDBFF && i + 1 < s.length) {
        const c2 = s.charCodeAt(++i);
        const cp = 0x10000 + (((c & 0x3FF) << 10) | (c2 & 0x3FF));
        out.push(0xF0 | (cp >> 18), 0x80 | ((cp >> 12) & 0x3F), 0x80 | ((cp >> 6) & 0x3F), 0x80 | (cp & 0x3F));
      } else {
        out.push(0xE0 | (c >> 12), 0x80 | ((c >> 6) & 0x3F), 0x80 | (c & 0x3F));
      }
    }
    return new Uint8Array(out);
  }

  const SHA256_K = new Uint32Array([
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2
  ]);

  function sha256Bytes(msgInput) {
    const msg = msgInput instanceof Uint8Array ? msgInput : utf8ToBytes(msgInput);
    const bitLen = msg.length * 8;
    const padLen = ((msg.length + 9 + 63) & ~63);
    const buf = new Uint8Array(padLen);
    buf.set(msg);
    buf[msg.length] = 0x80;
    const hi = Math.floor(bitLen / 0x100000000);
    const lo = bitLen >>> 0;
    const dv = new DataView(buf.buffer);
    dv.setUint32(padLen - 8, hi, false);
    dv.setUint32(padLen - 4, lo, false);

    let h0 = 0x6a09e667, h1 = 0xbb67ae85, h2 = 0x3c6ef372, h3 = 0xa54ff53a;
    let h4 = 0x510e527f, h5 = 0x9b05688c, h6 = 0x1f83d9ab, h7 = 0x5be0cd19;
    const w = new Uint32Array(64);
    const rotr = (v, n) => (v >>> n) | (v << (32 - n));

    for (let off = 0; off < padLen; off += 64) {
      for (let i = 0; i < 16; i++) w[i] = dv.getUint32(off + i * 4, false);
      for (let i = 16; i < 64; i++) {
        const s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >>> 3);
        const s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >>> 10);
        w[i] = (w[i - 16] + s0 + w[i - 7] + s1) >>> 0;
      }
      let a = h0, b = h1, c = h2, d = h3, e = h4, f = h5, g = h6, h = h7;
      for (let i = 0; i < 64; i++) {
        const S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
        const ch = (e & f) ^ ((~e) & g);
        const t1 = (h + S1 + ch + SHA256_K[i] + w[i]) >>> 0;
        const S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
        const maj = (a & b) ^ (a & c) ^ (b & c);
        const t2 = (S0 + maj) >>> 0;
        h = g; g = f; f = e; e = (d + t1) >>> 0;
        d = c; c = b; b = a; a = (t1 + t2) >>> 0;
      }
      h0 = (h0 + a) >>> 0; h1 = (h1 + b) >>> 0; h2 = (h2 + c) >>> 0; h3 = (h3 + d) >>> 0;
      h4 = (h4 + e) >>> 0; h5 = (h5 + f) >>> 0; h6 = (h6 + g) >>> 0; h7 = (h7 + h) >>> 0;
    }

    const out = new Uint8Array(32);
    const outView = new DataView(out.buffer);
    [h0, h1, h2, h3, h4, h5, h6, h7].forEach((val, idx) => outView.setUint32(idx * 4, val, false));
    return out;
  }

  function hmacSha256Bytes(keyInput, msgInput) {
    let key = keyInput instanceof Uint8Array ? keyInput : utf8ToBytes(keyInput);
    const msg = msgInput instanceof Uint8Array ? msgInput : utf8ToBytes(msgInput);
    if (key.length > 64) key = sha256Bytes(key);
    const ipad = new Uint8Array(64 + msg.length);
    const opad = new Uint8Array(64 + 32);
    for (let i = 0; i < 64; i++) {
      const k = i < key.length ? key[i] : 0;
      ipad[i] = k ^ 0x36;
      opad[i] = k ^ 0x5c;
    }
    ipad.set(msg, 64);
    opad.set(sha256Bytes(ipad), 64);
    return sha256Bytes(opad);
  }

  function calcKeyedCRC8(dataStr) {
    const bytes = utf8ToBytes(dataStr);
    let crc = 0xA7; // LORA_SECRET_CRC_SALT
    for (let i = 0; i < bytes.length; i++) {
      crc ^= bytes[i];
      for (let b = 0; b < 8; b++) {
        crc = (crc & 0x80) ? (((crc << 1) ^ 0x31) & 0xFF) : ((crc << 1) & 0xFF);
      }
    }
    return crc;
  }

  function getHmacKey() {
    try {
      const k = global.localStorage && global.localStorage.getItem(CHEM_HMAC_KEY_STORAGE);
      if (k && k.trim()) return k.trim();
    } catch (_) {}
    return CHEM_HMAC_KEY_DEFAULT;
  }

  function setHmacKey(k) {
    const val = String(k || '').trim();
    try {
      if (global.localStorage) {
        if (val) global.localStorage.setItem(CHEM_HMAC_KEY_STORAGE, val);
        else global.localStorage.removeItem(CHEM_HMAC_KEY_STORAGE);
      }
    } catch (_) {}
    return val || CHEM_HMAC_KEY_DEFAULT;
  }

  function signCommandHmac32(cmdStr, seqNum, secretKey) {
    const baseCmd = String(cmdStr || '').trim();
    if (!baseCmd) return '';
    const seq = (Number.isFinite(Number(seqNum)) && Number(seqNum) > 0)
      ? Math.floor(Number(seqNum))
      : (++_hmacSeqCounter);
    const key = (typeof secretKey === 'string' && secretKey.trim()) ? secretKey.trim() : getHmacKey();
    const payloadWithSeq = `${baseCmd}~${seq}`;
    const mac = hmacSha256Bytes(key, payloadWithSeq);
    const mac32 = (((mac[0] << 24) | (mac[1] << 16) | (mac[2] << 8) | mac[3]) >>> 0);
    const macHex = mac32.toString(16).toUpperCase().padStart(8, '0');
    const signedBody = `${payloadWithSeq}:${macHex}`;
    const crcHex = calcKeyedCRC8(signedBody).toString(16).toUpperCase().padStart(2, '0');
    return `${signedBody}*${crcHex}`;
  }

  // =========================================================================
  // HTML5 GAMEPAD API HELPER (Left Stick Y -> Throttle, Right Stick X -> Steering)
  // =========================================================================
  function startGamepadPolling(onAxisUpdate, onButtonPress) {
    let rafId = 0;
    let stopped = false;
    let lastEmitMs = 0;
    let wasConnected = false;
    const prevButtons = new Map();
    const BTN_ACTIONS = {
      0: { button: 'A', action: 'DP_ANCHOR', label: 'DP Anchor' },
      2: { button: 'X', action: 'RTH', label: 'RTH' },
      1: { button: 'B', action: 'DEBRIS_CLEAR', label: 'Debris Clear' },
      3: { button: 'Y', action: 'E_STOP', label: 'E-STOP' }
    };
    const deadzone = (v, dz = 0.12) => (Math.abs(v) > dz ? Math.max(-1, Math.min(1, v)) : 0);

    const tick = (nowMs) => {
      if (stopped) { rafId = 0; return; }
      if (typeof document !== 'undefined' && document.hidden) {
        rafId = 0;
        return;
      }
      const pads = (typeof navigator !== 'undefined' && navigator.getGamepads) ? navigator.getGamepads() : [];
      const gp = pads ? Array.from(pads).find(Boolean) : null;
      if (gp) {
        wasConnected = true;
        const leftX = deadzone(gp.axes[0] || 0);
        const leftY = deadzone(-(gp.axes[1] || 0));
        const hasRightStick = gp.axes && gp.axes.length >= 3;
        const rightX = deadzone(hasRightStick ? (gp.axes[2] || 0) : 0);
        const rightY = deadzone(hasRightStick ? -(gp.axes[3] || 0) : 0);
        const steering = hasRightStick ? (rightX !== 0 ? rightX : leftX) : leftX;
        const throttle = leftY;

        if ((nowMs - lastEmitMs) >= 48) {
          lastEmitMs = nowMs;
          if (typeof onAxisUpdate === 'function') {
            try {
              onAxisUpdate({
                connected: true,
                id: gp.id || 'USB/Wireless Gamepad',
                index: gp.index,
                throttle,
                steering,
                leftX,
                leftY,
                rightX,
                rightY
              });
            } catch (_) {}
          }
        }

        const prev = prevButtons.get(gp.index) || [];
        const next = [];
        for (let i = 0; i < gp.buttons.length; i++) {
          const pressed = Boolean(gp.buttons[i] && gp.buttons[i].pressed);
          next[i] = pressed;
          if (pressed && !prev[i] && BTN_ACTIONS[i] && typeof onButtonPress === 'function') {
            try {
              onButtonPress({ ...BTN_ACTIONS[i], index: i, gamepadId: gp.id || 'Gamepad' });
            } catch (_) {}
          }
        }
        prevButtons.set(gp.index, next);
      } else if (wasConnected) {
        wasConnected = false;
        prevButtons.clear();
        if (typeof onAxisUpdate === 'function') {
          try {
            onAxisUpdate({ connected: false, id: '', index: -1, throttle: 0, steering: 0, leftX: 0, leftY: 0, rightX: 0, rightY: 0 });
          } catch (_) {}
        }
      }
      if (typeof global.requestAnimationFrame === 'function') {
        rafId = global.requestAnimationFrame(tick);
      }
    };

    const onVisibilityChange = () => {
      if (typeof document !== 'undefined' && !document.hidden && !stopped && !rafId && typeof global.requestAnimationFrame === 'function') {
        rafId = global.requestAnimationFrame(tick);
      }
    };
    if (typeof document !== 'undefined') {
      document.addEventListener('visibilitychange', onVisibilityChange);
    }

    if (typeof global.requestAnimationFrame === 'function' && (typeof document === 'undefined' || !document.hidden)) {
      rafId = global.requestAnimationFrame(tick);
    }
    return () => {
      stopped = true;
      if (typeof document !== 'undefined') {
        document.removeEventListener('visibilitychange', onVisibilityChange);
      }
      if (rafId && typeof global.cancelAnimationFrame === 'function') {
        global.cancelAnimationFrame(rafId);
        rafId = 0;
      }
    };
  }

  // =========================================================================
  // ROTATING-AXES POLYGON RAY-CASTING LAWNMOWER GENERATOR
  // =========================================================================
  function generatePolygonLawnmower(polygonLatLngs, spacingM = 10, angleDeg = 0) {
    if (!Array.isArray(polygonLatLngs) || polygonLatLngs.length < 3) return [];
    const pts = polygonLatLngs
      .map((p) => Array.isArray(p) ? { lat: Number(p[0]), lng: Number(p[1]) } : { lat: Number(p && p.lat), lng: Number(p && p.lng) })
      .filter((p) => Number.isFinite(p.lat) && Number.isFinite(p.lng));
    if (pts.length < 3) return [];

    const lat0 = pts.reduce((a, p) => a + p.lat, 0) / pts.length;
    const lng0 = pts.reduce((a, p) => a + p.lng, 0) / pts.length;
    const mPerDegLat = 111320.0;
    const mPerDegLng = 111320.0 * Math.max(0.2, Math.cos((lat0 * Math.PI) / 180));

    const theta = ((Number(angleDeg) || 0) * Math.PI) / 180;
    const cosT = Math.cos(theta);
    const sinT = Math.sin(theta);

    // Project to local XY meters & rotate by -theta so scanlines are horizontal
    const rotPts = pts.map((p) => {
      const x = (p.lng - lng0) * mPerDegLng;
      const y = (p.lat - lat0) * mPerDegLat;
      return {
        u: x * cosT + y * sinT,
        v: -x * sinT + y * cosT
      };
    });

    let vMin = Infinity, vMax = -Infinity;
    for (const p of rotPts) {
      if (p.v < vMin) vMin = p.v;
      if (p.v > vMax) vMax = p.v;
    }
    const spanV = vMax - vMin;
    if (spanV < 2) return [];

    const sp = Math.max(3, Math.min(100, Number(spacingM) || 10));
    const inset = Math.min(sp * 0.35, spanV * 0.15);
    const vStart = vMin + inset;
    const vEnd = vMax - inset;
    const laneCount = Math.max(2, Math.min(30, Math.floor((vEnd - vStart) / sp) + 1));

    const waypoints = [];
    for (let lane = 0; lane < laneCount; lane++) {
      const vScan = laneCount === 1
        ? (vStart + vEnd) * 0.5
        : vStart + (lane * (vEnd - vStart)) / (laneCount - 1);
      const xHits = [];
      for (let i = 0; i < rotPts.length; i++) {
        const a = rotPts[i];
        const b = rotPts[(i + 1) % rotPts.length];
        if ((a.v <= vScan && b.v > vScan) || (b.v <= vScan && a.v > vScan)) {
          const t = (vScan - a.v) / (b.v - a.v);
          xHits.push(a.u + t * (b.u - a.u));
        }
      }
      if (xHits.length < 2) continue;
      xHits.sort((x1, x2) => x1 - x2);
      const uA = xHits[0];
      const uB = xHits[xHits.length - 1];
      const pair = (lane % 2 === 0) ? [uA, uB] : [uB, uA];
      for (const u of pair) {
        const x = u * cosT - vScan * sinT;
        const y = u * sinT + vScan * cosT;
        waypoints.push({
          lat: +(lat0 + y / mPerDegLat).toFixed(6),
          lng: +(lng0 + x / mPerDegLng).toFixed(6),
          lane: lane + 1
        });
      }
      if (waypoints.length >= 60) break;
    }
    return waypoints;
  }

  // =========================================================================
  // EXPORT HELPERS: PDF REPORT BRIEF & STRATIFIED CSV
  // =========================================================================
  async function openPdfReportBrief(fallbackSummary) {
    const token = getGcsToken();
    const headers = token ? { 'X-GCS-Token': token } : {};
    const cloudBase = getCloudServerBase();
    if (isLocalGcsHost() || cloudBase) {
      try {
        const ctrl = new AbortController();
        const t = setTimeout(() => ctrl.abort(), 3500);
        const res = await fetch(buildApiUrl('/api/export/report_brief'), {
          method: 'GET',
          credentials: cloudBase ? 'omit' : 'same-origin',
          headers,
          signal: ctrl.signal,
          cache: 'no-store'
        });
        clearTimeout(t);
        if (res.status === 401 || res.status === 403) {
          return {
            ok: false,
            status: res.status,
            reason: 'unauthorized',
            message: 'Thiếu hoặc sai X-GCS-Token để xuất báo cáo PDF (HTTP ' + res.status + ')'
          };
        }
        if (res.ok) {
          const ct = (res.headers.get('content-type') || '').toLowerCase();
          if (ct.includes('pdf') || ct.includes('html')) {
            const blob = await res.blob();
            const objUrl = URL.createObjectURL(blob);
            global.open(objUrl, '_blank', 'noopener,noreferrer');
            setTimeout(() => URL.revokeObjectURL(objUrl), 60000);
            return { ok: true, mode: 'server' };
          }
        }
      } catch (_) {}
    }

    // Offline / Cloud fallback: generate clean printable HTML brief
    const s = (fallbackSummary && typeof fallbackSummary === 'object') ? fallbackSummary : {};
    const nowStr = new Date().toLocaleString('vi-VN');
    const html = `<!doctype html><html lang="vi"><head><meta charset="utf-8"><title>Báo Cáo Nhanh USV Aqua-Sentinel</title>
<style>body{font-family:Arial,sans-serif;padding:24px;color:#0f172a;max-width:800px;margin:auto}h1{color:#0369a1;border-bottom:2px solid #0284c7;padding-bottom:8px}table{width:100%;border-collapse:collapse;margin-top:14px}th,td{border:1px solid #cbd5e1;padding:8px;text-align:left;font-size:13px}th{background:#f1f5f9}.meta{color:#475569;font-size:12px;margin-bottom:16px}@media print{button{display:none}}</style>
</head><body>
<h1>BÁO CÁO QUAN TRẮC THỦY VĂN TỰ HÀNH — CHEMSTATION USV</h1>
<div class="meta">Thời điểm xuất: ${escapeHtml(nowStr)} | Trạm: ${escapeHtml(s.station || 'USV-01 Aqua-Sentinel')}</div>
<button onclick="window.print()" style="padding:8px 14px;background:#0284c7;color:#fff;border:none;border-radius:6px;cursor:pointer;margin-bottom:12px">In / Lưu PDF</button>
<table>
<tr><th>Thông số</th><th>Giá trị hiện tại</th><th>Ghi chú QCVN 08:2023</th></tr>
<tr><td>Chỉ số VN-WQI &amp; Xếp hạng</td><td><b>${escapeHtml(s.wqi ?? '--')}</b> (${escapeHtml(s.grade || '--')})</td><td>Chuẩn QCVN 08:2023/BTNMT</td></tr>
<tr><td>pH / Nhiệt độ</td><td>${escapeHtml(s.ph ?? '--')} / ${escapeHtml(s.temp ?? '--')} °C</td><td>Bù nhiệt Nernst</td></tr>
<tr><td>DO / TDS / NTU</td><td>${escapeHtml(s.do_mgl ?? '--')} mg/L | ${escapeHtml(s.tds ?? '--')} ppm | ${escapeHtml(s.ntu ?? '--')} NTU</td><td>Hòa tan &amp; Độ đục</td></tr>
<tr><td>Tọa độ GPS &amp; Độ sâu tời</td><td>${escapeHtml(s.lat ?? '--')}, ${escapeHtml(s.lng ?? '--')} | ${escapeHtml(s.depth ?? '--')} m</td><td>Phân tầng 0.3m / 1.0m / 1.8m</td></tr>
</table></body></html>`;
    const win = global.open('', '_blank');
    if (win) {
      win.document.open();
      win.document.write(html);
      win.document.close();
      return { ok: true, mode: 'offline_print' };
    }
    return { ok: false, reason: 'popup_blocked' };
  }

  async function downloadStratifiedCsv(fallbackRows) {
    const token = getGcsToken();
    const headers = token ? { 'X-GCS-Token': token } : {};
    const cloudBase = getCloudServerBase();
    if (isLocalGcsHost() || cloudBase) {
      try {
        const ctrl = new AbortController();
        const t = setTimeout(() => ctrl.abort(), 3500);
        const res = await fetch(buildApiUrl('/api/export/stratified_csv'), {
          method: 'GET',
          credentials: cloudBase ? 'omit' : 'same-origin',
          headers,
          signal: ctrl.signal,
          cache: 'no-store'
        });
        clearTimeout(t);
        if (res.status === 401 || res.status === 403) {
          return {
            ok: false,
            status: res.status,
            reason: 'unauthorized',
            message: 'Thiếu hoặc sai X-GCS-Token để xuất CSV phân tầng (HTTP ' + res.status + ')'
          };
        }
        if (res.ok && !(res.headers.get('content-type') || '').toLowerCase().includes('text/html')) {
          const blob = await res.blob();
          const objUrl = URL.createObjectURL(blob);
          const a = document.createElement('a');
          a.href = objUrl;
          a.download = `usv_stratified_${Date.now()}.csv`;
          document.body.appendChild(a);
          a.click();
          document.body.removeChild(a);
          setTimeout(() => URL.revokeObjectURL(objUrl), 2000);
          return { ok: true, mode: 'server' };
        }
      } catch (_) {}
    }

    function sanitizeCsvCell(val) {
      const s = val == null ? '' : String(val);
      const trimmed = s.replace(/^[ \t\r\n]+/, '');
      const safe = (/^[=+\-@\t\r\n]/.test(s) || /^[=+\-@]/.test(trimmed)) ? ("'" + s) : s;
      return /[",\r\n]/.test(safe) ? `"${safe.replace(/"/g, '""')}"` : safe;
    }

    const rows = Array.isArray(fallbackRows) ? fallbackRows : [];
    const cols = ['Timestamp', 'Lat', 'Lng', 'Layer', 'Depth_m', 'pH', 'DO_mgL', 'TDS_ppm', 'NTU', 'Temp_C', 'WQI', 'QCVN_Grade'];
    const lines = [cols.join(',')];
    for (const r of rows) {
      lines.push([
        sanitizeCsvCell(r.ts || ''),
        r.lat ?? '', r.lng ?? '',
        sanitizeCsvCell(r.layer || ''),
        r.depth ?? '', r.ph ?? '', r.do ?? '', r.tds ?? '', r.ntu ?? '', r.temp ?? '', r.wqi ?? '',
        sanitizeCsvCell(r.grade || '')
      ].join(','));
    }
    const blob = new Blob(['\uFEFF' + lines.join('\n')], { type: 'text/csv;charset=utf-8;' });
    const objUrl = URL.createObjectURL(blob);
    const a = document.createElement('a');
    a.href = objUrl;
    a.download = `usv_stratified_offline_${Date.now()}.csv`;
    document.body.appendChild(a);
    a.click();
    document.body.removeChild(a);
    setTimeout(() => URL.revokeObjectURL(objUrl), 2000);
    return { ok: true, mode: 'offline_csv', count: rows.length };
  }

  // Non-blocking PWA Service Worker registration
  if (typeof navigator !== 'undefined' && 'serviceWorker' in navigator && global.location && /^https?:$/.test(global.location.protocol)) {
    global.addEventListener('load', () => {
      navigator.serviceWorker.register('/sw.js').catch(() => {});
    });
  }

  function sanitizeCsvCellPublic(val) {
    const s = val == null ? '' : String(val);
    const trimmed = s.replace(/^[ \t\r\n]+/, '');
    const safe = (/^[=+\-@\t\r\n]/.test(s) || /^[=+\-@]/.test(trimmed)) ? ("'" + s) : s;
    return /[",\r\n]/.test(safe) ? `"${safe.replace(/"/g, '""')}"` : safe;
  }

  global.UsvCore = {
    DEFAULT_HOME,
    GAS_DEFAULT_URL,
    SHEETS_EDIT_URL,
    FIREBASE_RTDB_URLS,
    escapeHtml,
    sanitizeCsvCell: sanitizeCsvCellPublic,
    finiteOrNull,
    calcBatteryCellCount,
    calcBatterySoc,
    calcDistanceMeters,
    getCompassDirection,
    parseCloudTimestamp,
    isFreshTimestamp,
    calcHenryFreshwaterDoSat,
    estimateVirtualDo,
    calcWqi,
    calcQcvn08Grade,
    getQcvnText,
    normalizeTelemetry,
    getCloudServerBase,
    setCloudServerBase,
    buildApiUrl,
    getFirebaseRtdbBase,
    setFirebaseRtdbBase,
    isFirebaseHosted,
    isLocalGcsHost,
    getGcsToken,
    setGcsToken,
    promptGcsToken,
    loginGcsSession,
    checkGcsAuthStatus,
    safeFetchJson,
    sendHardwareCmd,
    calcKeyedCRC8,
    getHmacKey,
    setHmacKey,
    signCommandHmac32,
    startGamepadPolling,
    generatePolygonLawnmower,
    openPdfReportBrief,
    downloadStratifiedCsv
  };
})(window);
