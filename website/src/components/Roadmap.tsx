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
    when: `${VERSION_TAG} · Dec 19`,
    tone: "now",
    items: [
      "5.1 tracks and up to 8 output channels",
      "VST3 audio plug-ins",
      "A faster timeline: sequence switching 5×, selecting a heavy clip 10×",
      "Nested sequences open on the matching frame",
      "16-bit exports on the GPU",
      "Sharper tracking and Remove Background",
      "Projects open in tabs",
    ],
  },
  {
    key: "next",
    title: "Next",
    tone: "next",
    items: ["AI models on NVIDIA GPUs", "Signed and notarized Windows and macOS builds", "Better AI object masking"],
  },
  {
    key: "later",
    title: "Later",
    tone: "later",
    items: ["More install options, such as Flathub and winget", "More of Premiere’s effects and panels"],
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
