import { useEffect, useState, useSyncExternalStore } from "react";
import { demo } from "./demo";

const query = "(prefers-reduced-motion: reduce)";

/** True when the visitor asked for less motion. False on the server. */
export function useReducedMotion(): boolean {
  return useSyncExternalStore(
    (cb) => {
      const m = matchMedia(query);
      m.addEventListener("change", cb);
      return () => m.removeEventListener("change", cb);
    },
    () => matchMedia(query).matches,
    () => false,
  );
}

export function useDemo() {
  return useSyncExternalStore(demo.subscribe, demo.get, demo.get);
}

/** Whether the element is at least `ratio` visible. */
export function useInView(ref: React.RefObject<Element | null>, ratio = 0.2, once = false): boolean {
  const [inView, setInView] = useState(false);
  useEffect(() => {
    const el = ref.current;
    if (!el) return;
    const io = new IntersectionObserver(
      ([e]) => {
        const v = e.isIntersecting && e.intersectionRatio >= ratio;
        if (once && v) {
          setInView(true);
          io.disconnect();
        } else if (!once) setInView(v);
      },
      { threshold: [0, ratio, 1] },
    );
    io.observe(el);
    return () => io.disconnect();
  }, [ref, ratio, once]);
  return inView;
}

export function useMounted() {
  const [m, setM] = useState(false);
  useEffect(() => setM(true), []);
  return m;
}
