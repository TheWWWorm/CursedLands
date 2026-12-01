// Cursed Lands 2.0: the browser version is discontinued. This worker replaces the one that cached the game: it
// deletes the game's caches, unregisters itself and reloads open pages, so a returning visitor sees the notice
// page instead of the old cached game. It never answers a request itself.
self.addEventListener('install', () => self.skipWaiting());

self.addEventListener('activate', (event) => {
  event.waitUntil((async () => {
    for (const key of await caches.keys()) if (key.startsWith('cursed-engine-')) await caches.delete(key);
    await self.clients.claim();
    await self.registration.unregister();
    for (const client of await self.clients.matchAll({ type: 'window' })) {
      try { await client.navigate(client.url); } catch (_) { /* a page that cannot be navigated reloads on its next visit */ }
    }
  })());
});
