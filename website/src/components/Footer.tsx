import { Mark } from "./Logo";

export function Footer() {
  const links: [string, string][] = [
    ["GitHub", "https://github.com/panelab/a1edit"],
    ["Releases", "https://github.com/panelab/a1edit/releases"],
    ["Changelog", "https://github.com/panelab/a1edit/blob/master/CHANGELOG.md"],
    ["Contributing", "https://github.com/panelab/a1edit/blob/master/CONTRIBUTING.md"],
    ["Security", "https://github.com/panelab/a1edit/blob/master/SECURITY.md"],
  ];
  return (
    <footer className="px-[var(--gutter)] pt-14 pb-16 border-t border-[var(--line)]">
      <div className="mx-auto max-w-[1080px] flex flex-col md:flex-row gap-10 md:items-end justify-between">
        <div className="flex items-center gap-3">
          <Mark size={36} />
          <div>
            <p className="font-semibold tracking-tight">A1Edit</p>
            <p className="fine">
              MIT License · Made by{" "}
              <a className="underline underline-offset-4 hover:text-ink" href="https://github.com/broisnischal">
                broisnischal
              </a>
            </p>
          </div>
        </div>
        <nav aria-label="Project links">
          <ul className="flex flex-wrap gap-x-6 gap-y-2 text-[14px]">
            {links.map(([t, h]) => (
              <li key={t}>
                <a className="text-mute hover:text-ink" href={h}>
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
