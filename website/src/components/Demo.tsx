import { useEffect, useRef, useState } from "react";
import { parseAsFloat, throttle, useQueryState } from "nuqs";
import { FPS, timecode } from "~/lib/timecode";
import { demo, pressKey, type DemoApi } from "~/lib/demo";
import { useDemo } from "~/lib/hooks";
import { Slate } from "./Slate";

const DUR = 12;
const TITLE_IN = 0.5;
const TITLE_OUT = 3.75;
const CLIPS = [
  { from: 0, to: 4, name: "7187086-hd_1920_1080_24fps.mp4" },
  { from: 4, to: 8, name: "14826859_3840_2160_50fps.mp4" },
  { from: 8, to: 12, name: "8380720-uhd_2560_1440_25fps.mp4" },
];

const pct = (s: number) => `${(s / DUR) * 100}%`;

// Keys the page answers to, mapped to the keycap they press.
function capFor(e: KeyboardEvent): string | null {
  const k = e.key.toLowerCase();
  if (e.ctrlKey && k === "k") return "ctrl+k";
  if (e.ctrlKey || e.metaKey || e.altKey) return null;
  if (k === " ") return "space";
  if (["j", "k", "l", "i", "o", ",", ".", "q", "w", "c", "y", "n", "arrowleft", "arrowright", "home", "end"].includes(k)) return k;
  return null;
}

const NAMES: Record<string, string> = {
  ",": "Insert", ".": "Overwrite", q: "Ripple trim to previous edit", w: "Ripple trim to next edit",
  c: "Razor tool", y: "Slip tool", n: "Rolling edit tool",
};

