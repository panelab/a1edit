import { Mark } from "./Logo";
import { GITHUB_URL } from "~/lib/links";
import { ThemeToggle } from "./ThemeToggle";

/** A plain top bar that scrolls away with the page: the mark, then a text link and one bright Download button. */
export function Nav() {
  return (
    <header className="nav">
      <div className="nav-inner">
        <a href="/" className="nav-brand" aria-label="A1Edit home">
          <Mark size={30} />
        </a>
        <nav className="nav-links" aria-label="Site">
          <ThemeToggle />
          <a className="nav-link" href={GITHUB_URL}>
            GitHub
          </a>
          <a className="btn btn-sm btn-glow" href="/#download">
            Download
          </a>
        </nav>
      </div>
    </header>
  );
}
