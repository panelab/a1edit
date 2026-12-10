import { Mark } from "./Logo";

export function NotFound() {
  return (
    <main className="nf" id="main">
      <a href="/" aria-label="A1Edit home">
        <Mark size={44} />
      </a>
      <p className="label">
        <span className="dot" aria-hidden="true" /> 00:00:04:04 · media offline
      </p>
      <h1 className="nf-title">
        <span className="text-primary">This shot</span>
        <br />
        isn't in the bin.
      </h1>
      <p className="nf-copy">It was moved, renamed, or never rendered.</p>
      <a className="btn btn-primary" href="/">
        Back to the home page
      </a>
    </main>
  );
}
