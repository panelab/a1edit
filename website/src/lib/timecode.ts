export const FPS = 24;

/** SMPTE timecode, non-drop, at 24 fps. */
export function timecode(seconds: number, fps = FPS): string {
  const f = Math.max(0, Math.floor(seconds * fps + 1e-6));
  const ff = f % fps;
  const s = Math.floor(f / fps);
  const p = (n: number) => String(n).padStart(2, "0");
  return `${p(Math.floor(s / 3600))}:${p(Math.floor(s / 60) % 60)}:${p(s % 60)}:${p(ff)}`;
}
