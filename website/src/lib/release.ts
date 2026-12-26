// The latest GitHub release, trimmed to what the download buttons need and
// cached at the edge for ten minutes.

export const REPO = "panelab/a1edit";
export const RELEASES_URL = `https://github.com/${REPO}/releases/latest`;
const TTL = 600;
const STALE_TTL = 86_400;
const NEGATIVE_TTL = 60;
const CACHE_KEY = "https://a1edit.app/api/release";
const STALE_CACHE_KEY = "https://a1edit.app/api/release?stale=1";
const ERROR_CACHE_KEY = "https://a1edit.app/api/release?error=1";

let lastGoodRelease: Release | null = null;
let staleRetryAfter = 0;
let negativeUntil = 0;
let lastError = "";
let inFlight: Promise<Release> | null = null;

export type ReleaseAsset = { name: string; url: string; size: number };
export type Release = {
  tag: string;
  name: string;
  published: string;
  url: string;
  highlights: string[];
  assets: ReleaseAsset[];
};

type GitHubRelease = {
  tag_name: string;
  name: string;
  published_at: string;
  html_url: string;
  body?: string;
  assets?: { name: string; browser_download_url: string; size: number }[];
};

/** Pulls up to three plain-text bullet highlights from a GitHub release body. */
export function parseHighlights(body: string | undefined): string[] {
  if (!body) return [];
  const items: string[] = [];
  for (const raw of body.split(/\r?\n/)) {
    const m = raw.match(/^\s*[-*]\s+(.+)$/);
    if (!m) continue;
    const cleaned = m[1]
      .replace(/\[([^\]]+)\]\([^)]+\)/g, "$1")
      .replace(/`([^`]+)`/g, "$1")
      .replace(/\*\*([^*]+)\*\*/g, "$1")
      .replace(/\s+/g, " ")
      .trim();
    if (cleaned.length >= 12 && !/^Full Changelog:/i.test(cleaned)) {
      items.push(cleaned);
      if (items.length >= 3) break;
    }
  }
  return items;
}

async function fromGitHub(): Promise<Release> {
  const signal =
    typeof AbortSignal !== "undefined" && typeof AbortSignal.timeout === "function"
      ? AbortSignal.timeout(5000)
      : undefined;
  const gh = await fetch(`https://api.github.com/repos/${REPO}/releases/latest`, {
    headers: { "User-Agent": "a1edit-site", Accept: "application/vnd.github+json" },
    signal,
  });
  if (!gh.ok) throw new Error(`GitHub answered ${gh.status}`);
  const r = (await gh.json()) as GitHubRelease;
  return {
    tag: r.tag_name,
    name: r.name,
    published: r.published_at,
    url: r.html_url,
    highlights: parseHighlights(r.body),
    assets: (r.assets ?? []).map((a) => ({ name: a.name, url: a.browser_download_url, size: a.size })),
  };
}

function fetchReleaseDeduplicated(): Promise<Release> {
  if (!inFlight) {
    inFlight = fromGitHub().finally(() => {
      inFlight = null;
    });
  }
  return inFlight;
}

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

async function safeCacheDelete(cache: Cache | null, key: Request): Promise<void> {
  if (!cache) return;
  try {
    await cache.delete(key);
  } catch {
    // Ignore transient edge cache delete errors.
  }
}

function jsonResponse(body: Release | { error: string }, status: number, cacheControl: string): Response {
  return new Response(JSON.stringify(body), {
    status,
    headers: {
      "Content-Type": "application/json; charset=utf-8",
      "Cache-Control": cacheControl,
    },
  });
}

async function readStaleFallback(cache: Cache | null, staleKey: Request): Promise<Release | null> {
  if (lastGoodRelease) return lastGoodRelease;
  const staleHit = await safeCacheMatch(cache, staleKey);
  if (!staleHit?.ok) return null;
  try {
    const parsed = (await staleHit.json()) as Release;
    if (parsed && typeof parsed.tag === "string") {
      lastGoodRelease = parsed;
      return parsed;
    }
  } catch {
    // Ignore corrupted stale cache entry.
  }
  return null;
}

