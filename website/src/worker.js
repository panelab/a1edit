// a1edit.app: the static site from ./public, a www redirect, and
// /api/release, the latest GitHub release trimmed to what the download
// buttons need and cached at the edge for ten minutes.

const REPO = "panelab/a1edit";
const RELEASE_TTL = 600;

const SECURITY_HEADERS = {
  "X-Content-Type-Options": "nosniff",
  "Referrer-Policy": "strict-origin-when-cross-origin",
  "X-Frame-Options": "DENY",
  "Permissions-Policy": "camera=(), microphone=(), geolocation=()",
  "Strict-Transport-Security": "max-age=31536000; includeSubDomains",
};

export default {
  async fetch(request, env, ctx) {
    const url = new URL(request.url);

    if (url.hostname === "www.a1edit.app") {
      url.hostname = "a1edit.app";
      return Response.redirect(url.toString(), 301);
    }

    if (url.pathname === "/api/release") return release(request, ctx);

    const response = await env.ASSETS.fetch(request);
    const headers = new Headers(response.headers);
    for (const [k, v] of Object.entries(SECURITY_HEADERS)) headers.set(k, v);
    if (/\.(mp4|jpg|webp|png|svg|woff2)$/.test(url.pathname))
      headers.set("Cache-Control", "public, max-age=604800");
    return new Response(response.body, { status: response.status, statusText: response.statusText, headers });
  },
};

async function release(request, ctx) {
  const cache = caches.default;
  const key = new Request("https://a1edit.app/api/release", { method: "GET" });
  const hit = await cache.match(key);
  if (hit) return hit;

  let body;
  let status = 200;
  try {
    const gh = await fetch(`https://api.github.com/repos/${REPO}/releases/latest`, {
      headers: { "User-Agent": "a1edit-site", Accept: "application/vnd.github+json" },
    });
    if (!gh.ok) throw new Error(`GitHub answered ${gh.status}`);
    const r = await gh.json();
    body = {
      tag: r.tag_name,
      name: r.name,
      published: r.published_at,
      url: r.html_url,
      assets: (r.assets || []).map((a) => ({ name: a.name, url: a.browser_download_url, size: a.size })),
    };
  } catch (e) {
    status = 502;
    body = { error: String(e.message || e) };
  }

  const response = new Response(JSON.stringify(body), {
    status,
    headers: {
      "Content-Type": "application/json; charset=utf-8",
      "Cache-Control": status === 200 ? `public, max-age=${RELEASE_TTL}` : "no-store",
      ...SECURITY_HEADERS,
    },
  });
  if (status === 200) ctx.waitUntil(cache.put(key, response.clone()));
  return response;
}
