"use strict";
/* rbox95 editor service worker: precaches this page's shell (the page
 * itself, the manifest and the icons) so the installed app launches
 * offline. Navigations are network-first, so a deployed update wins
 * whenever the page is online and the cache is only the offline
 * fallback; icons/manifest are cache-first. Bump CACHE whenever this
 * file or the cached shell changes. */
const PREFIX = "rbox95-editor-";
const CACHE = PREFIX + "v39";
const SHELL = [
  "./",
  "./index.html",
  "./manifest.webmanifest",
  "./fonts/GoogleSansCode-Variable.ttf",
  "./icons/favicon-32.png",
  "./icons/icon-192.png",
  "./icons/icon-512.png",
  "./icons/icon-maskable-512.png",
  "./icons/apple-touch-icon.png",
];

self.addEventListener("install", event => {
  event.waitUntil((async () => {
    const cache = await caches.open(CACHE);
    /* Per-URL adds: one missing optional asset must not sink the
     * whole service worker. */
    await Promise.allSettled(SHELL.map(u => cache.add(u)));
  })());
  self.skipWaiting();
});

self.addEventListener("activate", event => {
  event.waitUntil((async () => {
    /* Only this app's old caches: the Web Manager's service worker
     * (same origin) owns its own prefixed caches and must keep them. */
    for (const key of await caches.keys()) {
      if (key.startsWith(PREFIX) && key !== CACHE) await caches.delete(key);
    }
    await self.clients.claim();
  })());
});

self.addEventListener("fetch", event => {
  const { request } = event;
  if (request.method !== "GET") return;
  const url = new URL(request.url);
  if (url.origin !== self.location.origin) return;
  if (request.mode === "navigate") {
    event.respondWith((async () => {
      try {
        const fresh = await fetch(request);
        const cache = await caches.open(CACHE);
        await cache.put(request, fresh.clone());
        return fresh;
      } catch (e) {
        const cache = await caches.open(CACHE);
        return (await cache.match(request, { ignoreSearch: true }))
          || (await cache.match("./index.html", { ignoreSearch: true }))
          || cache.match("./");
      }
    })());
    return;
  }
  event.respondWith((async () => {
    const cached = await caches.match(request, { ignoreSearch: true });
    if (cached) return cached;
    const fresh = await fetch(request);
    if (fresh.ok) {
      const cache = await caches.open(CACHE);
      await cache.put(request, fresh.clone());
    }
    return fresh;
  })());
});
