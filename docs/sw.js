// Keeps a complete copy of the app and firmware on the device.
// BUILD is replaced by tools/release.py; changing it is what triggers an update.
const BUILD = '83a86941b740';
const NAME = 'adapter-' + BUILD;
const FILES = ['./', 'index.html', 'style.css', 'app.js', 'device.js', 'updater.js', 'manifest.webmanifest',
  'icons/icon.svg', 'icons/icon-192.png', 'icons/icon-512.png',
  'fonts/atkinson-hyperlegible-latin-400-normal.woff2', 'fonts/atkinson-hyperlegible-latin-700-normal.woff2',
  'firmware/version.json', 'firmware/firmware.bin', 'firmware/firmware.uf2'];
self.addEventListener('install', e => e.waitUntil(
  caches.open(NAME).then(c => c.addAll(FILES.map(f => new Request(f, { cache: 'reload' })))).then(() => { if (!self.registration.active) return self.skipWaiting(); })));
self.addEventListener('activate', e => e.waitUntil(
  caches.keys().then(k => Promise.all(k.filter(n => n.startsWith('adapter-') && n !== NAME).map(n => caches.delete(n)))).then(() => self.clients.claim())));
self.addEventListener('message', e => { if (e.data === 'activate') self.skipWaiting(); });
self.addEventListener('fetch', e => {
  if (e.request.method !== 'GET' || new URL(e.request.url).origin !== location.origin) return;
  e.respondWith(caches.open(NAME).then(async c => (await c.match(e.request, { ignoreSearch: true })) || fetch(e.request)));
});
