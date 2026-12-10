/** A seeded waveform as an SVG path in a 0..w by 0..h box, mirrored around the middle. */
export function wavePath(w: number, h: number, seed: number, step = 3): string {
  let s = seed;
  const rnd = () => (s = (s * 16807) % 2147483647) / 2147483647;
  const mid = h / 2;
  let top = `M0 ${mid}`;
  let bottom = "";
  for (let x = 0; x <= w; x += step) {
    const p = x / w;
    const env = 0.25 + 0.55 * Math.abs(Math.sin(p * Math.PI * 3.3 + seed)) * (0.55 + 0.45 * Math.sin(p * 23 + seed * 2));
    const a = Math.max(0.6, env * (0.45 + rnd() * 0.55) * (mid - 1));
    top += ` L${x} ${(mid - a).toFixed(1)}`;
    bottom = ` L${x} ${(mid + a).toFixed(1)}` + bottom;
  }
  return `${top}${bottom} Z`;
}
