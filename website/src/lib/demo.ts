// Shared state for the little editor, so the keyboard section can drive it.

export type DemoState = {
  t: number;
  rate: number;
  inPt: number | null;
  outPt: number | null;
  cuts: number[];
  armed: boolean;
  cmd: string;
};
export type DemoApi = {
  shuttle(dir: -1 | 0 | 1): void;
  step(frames: number): void;
  toggle(): void;
  seek(t: number): void;
  mark(which: "in" | "out"): void;
  addEdit(): void;
};

let state: DemoState = { t: 0, rate: 0, inPt: null, outPt: null, cuts: [], armed: false, cmd: "" };
const listeners = new Set<() => void>();
let api: DemoApi | null = null;

export const demo = {
  get: () => state,
  set(patch: Partial<DemoState>) {
    state = { ...state, ...patch };
    for (const l of listeners) l();
  },
  subscribe(fn: () => void) {
    listeners.add(fn);
    return () => void listeners.delete(fn);
  },
  register(a: DemoApi | null) {
    api = a;
  },
  get api() {
    return api;
  },
};

/** Fired for every key the page reacts to, so keycaps can press. */
export const KEY_EVENT = "a1:key";
export function pressKey(id: string) {
  window.dispatchEvent(new CustomEvent(KEY_EVENT, { detail: id }));
}
