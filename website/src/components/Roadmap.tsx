import { VERSION_TAG } from "~/lib/version";

type Stage = { key: string; title: string; when?: string; tone: "done" | "now" | "next" | "later"; items: React.ReactNode[] };

const STAGES: Stage[] = [
  {
    key: "released",
    title: "Released",
    when: "v0.0.1 and v0.0.2 · Dec 12-13",
    tone: "done",
    items: [
      "Multitrack editing and trimming",
      "Color grading with scopes",
      "Audio mixer and titles",
      "GPU decoding and export",
      "One-line installs, Homebrew, Scoop and AUR",
    ],
  },
  {
    key: "now",
    title: "Latest release",
    when: `${VERSION_TAG} · Dec 21`,
    tone: "now",
    items: [
      "Timeline labels and thumbnails stay in proportion during zoom",
      "Separate undo history and crash recovery for each project tab",
      "Safer export replacement and backup handling",
    ],
  },
  {
    key: "next",
    title: "Next",
    tone: "next",
    items: ["Signed and notarized Windows and macOS builds", "Better AI object masking"],
  },
  {
    key: "later",
    title: "Later",
    tone: "later",
    items: ["winget (submitted, in review) and Flathub", "More of Premiere’s effects and panels"],
  },
];

export function Roadmap() {
  return (
    <section id="roadmap" className="section wide" aria-labelledby="road-title">
              <p className="eyebrow eyebrow-blue">Roadmap</p>
        <h2 id="road-title" className="h2">
          What comes next?
        </h2>
        <p className="lede">What shipped first, what the latest release added, and what comes after.</p>
        <ol className="road">
          {STAGES.map((s) => (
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
            </li>
          ))}
        </ol>
    </section>
  );
}
