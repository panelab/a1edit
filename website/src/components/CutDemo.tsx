import { useRef, useState, type CSSProperties, type MouseEvent } from "react";

type Clip = { id: number; start: number; len: number; name: string; tone: number };

const START: Clip[] = [
  { id: 1, start: 0, len: 22, name: "Intro", tone: 0 },
  { id: 2, start: 22, len: 34, name: "Interview", tone: 1 },
  { id: 3, start: 56, len: 24, name: "B-roll", tone: 2 },
  { id: 4, start: 80, len: 18, name: "Outro", tone: 0 },
];

type Tool = "razor" | "ripple";

/**
 * A one-track timeline to play with. Razor cuts a clip where it is clicked
 * (in the middle from the keyboard); Ripple Delete removes a clip and slides
 * everything after it left to close the gap.
 */
export function CutDemo() {
  const [clips, setClips] = useState(START);
  const [tool, setTool] = useState<Tool>("razor");
  const next = useRef(10);
  const track = useRef<HTMLDivElement>(null);

  function act(c: Clip, e: MouseEvent<HTMLButtonElement>) {
    if (tool === "ripple") {
      setClips((cs) => cs.filter((x) => x.id !== c.id).map((x) => (x.start > c.start ? { ...x, start: Math.round((x.start - c.len) * 10) / 10 } : x)));
      return;
    }
    const rect = track.current?.getBoundingClientRect();
    // A pointer click cuts under the pointer; Enter or Space (detail 0) cuts in the middle.
    const at = e.detail && rect ? ((e.clientX - rect.left) / rect.width) * 100 : c.start + c.len / 2;
    const left = Math.round((at - c.start) * 10) / 10;
    if (left < 3 || c.len - left < 3) return;
    const a = { ...c, id: next.current++, len: left };
    const b = { ...c, id: next.current++, start: c.start + left, len: c.len - left };
    setClips((cs) => cs.flatMap((x) => (x.id === c.id ? [a, b] : [x])));
  }

  const changed = clips !== START;
  return (
    <figure className="demo">
      <div className="demo-stage">
        <div className="seg" role="group" aria-label="Tool">
          {(["razor", "ripple"] as const).map((t) => (
            <button key={t} type="button" className="seg-btn" aria-pressed={tool === t} onClick={() => setTool(t)}>
              {t === "razor" ? "Razor" : "Ripple Delete"}
            </button>
          ))}
        </div>
        <div className={`cut-track tool-${tool}`} ref={track}>
          {clips.map((c) => (
            <button
              key={c.id}
              type="button"
              className={`cut-clip tone-${c.tone}`}
              style={{ "--s": c.start, "--l": c.len } as CSSProperties}
              onClick={(e) => act(c, e)}
              aria-label={`${c.name}, ${tool === "razor" ? "cut" : "ripple delete"}`}
            >
              <span>{c.name}</span>
            </button>
          ))}
        </div>
        <button type="button" className="demo-reset" onClick={() => setClips(START)} disabled={!changed}>
          Reset
        </button>
      </div>
      <figcaption>
        Pick a tool, then click a clip. <em>Razor</em> cuts where you click; <em>Ripple Delete</em> closes the gap.
      </figcaption>
    </figure>
  );
}
