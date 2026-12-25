import { RELEASE_DATE, VERSION_TAG } from "~/lib/version";
import { RELEASES_URL, type Release } from "~/lib/release";

type Stage = {
  key: string;
  title: string;
  when?: string;
  tone: "done" | "now" | "next" | "later";
  items: React.ReactNode[];
  link?: { label: string; href: string };
};

const CURATED_LATEST = [
  "Much faster project opening with persistent probe caching and per-file timeouts",
  "Cancel button and Escape shortcut so project loading never locks the window",
  "Full backward and forward project compatibility across versions, including legacy .pcro files",
];

const shortDate = (iso: string) =>
  new Date(iso).toLocaleDateString("en-US", { month: "short", day: "numeric", timeZone: "UTC" });

export function Roadmap({ release }: { release?: Release | null }) {
  const liveTag = release?.tag ?? VERSION_TAG;
  const liveWhen = release?.published ? shortDate(release.published) : shortDate(RELEASE_DATE);
  // Automatically show live GitHub release highlights if a newer release shipped
  // ahead of a website redeploy; otherwise show the curated highlights for VERSION_TAG.
  const latestItems =
    liveTag !== VERSION_TAG && release?.highlights && release.highlights.length > 0
      ? release.highlights
      : CURATED_LATEST;

  const stages: Stage[] = [
    {
      key: "released",
      title: "Released",
      when: "v0.0.1 – v0.0.9 · Dec 12–23",
      tone: "done",
      items: [
        "Multitrack editing, trimming, nested sequences and multi-project tabs",
        "Color Studio with scopes, LUTs and HDR tone mapping",
        "Audio Track/Clip mixers, VST3 & OpenFX plug-ins and Graphics Studio",
        "GPU decoding & export, plus headless CLI and MCP server",
        "One-line installs, Homebrew, Scoop, AUR and Flatpak",
      ],
    },
    {
      key: "now",
      title: "Latest release",
      when: `${liveTag} · ${liveWhen}`,
      tone: "now",
      items: latestItems,
      link: { label: `Release notes for ${liveTag}`, href: release?.url ?? RELEASES_URL },
    },
    {
      key: "next",
      title: "Next",
      tone: "next",
      items: ["Signed and notarized Windows and macOS builds", "Better AI object masking and faster proxy workflows"],
    },
    {
      key: "later",
      title: "Later",
      tone: "later",
      items: ["winget (submitted, in review) and Flathub", "More effects and collaborative panels"],
    },
  ];

  return (
    <section id="roadmap" className="section wide" aria-labelledby="road-title">
      <p className="eyebrow eyebrow-blue">Roadmap</p>
      <h2 id="road-title" className="h2">
        What comes next?
      </h2>
      <p className="lede">What shipped first, what the latest release added, and what comes after.</p>
      <ol className="road">
        {stages.map((s) => (
          <li key={s.key} className={`road-card ${s.tone}`}>
            <div className="road-head">
              <h3 className="pill">
                <i aria-hidden="true" />
                {s.title}
              </h3>
              {s.when && <span className="road-when">{s.when}</span>}
            </div>
            <ul className="road-list">
              {s.items.map((it, i) => (
                <li key={i}>{it}</li>
              ))}
            </ul>
            {s.link && (
              <p className="fine mt-4">
                <a className="link" href={s.link.href}>
                  {s.link.label}
                </a>
              </p>
            )}
          </li>
        ))}
      </ol>
    </section>
  );
}
