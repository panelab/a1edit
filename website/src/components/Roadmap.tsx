type Stage = { key: string; title: string; when?: string; tone: "now" | "next" | "later"; items: React.ReactNode[] };

const STAGES: Stage[] = [
  {
    key: "released",
    title: "Released",
    when: "v0.2.0 · Dec 2026",
    tone: "now",
    items: ["Multitrack editing and trimming", "Color grading with scopes", "Audio mixer", "Titles", "GPU decoding and export"],
  },
  {
    key: "next",
    title: "Next",
    tone: "next",
    items: [
      "AI object masking and tracking",
      "AI models on NVIDIA GPUs",
      "Smoother timeline dragging",
      <>
        Signed Windows builds <small>Applied to the SignPath Foundation</small>
      </>,
    ],
  },
  {
    key: "later",
    title: "Later",
    tone: "later",
    items: ["5.1 and multichannel audio mixing", "More install options"],
  },
];

export function Roadmap() {
  return (
    <section id="roadmap" className="section" aria-labelledby="road-title">
      <div className="mx-auto max-w-[1080px]">
        <h2 id="road-title" className="h2">
          Roadmap
        </h2>
        <p className="lede mt-4">What A1Edit does today, and what comes next.</p>
        <ol className="road mt-12">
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
      </div>
    </section>
  );
}
