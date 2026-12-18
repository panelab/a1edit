import { FavouriteIcon, GithubIcon } from "@hugeicons/core-free-icons";
import { Mark } from "./Logo";
import { GITHUB_URL, SPONSOR_URL } from "~/lib/links";
import { Icon } from "./Icon";
import { ThemeToggle } from "./ThemeToggle";

export function Nav() {
  return (
    <header className="nav">
      <div className="nav-inner">
        <a href="/" className="nav-brand" aria-label="A1Edit home">
          <Mark size={24} />
          <span>A1Edit</span>
        </a>
        <nav className="nav-links" aria-label="Sections">
          <a className="nav-link hidden sm:inline-flex" href="/#features">Tour</a>
          <a className="nav-link hidden sm:inline-flex" href="/#roadmap">Roadmap</a>
          <a className="nav-link hidden md:inline-flex" href="/#faq">FAQ</a>
          <a className="nav-icon" href={GITHUB_URL} aria-label="A1Edit on GitHub">
            <Icon icon={GithubIcon} size={18} />
          </a>
          <a className="nav-icon" href={SPONSOR_URL} aria-label="Sponsor A1Edit">
            <Icon icon={FavouriteIcon} size={17} className="text-rose" />
          </a>
          <ThemeToggle />
          <a className="btn btn-primary btn-sm" href="/#download">
            Download
          </a>
        </nav>
      </div>
    </header>
  );
}
