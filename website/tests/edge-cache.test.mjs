import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { describe, it, beforeEach, afterEach } from "node:test";

/**
 * In-memory Cloudflare caches.default mock that enforces real Cache API constraints:
 * - Rejects non-GET keys on put()
 * - Rejects 206 and Vary: * on put()
 * - Respects max-age / s-maxage TTLs against Date.now()
 */
function createMockCache() {
  /** @type {Map<string, { response: Response, expiresAt: number }>} */
  const entries = new Map();
  let matchCount = 0;
  let hitCount = 0;
  let putCount = 0;
  let deleteCount = 0;

  function ttlSeconds(headers) {
    const cc = headers.get("cache-control") ?? "";
    if (/\bno-store\b/i.test(cc)) return 0;
    const sMax = cc.match(/\bs-maxage=(\d+)/i);
    if (sMax) return Number(sMax[1]);
    const max = cc.match(/\bmax-age=(\d+)/i);
    if (max) return Number(max[1]);
    return 0;
  }

  return {
    entries,
    stats: () => ({ matchCount, hitCount, putCount, deleteCount }),
    resetStats: () => {
      matchCount = 0;
      hitCount = 0;
      putCount = 0;
      deleteCount = 0;
    },
    clear: () => entries.clear(),
    cache: {
      async match(req) {
        matchCount++;
        const r = typeof req === "string" ? new Request(req) : req;
        if (r.method !== "GET") return undefined;
        const entry = entries.get(r.url);
        if (!entry) return undefined;
        if (Date.now() >= entry.expiresAt) {
          entries.delete(r.url);
          return undefined;
        }
        hitCount++;
        return entry.response.clone();
      },
      async put(req, res) {
        putCount++;
        const r = typeof req === "string" ? new Request(req) : req;
        if (r.method !== "GET") {
          throw new TypeError(`Cannot cache response to ${r.method} request`);
        }
        if (res.status === 206) {
          throw new TypeError("Cannot cache 206 Partial Content");
        }
        if ((res.headers.get("vary") ?? "").trim() === "*") {
          throw new TypeError("Cannot cache response with Vary: *");
        }
        const ttl = ttlSeconds(res.headers);
        if (ttl > 0) {
          // Consume a clone into a buffered response to mirror Cloudflare edge storage.
          const buf = await res.clone().arrayBuffer();
          const stored = new Response(buf, {
            status: res.status,
            statusText: res.statusText,
            headers: new Headers(res.headers),
          });
          entries.set(r.url, { response: stored, expiresAt: Date.now() + ttl * 1000 });
        }
      },
      async delete(req) {
        deleteCount++;
        const r = typeof req === "string" ? new Request(req) : req;
        return entries.delete(r.url);
      },
    },
  };
}

const SAMPLE_GH_RELEASE = {
  tag_name: "v0.0.10-beta",
  name: "v0.0.10-beta",
  published_at: "2026-12-25T00:00:00Z",
  html_url: "https://github.com/panelab/a1edit/releases/tag/v0.0.10-beta",
  body: "- Fast project opening and timeline editing",
  assets: [
    { name: "a1edit-0.0.10-beta-arm64.dmg", browser_download_url: "https://example.com/mac.dmg", size: 1000 },
    { name: "a1edit-0.0.10-beta-x86_64.AppImage", browser_download_url: "https://example.com/linux.AppImage", size: 1000 },
    { name: "a1edit-0.0.10-beta-windows-x64-setup.exe", browser_download_url: "https://example.com/win.exe", size: 1000 },
  ],
};

const worker = (await import("../dist/server/index.js")).default;

const origFetch = globalThis.fetch;
const origCaches = globalThis.caches;
const origNow = Date.now;

