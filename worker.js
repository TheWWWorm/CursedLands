// Serves public/: the notice that the browser version is discontinued (Cursed Lands 2.0 moved to Unreal Engine)
// and the public wiki under /wiki/.
//
// Every wiki page has an address of its own, /wiki/<lang>/<key> (Lost in Astral:
// /wiki/<lang>/lost-in-astral/<key>; the contents /wiki/<lang>/ and
// /wiki/<lang>/lost-in-astral/). The worker sends it as a complete page built
// from the wiki's own data (the shell /wiki/index.html, i18n.json and the
// article's data/.../pages/<file>.json), so search engines read the article,
// its title, description and translations; wiki.js takes the page over once
// loaded. The pages are rendered here rather than written out as files because
// three languages of both campaigns would add over 8,000 files to the site.
// tools/prepare_public_wiki.py writes /wiki/sitemap.xml,
// /wiki/data/unlisted.json (pages kept out of search) and
// /wiki/data/search.json (the canonical page of near-identical ones, and words
// that tell apart the titles of pages with one name) from the same data.
const SITE = 'https://cursedlands.wwworm.com';
const LANGUAGES = ['en', 'ru', 'de'];
const LOCALES = { en: 'en_US', ru: 'ru_RU', de: 'de_DE' };
const ASTRAL = 'lost-in-astral';
// Google Search Console's HTML-file proof that the site is the owner's (the
// property https://cursedlands.wwworm.com/). Served from here because the
// public/ root is rebuilt on every release.
const SEARCH_CONSOLE = 'google99442065777977ba';
const ROBOTS = `User-agent: *
Allow: /

Sitemap: ${SITE}/wiki/sitemap.xml
`;
const WIKI_POLICY = "default-src 'self'; script-src 'self'; style-src 'self'; img-src 'self'; object-src 'none'; base-uri 'none'; frame-ancestors 'none'";
// Query parameters wiki.js keeps on a page's address (a version, workbench or map state).
const PAGE_STATE = ['version', 'craft', 'slot', 'creature', 'mapFilter', 'mapLayers', 'spell', 'runes'];
const ADDRESS = /^\/wiki\/(en|ru|de)\/(?:(lost-in-astral)(?:\/|$))?(.*)$/;
const KEY = /^[A-Za-z0-9_.%]+(?:\/[A-Za-z0-9_.%]+)*$/;

function secure(headers) {
  headers.set('X-Content-Type-Options', 'nosniff');
  headers.set('Referrer-Policy', 'no-referrer');
  return headers;
}

function text(body, type = 'text/plain; charset=utf-8') {
  return new Response(body, { headers: secure(new Headers({ 'Content-Type': type, 'Cache-Control': 'no-cache' })) });
}

function redirect(location, status, vary) {
  const headers = secure(new Headers({ Location: location, 'Cache-Control': 'no-cache' }));
  if (vary) headers.set('Vary', 'Accept-Language');
  return new Response(null, { status, headers });
}

function pagePath(lang, astral, key) {
  return `/wiki/${lang}/` + (astral ? ASTRAL + '/' : '') + (key === 'home' ? '' : key);
}

// The reader's first language of the wiki's three, by Accept-Language order and weight.
function preferredLanguage(request) {
  const choices = (request.headers.get('Accept-Language') || '').split(',').map((part, order) => {
    const [tag, ...options] = part.trim().toLowerCase().split(';');
    const weight = options.map(o => /^\s*q=([0-9.]+)/.exec(o)?.[1]).find(Boolean);
    return { lang: tag.split('-')[0], weight: weight === undefined ? 1 : Number(weight), order };
  }).filter(choice => LANGUAGES.includes(choice.lang) && choice.weight > 0);
  choices.sort((a, b) => b.weight - a.weight || a.order - b.order);
  return choices[0]?.lang || 'en';
}

// /wiki/ sends the reader to the contents in their language. The first
// addresses, /wiki/?lang=<lang>&page=<key>&campaign=<campaign>, move for good
// to the page's own address with the rest of their state.
function wikiAddress(url, request) {
  const params = url.searchParams;
  const old = params.has('page') || params.has('lang') || params.has('campaign');
  const lang = LANGUAGES.includes(params.get('lang')) ? params.get('lang') : preferredLanguage(request);
  let key = params.get('page') || 'home';
  if (key !== 'local-library' && !KEY.test(key)) key = 'home';
  const state = new URLSearchParams();
  for (const name of PAGE_STATE) if (params.has(name)) state.set(name, params.get(name));
  const target = pagePath(lang, params.get('campaign') === 'lost_in_astral', key) + (state.size ? '?' + state : '');
  return redirect(url.origin + target, old ? 301 : 302, !old);
}

