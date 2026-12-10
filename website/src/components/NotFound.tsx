import { Mark } from "./Logo";

export function NotFound() {
  return (
    <main className="nf" id="main">
      <a href="/" aria-label="A1Edit home">
        <Mark size={44} />
      </a>
      <h1 className="nf-title">Page not found.</h1>
      <p className="nf-copy">This page doesn't exist, or it has moved.</p>
      <a className="btn btn-primary" href="/">
        Back to the home page
      </a>
    </main>
  );
}
