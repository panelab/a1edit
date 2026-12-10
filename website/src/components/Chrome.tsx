import { useEffect, useRef, useState } from "react";
import { SCENES } from "./scenes";
import { timecode } from "~/lib/timecode";
import { useReducedMotion } from "~/lib/hooks";

/**
 * The fixed frame around the page: a header that reads the scroll position
 * as timecode (one pixel is one frame), the current scene and take, and a
 * rail at the bottom that shows the page as a sequence with a playhead.
 */
export function Chrome({ downloadLabel }: { downloadLabel: string }) {
  const tcRef = useRef<HTMLElement>(null);
  const headRef = useRef<HTMLDivElement>(null);
  const barRef = useRef<HTMLElement>(null);
  const [active, setActive] = useState(0);
  const [takes, setTakes] = useState<number[]>(() => SCENES.map((_, i) => (i === 0 ? 1 : 0)));
  const [weights, setWeights] = useState<number[]>(() => SCENES.map(() => 1));
  const reduced = useReducedMotion();

  // Smooth scrolling, only for visitors who haven't asked for less motion.
  useEffect(() => {
    if (reduced) return;
    let lenis: { destroy(): void } | null = null;
    let dead = false;
    import("lenis").then(({ default: Lenis }) => {
      if (dead) return;
      lenis = new Lenis({ autoRaf: true, anchors: { offset: 0 }, lerp: 0.12 });
    });
    return () => {
      dead = true;
      lenis?.destroy();
    };
  }, [reduced]);

  useEffect(() => {
    let tops: number[] = [];
    let total = 1;
    const measure = () => {
      const els = SCENES.map((s) => document.getElementById(s.id));
      tops = els.map((el) => (el ? el.getBoundingClientRect().top + scrollY : 0));
      total = Math.max(1, document.documentElement.scrollHeight - innerHeight);
      const h = els.map((el) => (el ? el.offsetHeight : 1));
      setWeights(h);
    };
    let last = -1;
    let queued = false;
    const update = () => {
      queued = false;
      const y = scrollY;
      if (tcRef.current) tcRef.current.textContent = timecode(y / 24);
      if (headRef.current) headRef.current.style.transform = `translateX(${(y / total) * (headRef.current.parentElement!.clientWidth - 2)}px)`;
      barRef.current?.classList.toggle("solid", y > 40);
      const probe = y + innerHeight * 0.4;
      let i = 0;
      for (let k = 0; k < tops.length; k++) if (tops[k] <= probe) i = k;
      if (i !== last) {
        if (last !== -1) setTakes((t) => t.map((n, k) => (k === i ? n + 1 : n)));
        last = i;
        setActive(i);
      }
    };
    const onScroll = () => {
      if (!queued) {
        queued = true;
        requestAnimationFrame(update);
      }
    };
    measure();
    update();
    const ro = new ResizeObserver(() => {
      measure();
      update();
    });
    ro.observe(document.body);
    addEventListener("scroll", onScroll, { passive: true });
    return () => {
      ro.disconnect();
      removeEventListener("scroll", onScroll);
    };
  }, []);

  const sc = String(active + 1).padStart(2, "0");
  return (
    <>
      <header ref={barRef} className="chrome">
        <a href="#top" className="flex items-center gap-2.5 justify-self-start" aria-label="A1Edit, back to the top">
          <img src="/icon.svg" width={30} height={30} alt="" />
          <span className="font-semibold tracking-tight text-[17px]">A1Edit</span>
        </a>
        <div className="chrome-tc mono" aria-hidden="true">
          <span className="hidden sm:inline">
            SC <b>{sc}</b> / TAKE <b>{Math.max(1, takes[active])}</b>
          </span>
          <span className="hidden sm:inline text-dim">·</span>
          <b ref={tcRef}>00:00:00:00</b>
        </div>
        <nav className="flex items-center gap-2 justify-self-end" aria-label="Primary">
          <a className="btn btn-ghost btn-sm hidden md:inline-flex" href="https://github.com/panelab/a1edit">
            GitHub
          </a>
          <a className="btn btn-primary btn-sm" href="#download">
            <span className="hidden sm:inline">{downloadLabel}</span>
            <span className="sm:hidden">Download</span>
          </a>
        </nav>
      </header>
      <nav className="rail hidden md:flex" aria-label="Scenes">
        {SCENES.map((s, i) => (
          <a
            key={s.id}
            href={`#${s.id}`}
            className={i === active ? "on" : ""}
            style={{ ["--w" as string]: weights[i] }}
            aria-current={i === active ? "true" : undefined}
          >
            <span>
              {String(i + 1).padStart(2, "0")} {s.label}
            </span>
          </a>
        ))}
        <div ref={headRef} className="rail-head" aria-hidden="true" />
      </nav>
    </>
  );
}
