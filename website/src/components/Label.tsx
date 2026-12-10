/** A small scene label, the one piece of editing language each section keeps. */
export function Label({ children }: { children: React.ReactNode }) {
  return (
    <p className="label">
      <span className="dot" aria-hidden="true" />
      {children}
    </p>
  );
}
