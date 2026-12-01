// Serves public/: the notice that the browser version is discontinued (Cursed Lands 2.0 moved to Unreal Engine)
// and the public wiki under /wiki/.
function secure(headers) {
  headers.set('X-Content-Type-Options', 'nosniff');
  headers.set('Referrer-Policy', 'no-referrer');
  return headers;
}

export default {
  async fetch(request, env) {
    const url = new URL(request.url);
    if (url.protocol === 'http:' && url.hostname !== 'localhost' && url.hostname !== '127.0.0.1') {
      url.protocol = 'https:';
      return Response.redirect(url.href, 308);
    }
    if (url.pathname === '/wiki') {
      url.pathname = '/wiki/';
      return Response.redirect(url.href, 308);
    }
    const response = await env.ASSETS.fetch(request);
    const headers = secure(new Headers(response.headers));
    if (url.pathname.startsWith('/wiki/')) {
      headers.set('Cache-Control', 'no-cache');
      headers.set('Content-Security-Policy', "default-src 'self'; script-src 'self'; style-src 'self'; img-src 'self'; object-src 'none'; base-uri 'none'; frame-ancestors 'none'");
    } else {
      // The notice page, its script and the retiring service worker: always revalidated.
      headers.set('Cache-Control', 'no-cache');
      headers.set('Content-Security-Policy', "default-src 'self'; script-src 'self'; style-src 'self' 'unsafe-inline'; img-src 'self'; font-src 'self'; connect-src 'self'; object-src 'none'; base-uri 'none'; frame-ancestors 'none'");
    }
    return new Response(response.body, { status: response.status, statusText: response.statusText, headers });
  },
};
