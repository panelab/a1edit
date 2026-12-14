import { FavouriteIcon, GithubIcon } from "@hugeicons/core-free-icons";
import { Mark } from "./Logo";
import { GITHUB_URL, SPONSOR_URL } from "~/lib/links";
import { Icon } from "./Icon";

export function Nav() {
  return (
    <header className="nav">
      <div className="nav-inner">
        <a href="/" className="nav-brand" aria-label="A1Edit home">
          <Mark size={26} />
          <span className="hidden sm:inline">A1Edit</span>
        </a>
        <nav className="nav-links" aria-label="Sections">
          <a className="nav-link" href="/#features">Features</a>
          <a className="nav-link hidden sm:inline-flex" href="/#gpus">GPUs</a>
          <a className="nav-link hidden sm:inline-flex" href="/#roadmap">Roadmap</a>
          <a className="nav-link" href="/#download">Download</a>
        </nav>
        <div className="nav-end">
          <a className="nav-icon" href={GITHUB_URL} aria-label="A1Edit on GitHub">
            <Icon icon={GithubIcon} size={18} />
          </a>
          <a className="nav-pill" href={SPONSOR_URL} aria-label="Sponsor A1Edit">
            <Icon icon={FavouriteIcon} size={15} className="text-rose" />
            <span className="nav-pill-label">Sponsor</span>
          </a>
        </div>
      </div>
    </header>
  );
}