describe("website worker edge cache, release resilience, PostHog proxy, and headers", () => {
  let mockCache;
  let now;
  let fetchCalls;
  let fetchHandler;

  beforeEach(() => {
    mockCache = createMockCache();
    now = 1_800_000_000_000;
    Date.now = () => now;
    globalThis.caches = { default: mockCache.cache };
    fetchCalls = [];
    fetchHandler = async (input, init) => {
      const url = typeof input === "string" ? input : input.url;
      if (url.includes("api.github.com")) {
        return new Response(JSON.stringify(SAMPLE_GH_RELEASE), {
          status: 200,
          headers: { "Content-Type": "application/json" },
        });
      }
      return new Response("upstream-ok", { status: 200 });
    };
    globalThis.fetch = async (input, init) => {
      const url = typeof input === "string" ? input : input.url;
      fetchCalls.push({ url, init, input });
      return fetchHandler(input, init);
    };
  });

  afterEach(() => {
    globalThis.fetch = origFetch;
    globalThis.caches = origCaches;
    Date.now = origNow;
  });

  it("caches /api/release with 600s TTL, negative-caches cold 403/5xx, and falls back to stale release", async () => {
    // 1. Cold start + GitHub 403 rate limit -> 502 + 60s negative cache
    let ghStatus = 403;
    fetchHandler = async (input) => {
      const url = typeof input === "string" ? input : input.url;
      if (url.includes("api.github.com")) {
        if (ghStatus !== 200) return new Response("rate limited", { status: ghStatus });
        return new Response(JSON.stringify(SAMPLE_GH_RELEASE), {
          status: 200,
          headers: { "Content-Type": "application/json" },
        });
      }
      return new Response("ok", { status: 200 });
    };

    const err1 = await worker.fetch(new Request("https://a1edit.app/api/release"));
    assert.equal(err1.status, 502);
    assert.equal(err1.headers.get("cache-control"), "no-store");
    assert.equal(fetchCalls.length, 1);

    // Subsequent calls within 60s must NOT hammer GitHub
    const err2 = await worker.fetch(new Request("https://a1edit.app/api/release"));
    const err3 = await worker.fetch(new Request("https://a1edit.app/api/release"));
    assert.equal(err2.status, 502);
    assert.equal(err3.status, 502);
    assert.equal(fetchCalls.length, 1);

    // 2. Advance past 60s negative cache TTL; GitHub recovers (concurrent requests deduplicate to 1 fetch)
    now += 61_000;
    ghStatus = 200;
    const [ok1, okConcurrent] = await Promise.all([
      worker.fetch(new Request("https://a1edit.app/api/release")),
      worker.fetch(new Request("https://a1edit.app/api/release")),
    ]);
    assert.equal(ok1.status, 200);
    assert.equal(okConcurrent.status, 200);
    assert.equal(ok1.headers.get("cache-control"), "public, max-age=600, stale-while-revalidate=60");
    assert.equal((await ok1.json()).tag, "v0.0.10-beta");
    assert.equal(fetchCalls.length, 2);

    // 3. Cache hit within 600s -> 0 GitHub fetches
    now += 300_000;
    const ok2 = await worker.fetch(new Request("https://a1edit.app/api/release"));
    assert.equal(ok2.status, 200);
    assert.equal(fetchCalls.length, 2);

    // 4. Primary cache expires (>600s), GitHub returns 403 -> serves stale 200 for 60s
    now += 301_000;
    ghStatus = 403;
    const stale1 = await worker.fetch(new Request("https://a1edit.app/api/release"));
    assert.equal(stale1.status, 200);
    assert.equal(stale1.headers.get("cache-control"), "public, max-age=60");
    assert.equal((await stale1.json()).tag, "v0.0.10-beta");
    assert.equal(fetchCalls.length, 3);

    // Next call within 60s hits cached stale response without calling GitHub
    const stale2 = await worker.fetch(new Request("https://a1edit.app/api/release"));
    assert.equal(stale2.status, 200);
    assert.equal(fetchCalls.length, 3);

    // 5. Even if edge cache is completely cleared during cooldown, in-isolate fallback avoids GitHub storm
    mockCache.clear();
    const stale3 = await worker.fetch(new Request("https://a1edit.app/api/release"));
    assert.equal(stale3.status, 200);
    assert.equal((await stale3.json()).tag, "v0.0.10-beta");
    assert.equal(fetchCalls.length, 3);
  });

  it("edge-caches all 9 static SSR HTML routes and skips cache for query strings & non-GET", async () => {
    const staticRoutes = [
      "/free-video-editor",
      "/linux-video-editor",
      "/open-source-video-editor",
      "/premiere-pro-alternative",
      "/privacy",
      "/terms",
      "/licenses",
      "/security",
      "/trademarks",
    ];

    for (const route of staticRoutes) {
      mockCache.resetStats();
      const first = await worker.fetch(new Request(`https://a1edit.app${route}`));
      assert.equal(first.status, 200, `${route} first status`);
      assert.match(first.headers.get("content-type") ?? "", /^text\/html/i);
      assert.equal(first.headers.get("cache-control"), "public, max-age=300, s-maxage=600");
      assert.equal(first.headers.get("x-content-type-options"), "nosniff");
      assert.equal(mockCache.stats().hitCount, 0, `${route} first should miss`);
      assert.equal(mockCache.stats().putCount, 1, `${route} first should store`);
      const html1 = await first.text();

      const second = await worker.fetch(new Request(`https://a1edit.app${route}`));
      assert.equal(second.status, 200, `${route} second status`);
      assert.equal(second.headers.get("cache-control"), "public, max-age=300, s-maxage=600");
      assert.equal(second.headers.get("x-frame-options"), "DENY");
      assert.equal(mockCache.stats().hitCount, 1, `${route} second should hit edge cache`);
      assert.equal(mockCache.stats().putCount, 1, `${route} second should not re-put`);
      assert.equal(await second.text(), html1);
    }

    // Query string must bypass HTML edge cache
    mockCache.resetStats();
    const withQuery = await worker.fetch(new Request("https://a1edit.app/free-video-editor?ref=test"));
    assert.equal(withQuery.status, 200);
    assert.equal(mockCache.stats().matchCount, 0);
    assert.equal(mockCache.stats().putCount, 0);

    // 404 route and /_serverFn/* must NOT be edge-cached
    mockCache.resetStats();
    const notFound = await worker.fetch(new Request("https://a1edit.app/definitely-not-a-route"));
    assert.equal(notFound.status, 404);
    assert.equal(mockCache.stats().putCount, 0);

    mockCache.resetStats();
    await worker.fetch(new Request("https://a1edit.app/_serverFn/nonexistent"));
    assert.equal(mockCache.stats().matchCount, 0);
    assert.equal(mockCache.stats().putCount, 0);

    // Canonical redirect still strips trailing slash on normal GET pages
    const redir = await worker.fetch(new Request("https://a1edit.app/privacy/"));
    assert.equal(redir.status, 301);
    assert.equal(redir.headers.get("location"), "https://a1edit.app/privacy");
  });

  it("edge-caches / by platform bucket with distinct macOS/Linux/Windows/other responses and Vary: User-Agent", async () => {
    const macUA = "Mozilla/5.0 (Macintosh; Intel Mac OS X 10_15_7) AppleWebKit/537.36";
    const linuxUA = "Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36";
    const winUA = "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36";
    const mobileUA = "Mozilla/5.0 (iPhone; CPU iPhone OS 17_0 like Mac OS X)";

    // First macOS request -> SSR + cache put under /home/mac
    const mac1 = await worker.fetch(new Request("https://a1edit.app/", { headers: { "user-agent": macUA } }));
    assert.equal(mac1.status, 200);
    assert.equal(mac1.headers.get("vary"), "User-Agent");
    assert.equal(mac1.headers.get("cache-control"), "public, max-age=180, s-maxage=300");
    const macHtml1 = await mac1.text();
    assert.match(macHtml1, /Download for macOS/);

    // Verify stored cache entry has NO Vary header and uses /home/mac key
    const macKey = [...mockCache.entries.keys()].find((k) => k.endsWith("/home/mac"));
    assert.ok(macKey, "expected /home/mac cache entry");
    assert.equal(mockCache.entries.get(macKey).response.headers.get("vary"), null);

    // Second macOS request -> cache hit (skips SSR!) and still sends Vary: User-Agent
    mockCache.resetStats();
    const mac2 = await worker.fetch(new Request("https://a1edit.app/", { headers: { "user-agent": macUA } }));
    assert.equal(mac2.status, 200);
    assert.equal(mac2.headers.get("vary"), "User-Agent");
    assert.equal(mockCache.stats().hitCount, 1);
    assert.equal(mockCache.stats().putCount, 0);
    assert.equal(await mac2.text(), macHtml1);

    // Linux request -> distinct cache bucket /home/linux with Linux download
    const linux1 = await worker.fetch(new Request("https://a1edit.app/", { headers: { "user-agent": linuxUA } }));
    assert.equal(linux1.status, 200);
    assert.equal(linux1.headers.get("vary"), "User-Agent");
    const linuxHtml = await linux1.text();
    assert.match(linuxHtml, /Download for Linux/);
    assert.notEqual(linuxHtml, macHtml1);
    assert.ok([...mockCache.entries.keys()].some((k) => k.endsWith("/home/linux")));

    // Windows & mobile ("other") buckets
    const win1 = await worker.fetch(new Request("https://a1edit.app/", { headers: { "user-agent": winUA } }));
    assert.match(await win1.text(), /Download for Windows/);
    assert.ok([...mockCache.entries.keys()].some((k) => k.endsWith("/home/windows")));

    const mobile1 = await worker.fetch(new Request("https://a1edit.app/", { headers: { "user-agent": mobileUA } }));
    const mobileHtml = await mobile1.text();
    assert.doesNotMatch(mobileHtml, /Download for (macOS|Linux|Windows)/);
    assert.ok([...mockCache.entries.keys()].some((k) => k.endsWith("/home/other")));

    // Query string on / bypasses HTML edge cache
    mockCache.resetStats();
    const homeQuery = await worker.fetch(
      new Request("https://a1edit.app/?utm_source=test", { headers: { "user-agent": macUA } }),
    );
    assert.equal(homeQuery.status, 200);
    assert.equal(homeQuery.headers.get("vary"), "User-Agent");
    assert.equal(mockCache.stats().putCount, 0);
  });

  it("streams /ph/* POST body without arrayBuffer(), normalizes asset cache key, strips Set-Cookie, and validates requests", async () => {
    // 1. Streaming POST to /ph/e/ (verify ReadableStream body passed straight through without arrayBuffer)
    let arrayBufferCalled = false;
    const payload = new TextEncoder().encode(JSON.stringify({ event: "$pageview" }));
    const stream = new ReadableStream({
      start(controller) {
        controller.enqueue(payload);
        controller.close();
      },
    });
    const req = new Request("https://a1edit.app/ph/e/?ip=1", {
      method: "POST",
      headers: {
        "content-type": "application/json",
        cookie: "session=secret",
        authorization: "Bearer not-posthog",
        "cf-connecting-ip": "203.0.113.10",
      },
      body: stream,
      duplex: "half",
    });
    req.arrayBuffer = () => {
      arrayBufferCalled = true;
      throw new Error("arrayBuffer() must not be called!");
    };

    const evRes = await worker.fetch(req);
    assert.equal(evRes.status, 200);
    assert.equal(arrayBufferCalled, false);
    assert.equal(fetchCalls.length, 1);
    assert.equal(fetchCalls[0].url, "https://us.i.posthog.com/e/?ip=1");
    assert.ok(fetchCalls[0].init.body instanceof ReadableStream, "expected streaming ReadableStream body");
    assert.equal(fetchCalls[0].init.headers.get("cookie"), null);
    assert.equal(fetchCalls[0].init.headers.get("authorization"), null);
    assert.equal(fetchCalls[0].init.headers.get("x-forwarded-for"), "203.0.113.10");

    // 2. All standard PostHog API routes forward cleanly
    for (const p of ["/ph/decide/?v=3", "/ph/s/", "/ph/batch/", "/ph/flags/?v=2", "/ph/i/v0/e/"]) {
      const r = await worker.fetch(new Request(`https://a1edit.app${p}`, { method: "POST", body: "{}" }));
      assert.equal(r.status, 200, `${p} should forward cleanly`);
    }

    // 3. GET /ph/static/* uses normalized target Request key and strips Set-Cookie
    fetchCalls = [];
    fetchHandler = async (input) => {
      const url = typeof input === "string" ? input : input.url;
      assert.equal(url, "https://us-assets.i.posthog.com/static/array.js?v=1");
      return new Response("console.log('ph');", {
        status: 200,
        headers: {
          "Content-Type": "application/javascript",
          "Cache-Control": "public, max-age=86400",
          "Set-Cookie": "ph_cookie=bad; Path=/",
        },
      });
    };

    const asset1 = await worker.fetch(
      new Request("https://a1edit.app/ph/static/array.js?v=1", {
        headers: { cookie: "a=b" },
      }),
    );
    assert.equal(asset1.status, 200);
    assert.equal(asset1.headers.get("set-cookie"), null);
    assert.equal(fetchCalls.length, 1);
    assert.ok(mockCache.entries.has("https://us-assets.i.posthog.com/static/array.js?v=1"));

    // Second GET hits normalized cache key without calling upstream
    const asset2 = await worker.fetch(new Request("https://a1edit.app/ph/static/array.js?v=1"));
    assert.equal(asset2.status, 200);
    assert.equal(asset2.headers.get("set-cookie"), null);
    assert.equal(fetchCalls.length, 1);

    // 4. POST to /ph/static/* must NOT crash or call cache.put; HEAD proxies without cache.put
    mockCache.resetStats();
    const postAsset = await worker.fetch(
      new Request("https://a1edit.app/ph/static/array.js", { method: "POST", body: "x" }),
    );
    assert.equal(postAsset.status, 405);
    assert.equal(mockCache.stats().putCount, 0);

    const headAsset = await worker.fetch(
      new Request("https://a1edit.app/ph/static/array.js?v=1", { method: "HEAD" }),
    );
    assert.equal(headAsset.status, 200);
    assert.equal(mockCache.stats().putCount, 0);

    // 5. Reject unexpected methods, oversized paths, and invalid paths
    assert.equal((await worker.fetch(new Request("https://a1edit.app/ph/e/", { method: "DELETE" }))).status, 405);
    assert.equal(
      (await worker.fetch(new Request(`https://a1edit.app/ph/e/${"a".repeat(2100)}`))).status,
      414,
    );
    assert.equal((await worker.fetch(new Request("https://a1edit.app/ph/"))).status, 400);
    assert.equal((await worker.fetch(new Request("https://a1edit.app/ph//evil.com/x"))).status, 400);
    assert.equal((await worker.fetch(new Request("https://a1edit.app/ph/static/%2e%2e/secret"))).status, 400);
  });

  it("includes static asset Cache-Control rules in built _headers", () => {
    const headersFile = readFileSync(new URL("../dist/client/_headers", import.meta.url), "utf8");
    for (const pattern of [
      "/assets/*",
      "/shots/*",
      "/brand/*",
      "/og.jpg",
      "/favicon.svg",
      "/favicon-32.png",
      "/apple-touch-icon.png",
      "/llms.txt",
      "/llms-full.txt",
      "/sitemap.xml",
      "/robots.txt",
    ]) {
      assert.ok(headersFile.includes(pattern), `expected ${pattern} in _headers`);
    }
    assert.match(headersFile, /\/brand\/\*[\s\S]*?Cache-Control: public, max-age=86400, stale-while-revalidate=604800/);
    assert.match(headersFile, /\/robots\.txt[\s\S]*?Cache-Control: public, max-age=3600/);
  });
});
