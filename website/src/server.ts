// The Worker entry: www goes to the apex, everything else to TanStack Start.
import handler, { createServerEntry } from "@tanstack/react-start/server-entry";
import { platformFromUA } from "~/lib/release";

declare const __BUILD_ID__: string | undefined;

const APEX = "a1edit.app";
const HTML_CACHE_VERSION = typeof __BUILD_ID__ === "string" ? __BUILD_ID__ : "dev";

const SECURITY_HEADERS: Record<string, string> = {
  "X-Content-Type-Options": "nosniff",
  "Referrer-Policy": "strict-origin-when-cross-origin",
  "X-Frame-Options": "DENY",
  "Permissions-Policy": "camera=(), microphone=(), geolocation=()",
  "Strict-Transport-Security": "max-age=31536000; includeSubDomains",
};

/** Content and legal routes with no server loaders, cookies, or UA branching. */
const STATIC_HTML_ROUTES = new Set([
  "/free-video-editor",
  "/linux-video-editor",
  "/open-source-video-editor",
  "/premiere-pro-alternative",
  "/privacy",
  "/terms",
  "/licenses",
  "/security",
  "/trademarks",
]);

const STATIC_HTML_CACHE_CONTROL = "public, max-age=300, s-maxage=600";
const HOME_HTML_CACHE_CONTROL = "public, max-age=180, s-maxage=300";

function edgeCache(): Cache | null {
  const c = (globalThis as { caches?: CacheStorage & { default?: Cache } }).caches;
  return c?.default ?? null;
}

async function safeCacheMatch(cache: Cache | null, key: Request): Promise<Response | undefined> {
  if (!cache) return undefined;
  try {
    return await cache.match(key);
  } catch {
    return undefined;
  }
}

async function safeCachePut(cache: Cache | null, key: Request, res: Response): Promise<void> {
  if (!cache) return;
  try {
    await cache.put(key, res);
  } catch {
    // Ignore transient edge cache write errors.
  }
}

/** Canonical redirect: enforces https://, strips www., and drops non-root trailing slashes in one 301. */
export function canonicalRedirect(request: Request): string | null {
  const url = new URL(request.url);
  const host = (request.headers.get("host") ?? url.host).toLowerCase().split(":")[0];
  const isProdHost = host === APEX || host === `www.${APEX}`;
  if (!isProdHost) return null;
  const proto = (request.headers.get("x-forwarded-proto") ?? url.protocol.replace(":", "")).toLowerCase();
  const stripSlash =
    (request.method === "GET" || request.method === "HEAD") &&
    !url.pathname.startsWith("/ph/") &&
    !url.pathname.startsWith("/api/") &&
    !url.pathname.startsWith("/_serverFn/");
  const cleanPath =
    stripSlash && url.pathname.length > 1 && url.pathname.endsWith("/")
      ? url.pathname.replace(/\/+$/, "")
      : url.pathname;
  if (proto === "https" && host === APEX && cleanPath === url.pathname) return null;
  return `https://${APEX}${cleanPath}${url.search}`;
}

type HtmlCachePlan = {
  key: Request;
  cacheControl: string;
  varyUA: boolean;
};

/** Edge-cache key and policy for cacheable HTML GET routes without query strings. */
function htmlCachePlan(request: Request, url: URL): HtmlCachePlan | null {
  if (request.method !== "GET" || url.search !== "") return null;
  if (url.pathname === "/") {
    const bucket = platformFromUA(request.headers.get("user-agent") ?? "") ?? "other";
    return {
      key: new Request(`${url.origin}/__html_cache/${HTML_CACHE_VERSION}/home/${bucket}`, { method: "GET" }),
      cacheControl: HOME_HTML_CACHE_CONTROL,
      varyUA: true,
    };
  }
  if (STATIC_HTML_ROUTES.has(url.pathname)) {
    return {
      key: new Request(`${url.origin}/__html_cache/${HTML_CACHE_VERSION}${url.pathname}`, { method: "GET" }),
      cacheControl: STATIC_HTML_CACHE_CONTROL,
      varyUA: false,
    };
  }
  return null;
}

const PH_REGION = import.meta.env.VITE_POSTHOG_REGION === "eu" ? "eu" : "us";
const PH_API = `${PH_REGION}.i.posthog.com`;
const PH_ASSETS = `${PH_REGION}-assets.i.posthog.com`;
const PH_ALLOWED_METHODS = new Set(["GET", "HEAD", "POST", "OPTIONS"]);
const PH_ALLOWED_PATH = /^\/(e|s|decide|flags|batch|static|array|i|capture|engage|config|surveys)(\/|$)/;
const PH_MAX_PATH_LENGTH = 2048;

