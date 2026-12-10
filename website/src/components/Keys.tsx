import { useEffect, useRef } from "react";
import { demo, KEY_EVENT } from "~/lib/demo";
import { useDemo } from "~/lib/hooks";
import { timecode } from "~/lib/timecode";
import { Slate } from "./Slate";

type Cap = { id: string; k: string; legend: string; w?: number; tone?: "accent" | "rec"; act?: () => void };

const ROWS: Cap[][] = [
  [
    { id: "j", k: "J", legend: "reverse", act: () => demo.api?.shuttle(-1) },
    { id: "k", k: "K", legend: "stop", tone: "accent", act: () => demo.api?.shuttle(0) },
    { id: "l", k: "L", legend: "forward", act: () => demo.api?.shuttle(1) },
    { id: "i", k: "I", legend: "mark in", tone: "rec", act: () => demo.api?.mark("in") },
    { id: "o", k: "O", legend: "mark out", tone: "rec", act: () => demo.api?.mark("out") },
  ],
  [
    { id: ",", k: ",", legend: "insert", act: () => demo.set({ cmd: "Insert" }) },
    { id: ".", k: ".", legend: "overwrite", act: () => demo.set({ cmd: "Overwrite" }) },
    { id: "q", k: "Q", legend: "ripple to prev", act: () => demo.set({ cmd: "Ripple trim to previous edit" }) },
    { id: "w", k: "W", legend: "ripple to next", act: () => demo.set({ cmd: "Ripple trim to next edit" }) },
  ],
  [
    { id: "c", k: "C", legend: "razor", act: () => demo.set({ cmd: "Razor tool" }) },
    { id: "y", k: "Y", legend: "slip", act: () => demo.set({ cmd: "Slip tool" }) },
    { id: "n", k: "N", legend: "roll", act: () => demo.set({ cmd: "Rolling edit tool" }) },
    { id: "ctrl+k", k: "Ctrl K", legend: "add edit", w: 2, act: () => demo.api?.addEdit() },
  ],
  [
    { id: "arrowleft", k: "←", legend: "−1 frame", act: () => demo.api?.step(-1) },
    { id: "space", k: "Space", legend: "play / stop", w: 3.4, act: () => demo.api?.toggle() },
    { id: "arrowright", k: "→", legend: "+1 frame", act: () => demo.api?.step(1) },
  ],
];

export function Keys() {
  const ref = useRef<HTMLDivElement>(null);
  const s = useDemo();

  useEffect(() => {
    const on = (e: Event) => {
      const id = (e as CustomEvent<string>).detail;
      const el = ref.current?.querySelector<HTMLElement>(`[data-cap="${CSS.escape(id)}"]`);
      if (!el) return;
      el.classList.add("down");
      setTimeout(() => el.classList.remove("down"), 150);
    };
    addEventListener(KEY_EVENT, on);
    return () => removeEventListener(KEY_EVENT, on);
  }, []);

  const frame = Math.min(23, Math.floor(s.t * 2));
  return (
    <section id="keys" className="scene" aria-labelledby="keys-title">
      <div className="mx-auto max-w-[1240px] grid gap-14 lg:grid-cols-[1fr_1.15fr] items-center">
        <div>
          <Slate sc={10} label="Keys" />
          <h2 id="keys-title" className="big mt-6">
            Hands on the <span className="serif">keys.</span>
          </h2>
          <p className="lede mt-8">
            Type on this page. The caps press, and they drive the little editor above. Every shortcut in A1Edit can be
            remapped, with layout presets an editor will recognize.
          </p>
          <div className="mt-10 flex items-center gap-4" aria-live="polite">
            <span
              aria-hidden="true"
              className="block w-[120px] aspect-video rounded-md shadow-[0_0_0_1px_rgb(255_255_255/0.12)]"
              style={{ backgroundImage: "url(/media/strip.jpg)", backgroundSize: "2400% 100%", backgroundPosition: `${(frame / 23) * 100}% 0` }}
            />
            <div className="mono text-[13px]">
              <p className="text-blue text-[20px]">{timecode(s.t)}</p>
              <p className="text-mute">
                {s.rate === 0 ? "STOP" : `${s.rate < 0 ? "REV " : ""}${Math.abs(s.rate)}×`}
                {s.cmd ? ` · ${s.cmd}` : ""}
              </p>
            </div>
          </div>
        </div>

        <div ref={ref} className="flex flex-col gap-3.5 items-start" role="group" aria-label="Editing keys">
          {ROWS.map((row, r) => (
            <div key={r} className="flex flex-wrap gap-2.5 sm:gap-3.5 sm:ml-[var(--o)]" style={{ ["--o" as string]: `${r * 18}px` }}>
              {row.map((c) => (
                <button
                  key={c.id}
                  type="button"
                  data-cap={c.id}
                  className={`cap ${c.tone ?? ""}`}
                  style={c.w ? { minWidth: `calc(var(--h) * ${c.w})` } : undefined}
                  onClick={() => c.act?.()}
                  aria-label={`${c.k}: ${c.legend}`}
                >
                  <span className="led" />
                  <b>{c.k}</b>
                  <small>{c.legend}</small>
                </button>
              ))}
            </div>
          ))}
        </div>
      </div>
    </section>
  );
}
