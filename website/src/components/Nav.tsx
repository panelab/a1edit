import { useEffect } from "react";
import { Wordmark } from "./Logo";
import { useReducedMotion } from "~/lib/hooks";

export function Nav({ downloadHref }: { downloadHref: string }) {
  const reduced = useReducedMotion();

  // Smooth scrolling, only for visitors who haven't asked for less motion.
  useEffect(() => {
    if (reduced) return;
    let lenis: { destroy(): void } | null = null;
    let dead = false;
    import("lenis").then(({ default: Lenis }) => {
      if (!dead) lenis = new Lenis({ autoRaf: true, anchors: true, lerp: 0.14 });
    });
    return () => {
      dead = true;
      lenis?.destroy();
    };
  }, [reduced]);

  return (
    <header className="nav">
      <div className="nav-inner">
        <a href="/" aria-label="A1Edit home">
          <Wordmark />
        </a>
        <nav className="flex items-center gap-1 sm:gap-2" aria-label="Primary">
          <a className="nav-link hidden sm:inline-flex" href="https://github.com/panelab/a1edit/blob/master/CHANGELOG.md">
            Changelog
          </a>
          <a className="nav-link" href="https://github.com/panelab/a1edit">
            GitHub
          </a>
          <span className="hidden sm:block w-px h-4 bg-white/10 mx-2" aria-hidden="true" />
          <a className="btn btn-primary btn-sm" href={downloadHref}>
            Download
          </a>
        </nav>
      </div>
    </header>
  );
}
