// USV Aqua-Sentinel PWA Service Worker v5.1 (Offline Field + CDN Cache)
const CACHE_NAME = 'aqua-sentinel-v15';
const CDN_CACHE_NAME = 'aqua-sentinel-cdn-v2';
const TRUSTED_CDN_HOSTS = new Set([
  'unpkg.com',
  'cdn.jsdelivr.net',
  'cdnjs.cloudflare.com'
]);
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
  '/mobile',
  '/app',
  '/console',
  '/ops',
  '/ops.html',
  '/twin',
  '/digital_twin_lab.html',
  '/park',
  '/public_widget.html',
  '/usv_core.js',
  '/omni_vision_ai.js',
  '/analytics_replay_panel.js',
  '/science_pro_panel.js',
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
      .then((keys) => Promise.all(
        keys.filter((k) => k !== CACHE_NAME && k !== CDN_CACHE_NAME).map((k) => caches.delete(k))
      ))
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

  // Never intercept /sw.js, local /api/ endpoints, Firebase RTDB, or Google Apps Script calls
  if (
    url.pathname === '/sw.js' ||
    (url.origin === self.location.origin && url.pathname.startsWith('/api/')) ||
    url.hostname.endsWith('.firebasedatabase.app') ||
    url.hostname.endsWith('.firebaseio.com') ||
    req.url.includes('/macros/s/')
  ) {
    return;
  }

  // Cache-first with background revalidation for trusted UI/3D/Map CDNs so field offline works
  if (url.origin !== self.location.origin) {
    if (!TRUSTED_CDN_HOSTS.has(url.hostname)) return;
    event.respondWith(
      caches.open(CDN_CACHE_NAME).then(async (cache) => {
        const cached = await cache.match(req, { ignoreSearch: false });
        const netPromise = fetch(req).then((res) => {
          if (res && (res.ok || res.type === 'opaque')) {
            cache.put(req, res.clone()).catch(() => {});
          }
          return res;
        }).catch(() => null);
        if (cached) {
          event.waitUntil(netPromise);
          return cached;
        }
        const netRes = await netPromise;
        return netRes || new Response('', { status: 504, statusText: 'CDN Offline' });
      })
    );
    return;
  }

  const timeoutFetch = () => new Promise((resolve, reject) => {
    const ctrl = new AbortController();
    const timer = setTimeout(() => {
      try { ctrl.abort(); } catch (_) {}
      reject(new Error('Network timeout'));
    }, 1500);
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

// U63: Background Web Push Alert Handler (Lock-screen notifications)
self.addEventListener('push', (event) => {
  let data = { title: 'ChemStation AI Khẩn cấp', body: 'Phát hiện cảnh báo mới từ Phao USV!', url: '/mobile' };
  try {
    if (event.data) data = Object.assign(data, event.data.json());
  } catch (_) {
    try { data.body = event.data.text(); } catch (__) {}
  }
  event.waitUntil(
    self.registration.showNotification(data.title, {
      body: data.body,
      icon: '/icons/icon-192.png',
      badge: '/icons/icon-192.png',
      vibrate: [200, 100, 200],
      data: { url: data.url || '/mobile' }
    })
  );
});

self.addEventListener('notificationclick', (event) => {
  event.notification.close();
  const targetUrl = (event.notification.data && event.notification.data.url) || '/mobile';
  event.waitUntil(clients.openWindow(targetUrl));
});