/** The release as an HTTP response, served from the edge cache when it can be. */
export async function releaseResponse(): Promise<Response> {
  const cache = edgeCache();
  const key = new Request(CACHE_KEY, { method: "GET" });
  const hit = await safeCacheMatch(cache, key);
  if (hit) return hit;

  const now = Date.now();
  if (lastGoodRelease && now < staleRetryAfter) {
    return jsonResponse(lastGoodRelease, 200, `public, max-age=${NEGATIVE_TTL}`);
  }

  const staleKey = new Request(STALE_CACHE_KEY, { method: "GET" });
  const errorKey = new Request(ERROR_CACHE_KEY, { method: "GET" });

  // Short negative cache prevents hammering GitHub on rate limits or outages
  // when neither the primary cache nor a stale release is available.
  if (now < negativeUntil) {
    return jsonResponse({ error: lastError || "GitHub unavailable" }, 502, "no-store");
  }
  const negHit = await safeCacheMatch(cache, errorKey);
  if (negHit?.ok) {
    let err = "GitHub unavailable";
    try {
      const parsed = (await negHit.json()) as { error?: string };
      if (parsed?.error) err = parsed.error;
    } catch {
      // Ignore malformed sentinel body.
    }
    return jsonResponse({ error: err }, 502, "no-store");
  }

  try {
    const release = await fetchReleaseDeduplicated();
    lastGoodRelease = release;
    staleRetryAfter = 0;
    negativeUntil = 0;
    lastError = "";

    const response = jsonResponse(release, 200, `public, max-age=${TTL}, stale-while-revalidate=60`);
    const staleResponse = jsonResponse(release, 200, `public, max-age=${STALE_TTL}`);
    await Promise.all([
      safeCachePut(cache, key, response.clone()),
      safeCachePut(cache, staleKey, staleResponse),
      safeCacheDelete(cache, errorKey),
    ]);
    return response;
  } catch (e) {
    const msg = String((e as Error)?.message ?? e);
    const stale = await readStaleFallback(cache, staleKey);
    if (stale) {
      staleRetryAfter = Date.now() + NEGATIVE_TTL * 1000;
      const response = jsonResponse(stale, 200, `public, max-age=${NEGATIVE_TTL}`);
      await safeCachePut(cache, key, response.clone());
      return response;
    }

    negativeUntil = Date.now() + NEGATIVE_TTL * 1000;
    lastError = msg;
    const sentinel = jsonResponse({ error: msg }, 200, `public, max-age=${NEGATIVE_TTL}`);
    await safeCachePut(cache, errorKey, sentinel);
    return jsonResponse({ error: msg }, 502, "no-store");
  }
}

/** The release for server rendering, or null when GitHub is unreachable. */
export async function getRelease(): Promise<Release | null> {
  try {
    const r = await releaseResponse();
    return r.ok ? ((await r.json()) as Release) : null;
  } catch {
    return null;
  }
}

export type Platform = "linux" | "windows" | "mac";
export const PLATFORMS: Platform[] = ["linux", "windows", "mac"];
export const PLATFORM_NAME: Record<Platform, string> = { linux: "Linux", windows: "Windows", mac: "macOS" };

export type Build = { suffix: string; label: string; detail: string };
export const BUILDS: Record<Platform, Build[]> = {
  linux: [
    { suffix: "x86_64.AppImage", label: "AppImage", detail: "x86_64" },
    { suffix: "_amd64.deb", label: ".deb", detail: "amd64" },
    { suffix: "aarch64.AppImage", label: "AppImage", detail: "ARM64" },
    { suffix: "_arm64.deb", label: ".deb", detail: "arm64" },
  ],
  windows: [
    { suffix: "windows-x64-setup.exe", label: "Installer", detail: "Windows 10/11 x64" },
    { suffix: "windows-x64.zip", label: "Portable .zip", detail: "Windows 10/11 x64" },
    { suffix: "windows-arm64-setup.exe", label: "Installer", detail: "Windows 11 ARM64" },
    { suffix: "windows-arm64.zip", label: "Portable .zip", detail: "Windows 11 ARM64" },
  ],
  mac: [
    { suffix: "arm64.dmg", label: ".dmg", detail: "Apple Silicon" },
    { suffix: "x86_64.dmg", label: ".dmg", detail: "Intel" },
  ],
};

export function assetFor(release: Release | null | undefined, suffix: string): ReleaseAsset | null {
  return release?.assets.find((a) => a.name.endsWith(suffix)) ?? null;
}

export function platformFromUA(ua: string): Platform | null {
  if (/Android|iPhone|iPad|iPod/i.test(ua)) return null;
  if (/Windows/i.test(ua)) return "windows";
  if (/Mac OS X|Macintosh/i.test(ua)) return "mac";
  if (/Linux|X11|CrOS/i.test(ua)) return "linux";
  return null;
}
