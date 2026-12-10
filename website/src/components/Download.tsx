import { useRef } from "react";
import { parseAsStringLiteral, useQueryState } from "nuqs";
import { BUILDS, PLATFORMS, PLATFORM_NAME, RELEASES_URL, assetFor, type Platform, type Release } from "~/lib/release";
import { Label } from "./Label";

const NOTES: Record<Platform, React.ReactNode> = {
  linux: (
    <>
      AppImage: <code className="mono text-ink">chmod +x A1Edit-*.AppImage</code>, then run it. On Arch, run <code className="mono text-ink">bin/install</code>.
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
    <section id="download" className="scene" aria-labelledby="dl-title">
      <div className="mx-auto max-w-[1080px] grid gap-14 lg:grid-cols-[1fr_1.2fr]">
        <div>
          <Label>SC 03 · Download</Label>
          <h2 id="dl-title" className="big mt-6">
            Take the <span className="soft">current cut.</span>
          </h2>
          <p className="lede mt-8">
            Free and MIT licensed, no account.{" "}
            {release ? (
              <>
                Current release <b>{release.tag}</b>, {date(release.published)}.
              </>
            ) : (
              <>
                Current release <b>v0.2.0</b>, 4 Dec 2026.
              </>
            )}
          </p>
          <p className="fine mt-6 flex flex-wrap gap-x-5 gap-y-2">
            <a className="underline underline-offset-4 hover:text-ink" href={sums?.url ?? RELEASES_URL}>
              SHA-256 checksums
            </a>
            <a className="underline underline-offset-4 hover:text-ink" href={release?.url ?? RELEASES_URL}>
              Release notes
            </a>
            <a className="underline underline-offset-4 hover:text-ink" href="https://github.com/panelab/a1edit/blob/master/CHANGELOG.md">
              Changelog
            </a>
            <a className="underline underline-offset-4 hover:text-ink" href="https://github.com/panelab/a1edit">
              Source on GitHub
            </a>
          </p>
          <p className="fine mt-4" id="code-signing">
            Code signing: Windows releases are to be signed through the{" "}
            <a className="underline underline-offset-4 hover:text-ink" href="https://signpath.org">
              SignPath Foundation
            </a>
            . Free code signing provided by{" "}
            <a className="underline underline-offset-4 hover:text-ink" href="https://signpath.io">
              SignPath.io
            </a>
            , certificate by SignPath Foundation. Until the first signed release, SmartScreen still shows a warning.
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
            <div key={p} role="tabpanel" id={`panel-${p}`} aria-labelledby={`tab-${p}`} hidden={platform !== p} className="mt-8">
              <ul>
                {BUILDS[p].map((b, i) => {
                  const a = assetFor(release, b.suffix);
                  return (
                    <li key={b.suffix} className="dl-row">
                      <div>
                        <p className="text-[20px] font-semibold tracking-tight">
                          {b.label} <span className="text-mute font-normal">{b.detail}</span>
                        </p>
                        <p className="mono text-[11px] text-mute mt-1">{a ? `${a.name} · ${mb(a.size)}` : `*${b.suffix}`}</p>
                      </div>
                      <a className={`btn ${i === 0 ? "btn-primary" : "btn-ghost"} btn-sm`} href={a?.url ?? RELEASES_URL}>
                        {i === 0 && <span className="bar" aria-hidden="true" />}
                        Download<span className="sr-only"> {b.label} for {b.detail}</span>
                      </a>
                    </li>
                  );
                })}
              </ul>
              <p className="fine mt-6">{NOTES[p]}</p>
            </div>
          ))}
        </div>
      </div>
    </section>
  );
}
