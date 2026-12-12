// USV Aqua-Sentinel PWA Service Worker v5.0
const CACHE_NAME = 'aqua-sentinel-v12';
const ASSETS_TO_CACHE = [
  '/',
  '/map',
  '/3d',
  '/model3d',
  '/lidar3d',
  '/lidar_3d.html',
  '/cockpit',
  '/diag',
  '/lcd',
  '/lcd_screen.html',
  '/lcd_code_bundle.json',
  '/ai_studio',
  '/ai_studio.html',
  '/cloud',
  '/console',
  '/usv_core.js',
  '/omni_vision_ai.js',
  '/analytics_replay_panel.js',
  '/manifest.json',
  '/icons/icon-192.png',
  '/icons/icon-512.png',
  '/icons/icon-512-maskable.png'
];

self.addEventListener('install', (event) => {
  event.waitUntil(
    caches.open(CACHE_NAME)
      .then((cache) => Promise.allSettled(ASSETS_TO_CACHE.map((url) => cache.add(url))))
      .then(() => self.skipWaiting())
  );
});

self.addEventListener('activate', (event) => {
  event.waitUntil(
    caches.keys()
      .then((keys) => Promise.all(keys.filter((k) => k !== CACHE_NAME).map((k) => caches.delete(k))))
      .then(() => self.clients.claim())
  );
});

self.addEventListener('fetch', (event) => {
  const req = event.request;
  if (req.method !== 'GET') return;

  let url;
  try {
    url = new URL(req.url);
  } catch (_) {
    return;
  }

  // Only cache same-origin non-API GET requests; never intercept /sw.js, /api/, or external GAS calls
  if (
    url.origin !== self.location.origin ||
    url.pathname === '/sw.js' ||
    url.pathname.startsWith('/api/') ||
    req.url.includes('/macros/s/')
  ) {
    return;
  }

  const timeoutFetch = () => new Promise((resolve, reject) => {
    const ctrl = new AbortController();
    const timer = setTimeout(() => {
      try { ctrl.abort(); } catch (_) {}
      reject(new Error('Network timeout'));
    }, 3500);
    fetch(req, { signal: ctrl.signal })
      .then((res) => {
        clearTimeout(timer);
        resolve(res);
      })
      .catch((err) => {
        clearTimeout(timer);
        reject(err);
      });
  });

  event.respondWith(
    timeoutFetch()
      .then((networkRes) => {
        if (networkRes && networkRes.ok && networkRes.type === 'basic') {
          const clone = networkRes.clone();
          caches.open(CACHE_NAME).then((cache) => cache.put(req, clone)).catch(() => {});
        }
        return networkRes;
      })
      .catch(async () => {
        const cached = await caches.match(req, { ignoreSearch: true });
        if (cached) return cached;
        if (req.mode === 'navigate') {
          const fallback = await caches.match('/', { ignoreSearch: true });
          if (fallback) return fallback;
        }
        return new Response('Offline — Dữ liệu chưa được lưu đệm cục bộ.', {
          status: 503,
          statusText: 'Service Unavailable',
          headers: { 'Content-Type': 'text/plain; charset=utf-8' }
        });
      })
  );
});
