/** The scene marker that opens each section, like a clapper slate. */
export function Slate({ sc, take = 1, label }: { sc: number; take?: number; label: string }) {
  return (
    <p className="slate">
      <span className="rec-dot" aria-hidden="true" />
      <span>
        SC {String(sc).padStart(2, "0")} / TAKE {take}
      </span>
      <i aria-hidden="true" />
      <span>{label}</span>
    </p>
  );
}
