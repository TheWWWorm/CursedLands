// The browser version's retirement page: language choice, and the removal of what the old version left behind.
(() => {
  const LANGS = ['en', 'ru', 'de'];
  const DATA_DB = 'cursed-lands-data-v1';  // the old storage.js database of copied game files
  const pick = () => {
    try {
      const saved = localStorage.getItem('cursed-lands-lang');
      if (LANGS.includes(saved)) return saved;
    } catch (_) { /* storage blocked */ }
    for (const tag of navigator.languages || [navigator.language || 'en']) {
      const base = String(tag).slice(0, 2).toLowerCase();
      if (LANGS.includes(base)) return base;
    }
    return 'en';
  };
  const titles = {
    en: 'Cursed Lands has moved to Unreal Engine',
    ru: 'Cursed Lands переехали на Unreal Engine',
    de: 'Cursed Lands ist auf die Unreal Engine umgezogen',
  };
  const apply = (lang) => {
    document.documentElement.lang = lang;
    document.title = titles[lang];
    for (const button of document.querySelectorAll('[data-set]'))
      button.setAttribute('aria-pressed', String(button.dataset.set === lang));
  };
  apply(pick());
  for (const button of document.querySelectorAll('[data-set]'))
    button.addEventListener('click', () => {
      try { localStorage.setItem('cursed-lands-lang', button.dataset.set); } catch (_) { /* storage blocked */ }
      apply(button.dataset.set);
    });

  // The old service worker served the game from its cache; service-worker.js now retires it. Ask for that update.
  if ('serviceWorker' in navigator)
    navigator.serviceWorker.getRegistrations().then((all) => all.forEach((r) => r.update().catch(() => {}))).catch(() => {});

  const hasOldData = async () => {
    if (indexedDB.databases) {
      try {
        return (await indexedDB.databases()).some((d) => d.name === DATA_DB);
      } catch (_) { /* fall through */ }
    }
    return false;
  };
  const old = document.getElementById('old');
  const clear = document.getElementById('clear');
  hasOldData().then((found) => { old.hidden = !found; });
  clear.addEventListener('click', async () => {
    clear.disabled = true;
    await new Promise((done) => {
      const request = indexedDB.deleteDatabase(DATA_DB);
      request.onsuccess = request.onerror = request.onblocked = () => done();
    });
    if (window.caches) for (const key of await caches.keys()) if (key.startsWith('cursed-engine-')) await caches.delete(key);
    clear.hidden = true;
    document.getElementById('cleared').hidden = false;
  });
})();