/** Forwards /ph/* to PostHog, so analytics come from our own domain. */
async function posthogProxy(request: Request, path: string): Promise<Response> {
  if (!PH_ALLOWED_METHODS.has(request.method)) {
    return new Response("Method Not Allowed", {
      status: 405,
      headers: { Allow: "GET, HEAD, POST, OPTIONS" },
    });
  }
  if (path.length > PH_MAX_PATH_LENGTH) {
    return new Response("URI Too Long", { status: 414 });
  }
  const pathname = path.split("?", 1)[0];
  if (
    !PH_ALLOWED_PATH.test(pathname) ||
    pathname.startsWith("//") ||
    pathname.includes("..") ||
    /%2e%2e/i.test(pathname) ||
    pathname.includes("\\") ||
    /[\x00-\x1f\x7f]/.test(path)
  ) {
    return new Response("Bad Request", { status: 400 });
  }

  const isAsset = pathname.startsWith("/static/") || pathname.startsWith("/array/");
  const expectedHost = isAsset ? PH_ASSETS : PH_API;
  const target = `https://${expectedHost}${path}`;
  try {
    if (new URL(target).hostname !== expectedHost) {
      return new Response("Bad Request", { status: 400 });
    }
  } catch {
    return new Response("Bad Request", { status: 400 });
  }

  if (isAsset) {
    if (request.method !== "GET" && request.method !== "HEAD") {
      return new Response("Method Not Allowed", { status: 405, headers: { Allow: "GET, HEAD" } });
    }
    const cache = edgeCache();
    const key = new Request(target, { method: "GET" });
    if (request.method === "GET") {
      const hit = await safeCacheMatch(cache, key);
      if (hit) return hit;
    }
    const upstream = await fetch(target, { method: request.method });
    if (request.method === "GET" && upstream.ok && upstream.status !== 206) {
      const headers = new Headers(upstream.headers);
      headers.delete("set-cookie");
      const res = new Response(upstream.body, {
        status: upstream.status,
        statusText: upstream.statusText,
        headers,
      });
      await safeCachePut(cache, key, res.clone());
      return res;
    }
    return upstream;
  }

  const headers = new Headers(request.headers);
  headers.delete("cookie");
  if (!/^Bearer ph[csx]_/.test(headers.get("authorization") ?? "")) headers.delete("authorization");
  const ip = request.headers.get("CF-Connecting-IP");
  if (ip) headers.set("X-Forwarded-For", ip);
  else headers.delete("X-Forwarded-For");
  headers.delete("host");
  return fetch(target, {
    method: request.method,
    headers,
    body: request.method === "GET" || request.method === "HEAD" ? null : request.body,
  });
}

// a1edit.app/install.sh and /install.ps1 serve master's install scripts, so a
// change to a script reaches the short URL without a deploy.
const INSTALL_SCRIPTS: Record<string, string> = {
  "/install.sh": "https://raw.githubusercontent.com/panelab/a1edit/master/install.sh",
  "/install.ps1": "https://raw.githubusercontent.com/panelab/a1edit/master/install.ps1",
};

async function installScript(request: Request, source: string): Promise<Response> {
  const cache = edgeCache();
  const url = new URL(request.url);
  const key = new Request(url.origin + url.pathname, { method: "GET" });
  const hit = await safeCacheMatch(cache, key);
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
  await safeCachePut(cache, key, res.clone());
  return res;
}

function withVaryUserAgent(response: Response): Response {
  const headers = new Headers(response.headers);
  headers.set("Vary", "User-Agent");
  return new Response(response.body, {
    status: response.status,
    statusText: response.statusText,
    headers,
  });
}

export default createServerEntry({
  async fetch(request, opts) {
    const to = canonicalRedirect(request);
    if (to) return Response.redirect(to, 301);

    const url = new URL(request.url);
    if (url.pathname.startsWith("/ph/")) return posthogProxy(request, url.pathname.slice(3) + url.search);
    const script = INSTALL_SCRIPTS[url.pathname];
    if (script && (request.method === "GET" || request.method === "HEAD")) return installScript(request, script);

    const cache = edgeCache();
    const plan = htmlCachePlan(request, url);
    if (plan) {
      const hit = await safeCacheMatch(cache, plan.key);
      if (hit) return plan.varyUA ? withVaryUserAgent(hit) : hit;
    }

    const response = await handler.fetch(request, opts);
    const headers = new Headers(response.headers);
    for (const [k, v] of Object.entries(SECURITY_HEADERS)) if (!headers.has(k)) headers.set(k, v);

    const isHtml = (headers.get("content-type") ?? "").toLowerCase().startsWith("text/html");
    const canCache = plan !== null && response.status === 200 && isHtml && !headers.has("set-cookie");

    if (canCache) {
      headers.set("Cache-Control", plan.cacheControl);
      // Store cleanly in caches.default without Vary: * or Vary: User-Agent.
      if (plan.varyUA || headers.get("vary")?.trim() === "*") headers.delete("vary");
      const cached = new Response(response.body, {
        status: response.status,
        statusText: response.statusText,
        headers,
      });
      await safeCachePut(cache, plan.key, cached.clone());
      return plan.varyUA ? withVaryUserAgent(cached) : cached;
    }

    if (url.pathname === "/" && isHtml) headers.set("Vary", "User-Agent");
    return new Response(response.body, { status: response.status, statusText: response.statusText, headers });
  },
});
