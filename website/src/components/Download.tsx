import { useRef } from "react";
import { parseAsStringLiteral, useQueryState } from "nuqs";
import { RELEASE_DATE_LABEL, VERSION_TAG } from "~/lib/version";
import { BUILDS, PLATFORMS, PLATFORM_NAME, RELEASES_URL, assetFor, type Platform, type Release } from "~/lib/release";

const NOTES: Record<Platform, React.ReactNode> = {
  linux: (
    <>
      AppImage: <code className="cmd">chmod +x A1Edit-*.AppImage</code>, then run it. Debian and Ubuntu:{" "}
      <code className="cmd">sudo apt install ./a1edit_*.deb</code>.
    </>
  ),
  windows: (
    <>
      The installer isn't code-signed yet, so SmartScreen will stop it the first time. Choose <b>More info</b>, then{" "}
      <b>Run anyway</b>. Windows 10 and 11, x64.
    </>
  ),
  mac: (
    <>
      The app isn't notarized yet. The first time, right-click it in Applications and choose <b>Open</b>. Builds for Apple
      Silicon and Intel.
    </>
  ),
};

// One-line installs; each checks the download against the release's SHA-256 sums.
const RAW = "https://raw.githubusercontent.com/panelab/a1edit/master";
const COMMANDS: Record<Platform, { label: string; cmd: string }[]> = {
  linux: [
    { label: "Any distribution", cmd: `curl -fsSL ${RAW}/install.sh | sh` },
    { label: "Arch Linux (AUR)", cmd: "yay -S a1edit-bin" },
  ],
  windows: [
    { label: "PowerShell", cmd: `irm ${RAW}/install.ps1 | iex` },
    { label: "Scoop", cmd: "scoop bucket add a1edit https://github.com/panelab/scoop-bucket; scoop install a1edit/a1edit" },
  ],
  mac: [
    { label: "Homebrew", cmd: "brew install --cask panelab/tap/a1edit" },
    { label: "Terminal", cmd: `curl -fsSL ${RAW}/install.sh | sh` },
  ],
};

const mb = (b: number) => `${Math.round(b / 1048576)} MB`;
const date = (iso: string) => new Date(iso).toLocaleDateString("en-GB", { day: "numeric", month: "short", year: "numeric", timeZone: "UTC" });

export function Download({ release, detected }: { release: Release | null; detected: Platform | null }) {
  const [platform, setPlatform] = useQueryState(
    "platform",
    parseAsStringLiteral(PLATFORMS).withDefault(detected ?? "linux").withOptions({ history: "replace", scroll: false }),
  );
  const tabs = useRef<(HTMLButtonElement | null)[]>([]);
  const sums = assetFor(release, "SHA256SUMS.txt");

  const onKey = (e: React.KeyboardEvent, i: number) => {
    const d = e.key === "ArrowRight" ? 1 : e.key === "ArrowLeft" ? -1 : 0;
    if (!d) return;
    e.preventDefault();
    const n = (i + d + PLATFORMS.length) % PLATFORMS.length;
    setPlatform(PLATFORMS[n]);
    tabs.current[n]?.focus();
  };

  return (
    <section id="download" className="section" aria-labelledby="dl-title">
      <div className="grid gap-10">
        <div>
          <p className="eyebrow">Download</p>
          <h2 id="dl-title" className="h2">
            Get A1Edit
          </h2>
          <p className="lede">
            Free and MIT licensed, no account.{" "}
            {release ? (
              <>
                Current release <b>{release.tag}</b>, {date(release.published)}.
              </>
            ) : (
              <>
                Current release <b>{VERSION_TAG}</b>, {RELEASE_DATE_LABEL}.
              </>
            )}
          </p>
          <p className="fine mt-6 flex flex-wrap gap-x-5 gap-y-2">
            <a className="link" href={sums?.url ?? RELEASES_URL}>
              SHA-256 checksums
            </a>
            <a className="link" href={release?.url ?? RELEASES_URL}>
              Release notes
            </a>
            <a className="link" href="https://github.com/panelab/a1edit/blob/master/CHANGELOG.md">
              Changelog
            </a>
            <a className="link" href="https://github.com/panelab/a1edit">
              Source on GitHub
            </a>
          </p>
        </div>

        <div>
          <div className="tabs" role="tablist" aria-label="Platform">
            {PLATFORMS.map((p, i) => (
              <button
                key={p}
                ref={(el) => {
                  tabs.current[i] = el;
                }}
                type="button"
                role="tab"
                id={`tab-${p}`}
                aria-selected={platform === p}
                aria-controls={`panel-${p}`}
                tabIndex={platform === p ? 0 : -1}
                className="tab"
                onClick={() => setPlatform(p)}
                onKeyDown={(e) => onKey(e, i)}
              >
                {PLATFORM_NAME[p]}
                {detected === p && <span className="sr-only"> (detected)</span>}
              </button>
            ))}
          </div>

          {PLATFORMS.map((p) => (
            <div key={p} role="tabpanel" id={`panel-${p}`} aria-labelledby={`tab-${p}`} hidden={platform !== p} >
              <ul className="dl-card">
                {BUILDS[p].map((b, i) => {
                  const a = assetFor(release, b.suffix);
                  return (
                    <li key={b.suffix} className="dl-row">
                      <div>
                        <p className="text-[18px] font-semibold tracking-tight">
                          {b.label} <span className="text-mute font-normal">{b.detail}</span>
                        </p>
                        <p className="mono text-[12px] text-mute mt-0.5">
                          {a ? (
                            <>
                              {a.name}
                              <span className="hidden sm:inline"> · </span>
                              <span className="block sm:inline">{mb(a.size)}</span>
                            </>
                          ) : (
                            `*${b.suffix}`
                          )}
                        </p>
                      </div>
                      <a className={`btn ${i === 0 ? "btn-primary" : "btn-ghost"} btn-sm`} href={a?.url ?? RELEASES_URL}>
                        Download<span className="sr-only"> {b.label} for {b.detail}</span>
                      </a>
                    </li>
                  );
                })}
              </ul>
              <p className="fine mt-5">{NOTES[p]}</p>
              <h3 className="text-[15px] font-semibold mt-8">Or install from a terminal</h3>
              <dl className="mt-3 grid gap-3">
                {COMMANDS[p].map((c) => (
                  <div key={c.label}>
                    <dt className="fine">{c.label}</dt>
                    <dd className="mt-1">
                      <code className="cmd block overflow-x-auto whitespace-pre select-all">{c.cmd}</code>
                    </dd>
                  </div>
                ))}
              </dl>
            </div>
          ))}
        </div>
      </div>
    </section>
  );
}
