/* ============================================================================
 * USV AQUA-SENTINEL — SHARED FRONTEND CORE MODULE (window.UsvCore)
 * Single Source of Truth for Telemetry Normalization, Hydrology (QCVN 08:2023),
 * Battery SOC (1S-4S), Security/Auth Headers, and Safe Fetch/Command Dispatch.
 * ============================================================================ */
(function (global) {
  'use strict';

  const DEFAULT_HOME = Object.freeze({ lat: 21.05482, lng: 105.82145 });
  const GAS_DEFAULT_URL = 'https://script.google.com/macros/s/AKfycbzcdsFjdE1jkOlEQcafJ4BhnYB4wLumgYNlLkmcj7EeUUatMWIqFr6OJZfGpW2uuB1hZg/exec';
  const SHEETS_EDIT_URL = 'https://docs.google.com/spreadsheets/d/188ibulljtyfxsrM7BwbESRmD0rsrUSVqY60F3cL4FII/edit';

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
    const doVal = (rawDo !== null && rawDo > 0) ? +rawDo.toFixed(2) : estimateVirtualDo(temp ?? 0, tds ?? 0, ph ?? 0, ntu ?? 0);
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
        hwm: finiteOrNull(latest.hwm) ?? (1 << 9),
        s3_bflags: finiteOrNull(latest.s3_bflags ?? latest.bflags) ?? 0,
        dist_f: finiteOrNull(latest.dist_f ?? latest.dist ?? latest.distf) ?? 0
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
      : (temp !== null || ph !== null || tds !== null || ntu !== null)
        ? estimateVirtualDo(temp ?? 0, tds ?? 0, ph ?? 0, ntu ?? 0)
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
    const online = d.online !== undefined ? Boolean(d.online) : (freshTs !== null ? freshTs : true);
    const stale = d.stale !== undefined ? Boolean(d.stale) : (freshTs !== null ? !freshTs : !online);

    return {
      ts: rawTs,
      online: online,
      stale: stale,
      port: d.port || 'AUTO',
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
      s3t: finiteOrNull(d.s3t),
      gcst: finiteOrNull(d.gcst),
      mtmp: finiteOrNull(d.mtmp),
      ph_mv: finiteOrNull(d.ph_mv),
      mah: finiteOrNull(d.mah),
      rmin: finiteOrNull(d.rmin),
      lora_prof: finiteOrNull(d.lora_prof),
      rssi: rssiDbm,
      csq: csq,
      snr: finiteOrNull(d.snr),
      wqi: wqi,
      qcvn: qcvn,
      prf: prf
    };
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
    if (!isLocalGcsHost()) return false;
    const clean = String(token != null ? token : getGcsToken() || '').trim();
    if (!clean) return false;
    try {
      const res = await fetch('/api/login', {
        method: 'POST',
        credentials: 'same-origin',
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
    if (!isLocalGcsHost()) return false;
    try {
      const res = await fetch('/api/auth_status', {
        credentials: 'same-origin',
        cache: 'no-store'
      });
      if (res.ok) {
        const data = await res.json();
        return Boolean(data && (data.authenticated || data.authorized || data.ok));
      }
      if (res.status === 404) {
        const cfgRes = await fetch('/api/config', {
          credentials: 'same-origin',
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

    const defaultEps = ['/api/cmd', 'http://localhost:8080/api/cmd', 'http://192.168.4.1/api/cmd'];
    const list = Array.isArray(endpoints) && endpoints.length ? endpoints : defaultEps;
    const isHttps = global.location && global.location.protocol === 'https:';
    const localGcs = isLocalGcsHost();
    const token = getGcsToken();

    let mixedBlocked = false;
    let lastStatus = 0;

    for (const ep of list) {
      if (!localGcs && ep.startsWith('/api/')) {
        continue;
      }
      if (isHttps && /^http:\/\/(192\.168\.|10\.|172\.(1[6-9]|2\d|3[01])\.|[^/]+\.local)/i.test(ep)) {
        mixedBlocked = true;
        console.warn('[UsvCore] Bỏ qua endpoint HTTP nội bộ trên trang HTTPS (Mixed Content):', ep);
        continue;
      }

      const headers = {
        'Content-Type': 'application/json',
        'X-Requested-With': 'USV-GCS'
      };
      if (token) headers['X-GCS-Token'] = token;

      const ctrl = new AbortController();
      const timer = setTimeout(() => ctrl.abort(), 2200);
      try {
        const res = await fetch(ep, {
          method: 'POST',
          credentials: 'same-origin',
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

    if (!localGcs || mixedBlocked) {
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

  // Non-blocking PWA Service Worker registration
  if (typeof navigator !== 'undefined' && 'serviceWorker' in navigator && global.location && /^https?:$/.test(global.location.protocol)) {
    global.addEventListener('load', () => {
      navigator.serviceWorker.register('/sw.js').catch(() => {});
    });
  }

  global.UsvCore = {
    DEFAULT_HOME,
    GAS_DEFAULT_URL,
    SHEETS_EDIT_URL,
    escapeHtml,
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
    isFirebaseHosted,
    isLocalGcsHost,
    getGcsToken,
    setGcsToken,
    promptGcsToken,
    loginGcsSession,
    checkGcsAuthStatus,
    safeFetchJson,
    sendHardwareCmd
  };
})(window);
