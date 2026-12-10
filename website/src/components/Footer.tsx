import { Mark } from "./Logo";

const LINKS: [string, string][] = [
  ["GitHub", "https://github.com/panelab/a1edit"],
  ["Releases", "https://github.com/panelab/a1edit/releases"],
  ["Changelog", "https://github.com/panelab/a1edit/blob/master/CHANGELOG.md"],
  ["Privacy", "/privacy"],
  ["Terms", "/terms"],
];

export function Footer() {
  return (
    <footer className="px-[var(--gutter)] pt-12 pb-14 border-t border-[var(--line)]">
      <div className="mx-auto max-w-[1080px] flex flex-col md:flex-row gap-8 md:items-center justify-between">
        <a href="/" className="flex items-center gap-3" aria-label="A1Edit home">
          <Mark size={32} />
          <span>
            <span className="block font-semibold tracking-tight leading-tight">A1Edit</span>
            <span className="block text-[14px] text-mute">MIT License</span>
          </span>
        </a>
        <nav aria-label="Footer">
          <ul className="flex flex-wrap gap-x-6 gap-y-2 text-[15px]">
            {LINKS.map(([t, h]) => (
              <li key={t}>
                <a className="text-mute hover:text-ink transition-colors" href={h}>
                  {t}
                </a>
              </li>
            ))}
          </ul>
        </nav>
      </div>
    </footer>
  );
}
