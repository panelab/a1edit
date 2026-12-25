// The latest GitHub release, trimmed to what the download buttons need and
// cached at the edge for ten minutes.

export const REPO = "panelab/a1edit";
export const RELEASES_URL = `https://github.com/${REPO}/releases/latest`;
const TTL = 180;
const CACHE_KEY = "https://a1edit.app/api/release";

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
  const gh = await fetch(`https://api.github.com/repos/${REPO}/releases/latest`, {
    headers: { "User-Agent": "a1edit-site", Accept: "application/vnd.github+json" },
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

function edgeCache(): Cache | null {
  const c = (globalThis as { caches?: CacheStorage & { default?: Cache } }).caches;
  return c?.default ?? null;
}

/** The release as an HTTP response, served from the edge cache when it can be. */
export async function releaseResponse(): Promise<Response> {
  const cache = edgeCache();
  const key = new Request(CACHE_KEY, { method: "GET" });
  const hit = await cache?.match(key);
  if (hit) return hit;

  let body: Release | { error: string };
  let status = 200;
  try {
    body = await fromGitHub();
  } catch (e) {
    status = 502;
    body = { error: String((e as Error).message ?? e) };
  }
  const response = new Response(JSON.stringify(body), {
    status,
    headers: {
      "Content-Type": "application/json; charset=utf-8",
      "Cache-Control": status === 200 ? `public, max-age=${TTL}, stale-while-revalidate=60` : "no-store",
    },
  });
  if (status === 200 && cache) await cache.put(key, response.clone());
  return response;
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
