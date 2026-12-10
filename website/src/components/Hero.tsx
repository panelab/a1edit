import { useEffect, useState } from "react";
import { useReducedMotion } from "~/lib/hooks";
import { GlyphStage } from "./Glyphs";

export type PrimaryDownload = { label: string; href: string; note: string };

const WORDS = ["stories", "vlogs", "films", "ideas", "edits"];

export function Hero({ primary }: { primary: PrimaryDownload }) {
  const reduced = useReducedMotion();
  const [i, setI] = useState(0);

  useEffect(() => {
    if (reduced) return;
    const id = setInterval(() => setI((n) => (n + 1) % WORDS.length), 2400);
    return () => clearInterval(id);
  }, [reduced]);

  return (
    <section id="top" className="hero" aria-labelledby="hero-title">
      <h1 id="hero-title" className="hero-title">
        <span className="sr-only">Stories, vlogs, films and ideas, edited freely.</span>
        <span className="hero-word" aria-hidden="true">
          <span key={WORDS[i]} className={reduced ? "" : "word-in"}>
            {WORDS[i]}
          </span>
        </span>
        <span className="block" aria-hidden="true">
          edited freely.
        </span>
      </h1>
      <p className="hero-sub">
        A1Edit is the open-source alternative to the editor you use now: <span className="free">free</span>, with no
        account and no subscription.
      </p>
      <div className="flex flex-col items-center gap-3 mt-9">
        <a className="btn btn-primary btn-lg" href={primary.href}>
          <svg viewBox="0 0 20 20" width="18" height="18" aria-hidden="true" fill="none" stroke="currentColor" strokeWidth="1.8" strokeLinecap="round" strokeLinejoin="round">
            <path d="M10 3v9.5M6 9l4 4 4-4M4 15.5h12" />
          </svg>
          {primary.label}
        </a>
        <p className="text-[14px] text-mute">{primary.note}</p>
      </div>
      <GlyphStage />
    </section>
  );
}
