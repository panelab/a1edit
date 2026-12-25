// The Worker entry: www goes to the apex, everything else to TanStack Start.
import handler, { createServerEntry } from "@tanstack/react-start/server-entry";

const APEX = "a1edit.app";

const SECURITY_HEADERS: Record<string, string> = {
  "X-Content-Type-Options": "nosniff",
  "Referrer-Policy": "strict-origin-when-cross-origin",
  "X-Frame-Options": "DENY",
  "Permissions-Policy": "camera=(), microphone=(), geolocation=()",
  "Strict-Transport-Security": "max-age=31536000; includeSubDomains",
};

/** Canonical redirect: enforces https://, strips www., and drops non-root trailing slashes in one 301. */
export function canonicalRedirect(request: Request): string | null {
  const url = new URL(request.url);
  const host = (request.headers.get("host") ?? url.host).toLowerCase().split(":")[0];
  const isProdHost = host === APEX || host === `www.${APEX}`;
  if (!isProdHost) return null;
  const proto = (request.headers.get("x-forwarded-proto") ?? url.protocol.replace(":", "")).toLowerCase();
  const cleanPath = url.pathname.length > 1 && url.pathname.endsWith("/") ? url.pathname.replace(/\/+$/, "") : url.pathname;
  if (proto === "https" && host === APEX && cleanPath === url.pathname) return null;
  return `https://${APEX}${cleanPath}${url.search}`;
}

const PH_REGION = import.meta.env.VITE_POSTHOG_REGION === "eu" ? "eu" : "us";
const PH_API = `${PH_REGION}.i.posthog.com`;
const PH_ASSETS = `${PH_REGION}-assets.i.posthog.com`;

/** Forwards /ph/* to PostHog, so analytics come from our own domain. */
async function posthogProxy(request: Request, path: string): Promise<Response> {
  const isAsset = path.startsWith("/static/") || path.startsWith("/array/");
  const target = `https://${isAsset ? PH_ASSETS : PH_API}${path}`;
  if (isAsset) {
    const cache = (globalThis as { caches?: { default?: Cache } }).caches?.default;
    const hit = await cache?.match(request);
    if (hit) return hit;
    const res = await fetch(target);
    if (res.ok) await cache?.put(request, res.clone());
    return res;
  }
  const headers = new Headers(request.headers);
  headers.delete("cookie");
  if (!/^Bearer ph[csx]_/.test(headers.get("authorization") ?? "")) headers.delete("authorization");
  headers.set("X-Forwarded-For", request.headers.get("CF-Connecting-IP") ?? "");
  headers.delete("host");
  return fetch(target, {
    method: request.method,
    headers,
    body: request.method === "GET" || request.method === "HEAD" ? null : await request.arrayBuffer(),
  });
}

// a1edit.app/install.sh and /install.ps1 serve master's install scripts, so a
// change to a script reaches the short URL without a deploy.
const INSTALL_SCRIPTS: Record<string, string> = {
  "/install.sh": "https://raw.githubusercontent.com/panelab/a1edit/master/install.sh",
  "/install.ps1": "https://raw.githubusercontent.com/panelab/a1edit/master/install.ps1",
};

async function installScript(request: Request, source: string): Promise<Response> {
  const cache = (globalThis as { caches?: { default?: Cache } }).caches?.default;
  const key = new Request(new URL(request.url).origin + new URL(request.url).pathname);
  const hit = await cache?.match(key);
  if (hit) return hit;
  const upstream = await fetch(source);
  if (!upstream.ok) return new Response("The install script is unavailable right now; try again in a minute.\n", { status: 502 });
  const res = new Response(upstream.body, {
    headers: {
      "Content-Type": "text/plain; charset=utf-8",
      "Cache-Control": "public, max-age=300",
      "Access-Control-Allow-Origin": "*",
      ...SECURITY_HEADERS,
    },
  });
  await cache?.put(key, res.clone());
  return res;
}

export default createServerEntry({
  async fetch(request, opts) {
    const to = canonicalRedirect(request);
    if (to) return Response.redirect(to, 301);

    const url = new URL(request.url);
    if (url.pathname.startsWith("/ph/")) return posthogProxy(request, url.pathname.slice(3) + url.search);
    const script = INSTALL_SCRIPTS[url.pathname];
    if (script && (request.method === "GET" || request.method === "HEAD")) return installScript(request, script);

    const response = await handler.fetch(request, opts);
    const headers = new Headers(response.headers);
    for (const [k, v] of Object.entries(SECURITY_HEADERS)) if (!headers.has(k)) headers.set(k, v);
    return new Response(response.body, { status: response.status, statusText: response.statusText, headers });
  },
});