const escape = value => String(value).replace(/[&<>"]/g, c => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;' })[c]);
const unescape = value => value.replace(/&(lt|gt|quot|#39|apos|amp);/g, (_, name) => ({ lt: '<', gt: '>', quot: '"', '#39': "'", apos: "'", amp: '&' })[name]);
const plain = fragment => unescape(fragment.replace(/<[^>]+>/g, ' ')).split(/\s+/).filter(Boolean).join(' ');

function cut(value, limit = 160) {
  if (value.length <= limit) return value;
  const shorter = value.slice(0, limit - 1);
  return (shorter.includes(' ') ? shorter.slice(0, shorter.lastIndexOf(' ')) : shorter).replace(/[,;:.\s]+$/, '') + '…';
}

async function sha256(value) {
  const digest = await crypto.subtle.digest('SHA-256', new TextEncoder().encode(value));
  return Array.from(new Uint8Array(digest), b => b.toString(16).padStart(2, '0')).join('');
}

// The article HTML as wiki.js shows it: wiki:// links become page addresses
// (a linked version goes in the #fragment, which wiki.js reads: as a ?version=
// query each would be one more copy of the page for crawlers to fetch)
// (a category link opens the contents with that category), the title moves
// above the article, the picture follows it, a quest guide closes it and
// second-level headings get the ids the table of contents links to.
function article(version, { lang, astral, key, strings }) {
  const base = pagePath(lang, astral, 'home');
  let body = version.html.replace(/^\s*<article\s*\/>\s*$/, '').replace(/^\s*<article>/, '').replace(/<\/article>\s*$/, '');
  if (version.guide) {
    body += `<details class="quest-guide" open><summary>${escape(strings.questHints)}</summary><article>${version.guide}</article></details>`;
  }
  body = body.replace(/<a href="wiki:\/\/([^"?]*)(?:\?([^"]*))?"/g, (_, target, query = '') => {
    if (target.startsWith('category/')) {
      return `<a href="${base}" data-category="${escape(decodeURIComponent(target.slice(9)))}"`;
    }
    const variant = new URLSearchParams(unescape(query)).get('version');
    const state = variant ? '#' + new URLSearchParams({ version: variant }) : '';
    return `<a href="${escape(pagePath(lang, astral, target) + state)}"`;
  });
  body = body.replace(/<a href="(?!\/wiki\/)[^"]*"/g, '<a');
  const heading = /<h1>[\s\S]*?<\/h1>/.exec(body)?.[0] || '';
  body = body.replace(heading, '');
  if (version.image) {
    const world = ['scene', 'allod', 'map'].includes(version.image_kind);
    const size = world ? 'width="960" height="720"' : 'width="260" height="260"';
    const caption = version.image_caption || (version.representative_image ? strings.imageRepresentative : strings.image);
    body = `<figure${world ? ' class="world-illustration"' : ''}><img src="/wiki/images/${escape(version.image)}.webp" alt="${escape(version.title)}" ${size} decoding="async"><figcaption>${escape(caption)}</figcaption></figure>` + body;
  }
  const sections = [];
  body = body.replace(/<h2>([\s\S]*?)<\/h2>/g, (_, inner) => {
    sections.push(inner);
    return `<h2 id="section-${sections.length - 1}">${inner}</h2>`;
  });
  let toc = sections.map((inner, i) => `<a href="#section-${i}">${escape(plain(inner))}</a>`).join('');
  if (sections.length > 10) toc = `<details><summary>${escape(strings.onThisPage)}</summary><div class="toc-sections">${toc}</div></details>`;
  const hideToc = key.startsWith('map/') || key === 'mechanics/planning';
  return { heading, body, toc, hideToc };
}

function contents({ lang, astral, strings }) {
  const guides = [['mechanics/planning', 'planner', 'plannerIntro'], ['mechanics/crafting', 'craftingGuide', 'craftingGuideHelp'],
    ['mechanics/armor', 'combatGuide', 'combatGuideHelp'], ['cut/overview', 'cutContent', 'cutContentHelp']];
  return `<h1>${escape(strings.fieldGuide)}</h1><p class="home-intro">${escape(strings.homeIntro)}</p><h2>${escape(strings.prepareAdventure)}</h2>` +
    guides.map(([key, label, help]) => `<a class="home-guide" href="${pagePath(lang, astral, key)}"><strong>${escape(strings[label])}</strong><span>${escape(strings[help])}</span></a>`).join('');
}

// Fills the shell for one page. Every replaced anchor must be found, so a
// changed shell fails the wiki's worker test instead of losing tags quietly.
function fill(shell, page) {
  const { lang, astral, key, strings, status, noindex, version, main, note } = page;
  const site = astral ? strings.astralSiteTitle : strings.siteTitle;
  let title = site, description = strings.description, heading = '', body, toc = '', hideToc = true, image = '/icon-512.png';
  if (status === 404 || key === 'home') {
    body = contents(page);
    if (status === 404) title = strings.unavailable + ' · ' + site;
  } else if (key === 'local-library') {
    title = strings.localLibrary + ' · ' + site;
    body = '';
  } else {
    ({ heading, body, toc, hideToc } = article(version, page));
    title = version.title + ' · ' + site;
    const paragraph = /<p>([\s\S]*?)<\/p>/.exec(version.html);
    description = paragraph && plain(paragraph[1]) ? plain(paragraph[1]) : `${version.title}. ${strings.description}`;
    if (version.image) image = `/wiki/images/${version.image}.webp`;
    if (note) {
      title = `${version.title} (${note}) · ${site}`;
      description = `${version.title} (${note}). ${description}`;
    }
  }
  const url = SITE + (main ? pagePath(lang, main[0] === 'lost_in_astral', main[1]) : pagePath(lang, astral, key));
  const head = [`<link rel="canonical" href="${escape(url)}">`];
  if (noindex) head.push('<meta name="robots" content="noindex">');
  else if (!main) {
    for (const other of LANGUAGES) head.push(`<link rel="alternate" hreflang="${other}" href="${escape(SITE + pagePath(other, astral, key))}">`);
    head.push(`<link rel="alternate" hreflang="x-default" href="${escape(SITE + pagePath('en', astral, key))}">`);
  }
  head.push(`<meta property="og:type" content="${key === 'home' ? 'website' : 'article'}">`,
    `<meta property="og:site_name" content="${escape(site)}">`,
    `<meta property="og:title" content="${escape(title)}">`,
    `<meta property="og:description" content="${escape(cut(description))}">`,
    `<meta property="og:url" content="${escape(url)}">`,
    `<meta property="og:locale" content="${LOCALES[lang]}">`,
    `<meta property="og:image" content="${escape(SITE + image)}">`);
  const base = pagePath(lang, astral, 'home');
  const steps = [
    [/<html lang="en">/, `<html lang="${lang}">`],
    [/<title>[^<]*<\/title>/, `<title>${escape(title)}</title>`],
    [/<meta name="description" content="[^"]*">/, `<meta name="description" content="${escape(cut(description))}">`],
    [/<!--page-head-->/, head.join('\n  ')],
    [/(<[a-z]+\b[^>]*\bdata-text="([A-Za-z]+)"[^>]*>)[^<]*(<\/)/g, (_, open, name, close) =>
      open + escape((name === 'source' && astral ? strings.astralSource : strings[name]) ?? '') + close],
    [/href="\/wiki\/en\//g, `href="${base}`],
    [/<a data-campaign="(\w+)"([^>]*?) href="[^"]*">/g, (_, game, rest) =>
      `<a data-campaign="${game}"${rest} href="${pagePath(lang, game === 'lost_in_astral', 'home')}"` +
      ((game === 'lost_in_astral') === astral ? ' aria-current="page"' : '') + '>'],
    [/<option value="(en|ru|de)">/g, (_, value) => `<option value="${value}"${value === lang ? ' selected' : ''}>`],
    [/(<p id="notice"[^>]*>)[^<]*(<\/p>)/, (_, open, close) => open + (status === 404 ? escape(strings.unavailable) : '') + close],
    [/<div id="article-heading"><\/div>/, `<div id="article-heading">${heading}</div>`],
    [/<nav id="toc" aria-label="[^"]*"><\/nav>/, `<nav id="toc" aria-label="${escape(strings.onThisPage)}"${hideToc ? ' hidden' : ''}>${toc}</nav>`],
    [/<article id="article" tabindex="-1"><\/article>/, `<article id="article" tabindex="-1">${body}</article>`],
  ];
  for (const [pattern, replacement] of steps) {
    if (!pattern.test(shell)) throw new Error('Wiki shell lacks ' + pattern);
    pattern.lastIndex = 0;
    shell = shell.replace(pattern, typeof replacement === 'string' ? () => replacement : replacement);
  }
  return shell;
}

async function asset(env, origin, path) {
  const response = await env.ASSETS.fetch(new Request(origin + path));
  return response.ok ? response : null;
}

async function wikiPage(request, env, url, found) {
  const [, lang, astralPath, rest] = found;
  const astral = Boolean(astralPath);
  if (rest === 'home') return redirect(url.origin + pagePath(lang, astral, 'home') + url.search, 301);
  const key = rest || 'home';
  let status = 200, noindex = false, version = null, main = null, note = '';
  if (key !== 'home' && key !== 'local-library') {
    const folder = `/wiki/data/${astral ? 'lost_in_astral/' : ''}${lang}`;
    const data = KEY.test(key) ? await asset(env, url.origin, `${folder}/pages/${(await sha256(key)).slice(0, 20)}.json`) : null;
    if (data) {
      const page = await data.json();
      if (page.key !== key) throw new Error('Wiki page file holds another key: ' + key);
      version = page.versions.find(row => row.id === url.searchParams.get('version')) || page.versions[0];
      const campaign = astral ? 'lost_in_astral' : 'cursed_lands';
      const [unlisted, search] = await Promise.all(['unlisted', 'search'].map(name => asset(env, url.origin, `/wiki/data/${name}.json`)));
      noindex = Boolean(unlisted && (await unlisted.json())[campaign][lang].includes(key));
      if (search && !noindex) {
        const { canonical, titles } = (await search.json())[campaign];
        main = canonical[key] || null;
        note = titles[lang][key] || '';
      }
    } else {
      status = 404;
    }
  }
  if (status === 404 || key === 'local-library') noindex = true;
  const [shell, labels] = await Promise.all([asset(env, url.origin, '/wiki/'), asset(env, url.origin, '/wiki/i18n.json')]);
  const strings = (await labels.json())[lang];
  const body = fill(await shell.text(), { lang, astral, key, strings, status, noindex, version, main, note });
  const headers = secure(new Headers({ 'Content-Type': 'text/html; charset=utf-8', 'Cache-Control': 'no-cache', 'Content-Security-Policy': WIKI_POLICY }));
  return new Response(request.method === 'HEAD' ? null : body, { status, headers });
}

export default {
  async fetch(request, env) {
    const url = new URL(request.url);
    if (url.protocol === 'http:' && url.hostname !== 'localhost' && url.hostname !== '127.0.0.1') {
      url.protocol = 'https:';
      return Response.redirect(url.href, 308);
    }
    if (url.pathname === '/robots.txt') return text(ROBOTS);
    if (url.pathname === `/${SEARCH_CONSOLE}.html`) return text(`google-site-verification: ${SEARCH_CONSOLE}.html`, 'text/html; charset=utf-8');
    if (url.pathname === '/wiki' || url.pathname === '/wiki/' || url.pathname === '/wiki/index.html') return wikiAddress(url, request);
    const bare = /^\/wiki\/(en|ru|de)(\/lost-in-astral)?$/.exec(url.pathname);
    if (bare) return redirect(url.origin + url.pathname + '/' + url.search, 301);
    const found = ADDRESS.exec(url.pathname);
    if (found) return wikiPage(request, env, url, found);
    const response = await env.ASSETS.fetch(request);
    const headers = secure(new Headers(response.headers));
    if (url.pathname.startsWith('/wiki/')) {
      headers.set('Cache-Control', 'no-cache');
      headers.set('Content-Security-Policy', WIKI_POLICY);
    } else {
      // The notice page, its script and the retiring service worker: always revalidated.
      headers.set('Cache-Control', 'no-cache');
      headers.set('Content-Security-Policy', "default-src 'self'; script-src 'self'; style-src 'self' 'unsafe-inline'; img-src 'self'; font-src 'self'; connect-src 'self'; object-src 'none'; base-uri 'none'; frame-ancestors 'none'");
    }
    return new Response(response.body, { status: response.status, statusText: response.statusText, headers });
  },
};
