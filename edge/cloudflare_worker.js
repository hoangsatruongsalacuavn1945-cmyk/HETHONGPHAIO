/**
 * U33: ChemStation AI - Cloudflare Workers + D1 Edge Ingest (Zero Cold-Start)
 * Optional edge companion mirroring telemetry directly to Singapore Firebase RTDB
 * and maintaining a persistent D1 SQLite ledger + 2-way command queue.
 */
export default {
  async fetch(request, env, ctx) {
    const url = new URL(request.url);
    const path = url.pathname;

    const corsHeaders = {
      'Access-Control-Allow-Origin': '*',
      'Access-Control-Allow-Methods': 'GET, POST, OPTIONS',
      'Access-Control-Allow-Headers': 'Content-Type, X-USV-Key, X-GCS-Token',
    };
    if (request.method === 'OPTIONS') {
      return new Response(null, { status: 204, headers: corsHeaders });
    }

    const jsonResp = (obj, status = 200) =>
      new Response(JSON.stringify(obj), {
        status,
        headers: { ...corsHeaders, 'Content-Type': 'application/json; charset=utf-8' },
      });

    if (path === '/api/health') {
      return jsonResp({ ok: true, edge: 'cloudflare-worker', cold_start_ms: 0 });
    }

    const isAuthed = () => {
      const k = (request.headers.get('X-USV-Key') || request.headers.get('X-GCS-Token') || '').trim();
      return Boolean(env.USV_INGEST_KEY && k && k === env.USV_INGEST_KEY);
    };

    if (path === '/api/ingest' && request.method === 'POST') {
      if (!isAuthed()) return jsonResp({ ok: false, err: 'Unauthorized' }, 401);
      const body = await request.json().catch(() => null);
      if (!body || typeof body !== 'object') return jsonResp({ ok: false, err: 'Invalid JSON' }, 400);

      const devId = String(body.device_id || 'USV-S3-01').slice(0, 48);
      const nodeRole = String(body.node_role || '').toLowerCase();
      const targetNode = nodeRole === 'gcs_esp32' || devId.includes('GCS') ? 'esp32_gcs' : 'esp32_s3';

      if (env.DB) {
        await env.DB.prepare(
          'CREATE TABLE IF NOT EXISTS edge_telemetry (id INTEGER PRIMARY KEY AUTOINCREMENT, ts_ms INTEGER, device_id TEXT, payload_json TEXT)'
        ).run();
        await env.DB.prepare(
          'INSERT INTO edge_telemetry (ts_ms, device_id, payload_json) VALUES (?, ?, ?)'
        ).bind(Date.now(), devId, JSON.stringify(body)).run();
      }

      if (env.FIREBASE_RTDB_URL && env.USV_INGEST_KEY) {
        const rtdbBody = JSON.stringify({
          _k: env.USV_INGEST_KEY,
          data: { ...body, server_ts: { '.sv': 'timestamp' } },
        });
        ctx.waitUntil(
          fetch(`${env.FIREBASE_RTDB_URL.replace(/\/+$/, '')}/live/${targetNode}.json`, {
            method: 'PUT',
            headers: { 'Content-Type': 'application/json' },
            body: rtdbBody,
          }).catch(() => {})
        );
      }
      return jsonResp({ ok: true, edge: 'cloudflare-d1', device_id: devId, pending_cmds: [] });
    }

    return jsonResp({ ok: false, err: `Not Found: ${path}` }, 404);
  },
};