export function Demo() {
  const root = useRef<HTMLDivElement>(null);
  const video = useRef<HTMLVideoElement>(null);
  const body = useRef<HTMLDivElement>(null);
  const head = useRef<HTMLDivElement>(null);
  const tcEl = useRef<HTMLSpanElement>(null);
  const titleEl = useRef<HTMLDivElement>(null);
  const fadeEl = useRef<HTMLDivElement>(null);
  const wave = useRef<HTMLCanvasElement>(null);
  const state = useDemo();
  const [copied, setCopied] = useState<string | null>(null);
  const [tParam, setTParam] = useQueryState(
    "t",
    parseAsFloat.withOptions({ history: "replace", scroll: false, limitUrlUpdates: throttle(400) }),
  );
  const tParamRef = useRef(tParam);
  const setTRef = useRef(setTParam);
  setTRef.current = setTParam;

  useEffect(() => {
    const v = video.current!;
    const b = body.current!;
    const ph = head.current!;
    let t = 0;
    let rate = 0;
    let last = 0;
    let raf = 0;
    let visible = false;
    let keysVisible = false;

    const paint = () => {
      ph.style.left = pct(t);
      ph.setAttribute("aria-valuenow", t.toFixed(2));
      ph.setAttribute("aria-valuetext", timecode(t));
      if (tcEl.current) tcEl.current.textContent = timecode(t);
      titleEl.current?.classList.toggle("on", t >= TITLE_IN && t < TITLE_OUT);
      const d = Math.abs(t - 8);
      if (fadeEl.current) fadeEl.current.style.opacity = d < 0.3 ? String((1 - d / 0.3) * 0.9) : "0";
      demo.set({ t, rate });
    };
    const writeUrl = () => setTRef.current(t > 0.001 ? Math.round(t * 1000) / 1000 : null);

    const seek = (s: number, write = true) => {
      t = Math.max(0, Math.min(DUR - 1 / FPS, s));
      if (Math.abs(v.currentTime - t) > 0.02) {
        try {
          v.currentTime = t;
        } catch {}
      }
      paint();
      if (write) writeUrl();
    };

    const loop = (now: number) => {
      if (rate === 0) return;
      const dt = (now - last) / 1000;
      last = now;
      if (rate > 0) {
        t = v.currentTime;
        if (v.ended || t >= DUR - 0.04) {
          v.currentTime = 0;
          t = 0;
          v.play().catch(() => {});
        }
        paint();
      } else {
        // Browsers can't play backwards, so reverse shuttle steps by seeking.
        let nt = t + rate * dt;
        if (nt <= 0) {
          nt = 0;
          seek(0);
          setRate(0);
          return;
        }
        seek(nt, false);
      }
      raf = requestAnimationFrame(loop);
    };

    const setRate = (r: number) => {
      rate = r;
      cancelAnimationFrame(raf);
      if (r > 0) {
        v.playbackRate = r;
        if (v.currentTime >= DUR - 0.05) v.currentTime = 0;
        v.play().catch(() => {});
      } else {
        v.pause();
      }
      paint();
      if (r === 0) writeUrl();
      last = performance.now();
      if (r !== 0) raf = requestAnimationFrame(loop);
    };

    const arm = () => {
      if (!demo.get().armed) demo.set({ armed: true });
    };

    const api: DemoApi = {
      shuttle(dir) {
        arm();
        if (dir === 0) return setRate(0);
        const same = Math.sign(rate) === dir;
        setRate(dir * (same ? Math.min(8, Math.abs(rate) * 2) : 1));
        demo.set({ cmd: dir > 0 ? "Shuttle forward" : "Shuttle reverse" });
      },
      step(n) {
        arm();
        setRate(0);
        seek(Math.round(t * FPS + n) / FPS);
      },
      toggle() {
        arm();
        setRate(rate ? 0 : 1);
        demo.set({ cmd: rate ? "Play" : "Stop" });
      },
      seek(s) {
        arm();
        setRate(0);
        seek(s);
      },
      mark(which) {
        arm();
        const s = demo.get();
        if (which === "in") demo.set({ inPt: t, outPt: s.outPt !== null && s.outPt <= t ? null : s.outPt, cmd: "Mark in" });
        else demo.set({ outPt: t, inPt: s.inPt !== null && s.inPt >= t ? null : s.inPt, cmd: "Mark out" });
      },
      addEdit() {
        arm();
        const cuts = demo.get().cuts;
        if (!cuts.some((c) => Math.abs(c - t) < 1 / FPS)) demo.set({ cuts: [...cuts, t].slice(-8) });
        demo.set({ cmd: "Add edit" });
      },
    };
    demo.register(api);

    // Dragging anywhere on the timeline scrubs.
    let dragging = false;
    let wasPlaying = 0;
    const fromPointer = (e: PointerEvent) => {
      const r = b.getBoundingClientRect();
      return ((e.clientX - r.left) / r.width) * DUR;
    };
    const down = (e: PointerEvent) => {
      arm();
      dragging = true;
      wasPlaying = rate;
      if (rate) setRate(0);
      b.setPointerCapture(e.pointerId);
      seek(fromPointer(e), false);
      ph.focus({ preventScroll: true });
    };
    const move = (e: PointerEvent) => {
      if (dragging) seek(fromPointer(e), false);
    };
    const up = () => {
      if (!dragging) return;
      dragging = false;
      writeUrl();
      if (wasPlaying > 0) setRate(wasPlaying);
    };
    b.addEventListener("pointerdown", down);
    b.addEventListener("pointermove", move);
    b.addEventListener("pointerup", up);
    b.addEventListener("pointercancel", up);

    const io = new IntersectionObserver(
      (entries) => {
        for (const e of entries) {
          const on = e.intersectionRatio > 0.3;
          if (e.target === root.current) {
            visible = on;
            if (!on && rate && !keysVisible) setRate(0);
          } else keysVisible = on;
        }
      },
      { threshold: [0, 0.3, 0.6] },
    );
    io.observe(root.current!);
    const keys = document.getElementById("keys");
    if (keys) io.observe(keys);

    const onKey = (e: KeyboardEvent) => {
      const el = document.activeElement as HTMLElement | null;
      if (el && (/INPUT|TEXTAREA|SELECT/.test(el.tagName) || el.isContentEditable)) return;
      const cap = capFor(e);
      if (!cap) return;
      pressKey(cap);
      const focused = !!root.current?.contains(el);
      if (!visible && !keysVisible && !focused) return;
      let handled = true;
      switch (cap) {
        case "l": api.shuttle(1); break;
        case "j": api.shuttle(-1); break;
        case "k": api.shuttle(0); demo.set({ cmd: "Stop" }); break;
        case "arrowright": api.step(e.shiftKey ? 5 : 1); break;
        case "arrowleft": api.step(e.shiftKey ? -5 : -1); break;
        case "home": api.seek(0); break;
        case "end": api.seek(DUR); break;
        case "i": api.mark("in"); break;
        case "o": api.mark("out"); break;
        case "ctrl+k": api.addEdit(); break;
        case "space":
          if (demo.get().armed || focused) api.toggle();
          else handled = false;
          break;
        default:
          demo.set({ cmd: NAMES[cap] ?? "" });
          handled = false;
      }
      if (handled) e.preventDefault();
    };
    addEventListener("keydown", onKey);

    // A shared frame: jump there and bring the editor into view.
    const t0 = tParamRef.current;
    if (t0 !== null && Number.isFinite(t0)) {
      seek(t0, false);
      demo.set({ armed: true });
      requestAnimationFrame(() => root.current?.scrollIntoView({ block: "center" }));
    }
    const onLoaded = () => seek(t, false);
    v.addEventListener("loadeddata", onLoaded);
    paint();

    return () => {
      cancelAnimationFrame(raf);
      demo.register(null);
      io.disconnect();
      removeEventListener("keydown", onKey);
      v.removeEventListener("loadeddata", onLoaded);
      b.removeEventListener("pointerdown", down);
      b.removeEventListener("pointermove", move);
      b.removeEventListener("pointerup", up);
      b.removeEventListener("pointercancel", up);
    };
  }, []);

  // A seeded waveform for the music bed, so it looks the same every visit.
  useEffect(() => {
    const c = wave.current;
    if (!c) return;
    const draw = () => {
      const dpr = Math.min(2, devicePixelRatio || 1);
      const w = c.clientWidth;
      const h = c.clientHeight;
      if (!w) return;
      c.width = w * dpr;
      c.height = h * dpr;
      const g = c.getContext("2d")!;
      g.scale(dpr, dpr);
      let seed = 7;
      const rnd = () => (seed = (seed * 16807) % 2147483647) / 2147483647;
      g.fillStyle = "rgba(150, 235, 180, 0.8)";
      const mid = h / 2 + 5;
      for (let x = 0; x < w; x += 2) {
        const p = x / w;
        const env = 0.35 + 0.45 * Math.abs(Math.sin(p * Math.PI * 5.2)) * (0.6 + 0.4 * Math.sin(p * 31));
        const a = Math.max(1, env * (0.5 + rnd() * 0.5) * (h / 2 - 8));
        g.fillRect(x, mid - a, 1.2, a * 2);
      }
    };
    draw();
    const ro = new ResizeObserver(draw);
    ro.observe(c);
    return () => ro.disconnect();
  }, []);

  const copyLink = async () => {
    const t = demo.get().t;
    const url = new URL(location.href);
    url.search = "";
    url.hash = "";
    if (t > 0) url.searchParams.set("t", String(Math.round(t * 1000) / 1000));
    try {
      await navigator.clipboard.writeText(url.toString());
      setCopied(timecode(t));
    } catch {
      setCopied("failed");
    }
    setTimeout(() => setCopied(null), 2200);
  };

  const rateLabel = state.rate === 0 ? "STOP" : `${state.rate < 0 ? "REV " : ""}${Math.abs(state.rate)}×`;
  const ticks = [];
  for (let s = 0; s <= DUR * 2; s++) ticks.push(s / 2);

  return (
    <section id="try" className="scene" aria-labelledby="try-title">
      <div className="mx-auto max-w-[1240px]">
        <div className="grid gap-8 md:grid-cols-[1.1fr_1fr] md:items-end mb-10 md:mb-14">
          <div>
            <Slate sc={3} label="Try a cut" />
            <h2 id="try-title" className="big mt-6">
              Scrub <span className="serif">it.</span>
            </h2>
          </div>
          <p className="lede">
            Twelve seconds, three clips, one title. Drag across the timeline, or use the keys an editor's hands already
            know: <kbd>J</kbd> <kbd>K</kbd> <kbd>L</kbd> to shuttle (press again for 2×, 4×, 8×), <kbd>←</kbd>{" "}
            <kbd>→</kbd> for a frame, <kbd>I</kbd> <kbd>O</kbd> to mark, <kbd>Ctrl</kbd>+<kbd>K</kbd> to cut.
          </p>
        </div>

        <div ref={root} className="ed">
          <div className="ed-top mono">
            <span>
              Program: <span className="text-ink">Sequence 01</span>
              <span className="hidden sm:inline"> · 1920×1080 · 24 fps</span>
            </span>
            <span className="flex items-center gap-3">
              <span className="hidden md:inline text-ink" aria-live="polite">
                {state.cmd}
              </span>
              <button type="button" className="btn btn-ghost btn-sm" onClick={copyLink}>
                {copied === "failed" ? "Couldn't copy" : copied ? `Copied ${copied}` : "Copy link to this frame"}
              </button>
            </span>
          </div>

          <div className="ed-mon">
            <video ref={video} muted playsInline preload="metadata" poster="/media/poster.webp" aria-label="The demo sequence on the Program monitor">
              <source src="/media/demo-640.mp4" type="video/mp4" media="(max-width: 760px)" />
              <source src="/media/demo.mp4" type="video/mp4" />
            </video>
            <div ref={titleEl} className="ed-title" aria-hidden="true">
              <b>STRIDE</b>
              <span>MORNING MILES / 5 KM</span>
            </div>
            <div ref={fadeEl} className="ed-fade" />
          </div>

          <div className="ed-bar">
            <div className="flex items-center" role="group" aria-label="Transport">
              <button type="button" className="tbtn" aria-label="Go to start" onClick={() => demo.api?.seek(0)}>
                <svg viewBox="0 0 16 16" fill="currentColor"><path d="M3 2h2v12H3zM14 2v12L6 8z" /></svg>
              </button>
              <button type="button" className="tbtn" aria-label="Back one frame" onClick={() => demo.api?.step(-1)}>
                <svg viewBox="0 0 16 16" fill="currentColor"><path d="M11 2v12L3 8z" /></svg>
              </button>
              <button type="button" className="tbtn" aria-label={state.rate ? "Stop" : "Play"} onClick={() => demo.api?.toggle()}>
                {state.rate ? (
                  <svg viewBox="0 0 16 16" fill="currentColor"><path d="M4 2h3v12H4zM9 2h3v12H9z" /></svg>
                ) : (
                  <svg viewBox="0 0 16 16" fill="currentColor"><path d="M4 2v12l10-6z" /></svg>
                )}
              </button>
              <button type="button" className="tbtn" aria-label="Forward one frame" onClick={() => demo.api?.step(1)}>
                <svg viewBox="0 0 16 16" fill="currentColor"><path d="M5 2v12l8-6z" /></svg>
              </button>
              <button type="button" className="tbtn" aria-label="Go to end" onClick={() => demo.api?.seek(DUR)}>
                <svg viewBox="0 0 16 16" fill="currentColor"><path d="M11 2h2v12h-2zM2 2v12l8-6z" /></svg>
              </button>
            </div>
            <span ref={tcEl} className="ed-tc mono">00:00:00:00</span>
            <span className="ed-rate mono">{rateLabel}</span>
            <div className="flex items-center gap-1 ml-auto">
              <button type="button" className="btn btn-ghost btn-sm" onClick={() => demo.api?.mark("in")}>
                Mark in
              </button>
              <button type="button" className="btn btn-ghost btn-sm" onClick={() => demo.api?.mark("out")}>
                Mark out
              </button>
            </div>
          </div>

          <div className="ed-tl">
            <div className="tl-grid">
              <div aria-hidden="true">
                <div className="tl-lab" style={{ height: 26 }} />
                <div className="tl-lab" style={{ height: 38 }}>V2</div>
                <div className="tl-lab" style={{ height: 52 }}>V1</div>
                <div className="tl-lab" style={{ height: 50 }}>A1</div>
              </div>
              <div ref={body} className="tl-body">
                <div className="tl-ruler" aria-hidden="true">
                  {ticks.map((s) => (
                    <i key={s} className={s % 2 === 0 ? "M" : ""} style={{ left: pct(s) }} />
                  ))}
                  {ticks
                    .filter((s) => s % 2 === 0 && s < DUR)
                    .map((s) => (
                      <b key={`l${s}`} style={{ left: pct(s) }}>
                        00:{String(s).padStart(2, "0")}
                      </b>
                    ))}
                  {(state.inPt !== null || state.outPt !== null) && (
                    <span
                      className={`tl-mark ${state.inPt !== null ? "has-in" : ""} ${state.outPt !== null ? "has-out" : ""}`}
                      style={{ left: pct(state.inPt ?? 0), width: pct((state.outPt ?? DUR) - (state.inPt ?? 0)) }}
                    />
                  )}
                </div>
                <div className="tl-track" aria-hidden="true">
                  <div className="clip title" style={{ left: pct(TITLE_IN), width: pct(TITLE_OUT - TITLE_IN) }}>
                    STRIDE
                  </div>
                </div>
                <div className="tl-track v1" aria-hidden="true">
                  {CLIPS.map((c, i) => (
                    <div key={c.name} className="clip video" style={{ left: pct(c.from), width: `calc(${pct(c.to - c.from)} - 2px)` }}>
                      <span className="name">{c.name}</span>
                      <span className="strip" style={{ backgroundPosition: `${i * 50}% 0` }} />
                    </div>
                  ))}
                  {state.cuts.map((c) => (
                    <span key={c} className="tl-cut" style={{ left: pct(c) }} />
                  ))}
                </div>
                <div className="tl-track a1" aria-hidden="true">
                  <div className="clip audio" style={{ left: 0, width: "100%" }}>
                    <span className="name">music-bed.wav</span>
                    <canvas ref={wave} />
                  </div>
                </div>
                <div
                  ref={head}
                  className="playhead"
                  role="slider"
                  tabIndex={0}
                  aria-label="Playhead"
                  aria-valuemin={0}
                  aria-valuemax={DUR}
                  aria-valuenow={0}
                  aria-valuetext="00:00:00:00"
                  style={{ left: 0 }}
                />
              </div>
            </div>
          </div>
        </div>
        <p className={`ed-hint mt-4 ${state.armed ? "used" : ""}`}>
          {state.armed ? "Space plays and stops now. " : "Click the timeline once and Space will play and stop. "}
          The frame you stop on lands in the address bar.
        </p>
      </div>
    </section>
  );
}
