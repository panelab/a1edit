import { useEffect, useRef, useState } from "react";
import { useInView, useReducedMotion } from "~/lib/hooks";
import { Slate } from "./Slate";

const SCRIPT: { kind: "cmd" | "note"; text: string }[] = [
  { kind: "note", text: "# no display needed. every command takes --json and exits 1 on failure" },
  { kind: "cmd", text: "a1edit new cut.a1edit intro.mp4 main.mp4" },
  { kind: "cmd", text: "a1edit frame cut.a1edit 00:00:01:00 frame.png" },
  { kind: "cmd", text: "a1edit export cut.a1edit cut.mp4 --preset h264_nvenc" },
  { kind: "note", text: "# teach your coding agent to drive it" },
  { kind: "cmd", text: "a1edit skill install" },
];
const FULL = SCRIPT.reduce((n, l) => n + l.text.length + 1, 0);

export function Cli() {
  const ref = useRef<HTMLDivElement>(null);
  const seen = useInView(ref, 0.35, true);
  const reduced = useReducedMotion();
  const [n, setN] = useState(0);

  useEffect(() => {
    if (!seen) return;
    if (reduced) return setN(FULL);
    let i = 0;
    let timer = 0;
    const tick = () => {
      i++;
      setN(i);
      if (i >= FULL) return;
      // Commands type at a hand's pace, comments appear a little faster, lines pause.
      let pos = i;
      let line = SCRIPT[0];
      for (const l of SCRIPT) {
        if (pos <= l.text.length) {
          line = l;
          break;
        }
        pos -= l.text.length + 1;
      }
      const end = pos === line.text.length;
      timer = window.setTimeout(tick, end ? 520 : line.kind === "note" ? 14 : 34 + Math.random() * 40);
    };
    timer = window.setTimeout(tick, 400);
    return () => clearTimeout(timer);
  }, [seen, reduced]);

  let left = n;
  const lines = SCRIPT.map((l) => {
    const shown = Math.max(0, Math.min(l.text.length, left));
    const started = left > 0;
    left -= l.text.length + 1;
    return { ...l, shown: l.text.slice(0, shown), started };
  });

  return (
    <section id="cli" className="scene" aria-labelledby="cli-title">
      <div className="mx-auto max-w-[1240px] grid gap-12 lg:grid-cols-[1.35fr_1fr] items-center">
        <div ref={ref} className="term order-2 lg:order-1">
          <div className="term-top" aria-hidden="true">
            <i />
            <i />
            <i />
            <span className="ml-3">~/films/stride · zsh</span>
          </div>
          <pre aria-label="Example A1Edit commands">
            {lines
              .filter((l) => l.started)
              .map((l, i, all) => (
                <span key={i} className="block">
                  {l.kind === "cmd" ? <span className="p">$ </span> : null}
                  <span className={l.kind === "note" ? "c" : ""}>{l.shown}</span>
                  {i === all.length - 1 && <span className="caret" aria-hidden="true" />}
                </span>
              ))}
            {n === 0 && <span className="caret" aria-hidden="true" />}
          </pre>
          <ul className="sr-only">
            {SCRIPT.filter((l) => l.kind === "cmd").map((l) => (
              <li key={l.text}>{l.text}</li>
            ))}
          </ul>
        </div>
        <div className="order-1 lg:order-2">
          <Slate sc={11} label="CLI" />
          <h2 id="cli-title" className="big mt-6">
            Cut from a <span className="serif">shell.</span>
          </h2>
          <p className="lede mt-8">
            Every command runs headless, speaks <code className="mono text-ink">--json</code> and exits 1 when something
            fails. Script a batch of exports, grab a frame for a thumbnail, or hand the whole thing to an agent.
          </p>
        </div>
      </div>
    </section>
  );
}
