export function NotFound() {
  return (
    <main className="nf" id="main">
      <div className="nf-bars" aria-hidden="true" />
      <p className="nf-tc mono" aria-hidden="true">
        <span className="rec-dot" /> 00:00:04:04
      </p>
      <h1 className="nf-title">
        <span className="serif">Media</span> offline.
      </h1>
      <p className="nf-copy">This shot isn't in the bin. It was moved, renamed, or never rendered.</p>
      <a className="btn btn-primary" href="/">
        Relink to the home page
      </a>
    </main>
  );
}
