import { Mark } from "./Logo";
import { GUIDES } from "~/lib/guides";
import { CHANGELOG_URL, GITHUB_URL, ISSUES_URL, SPONSOR_URL } from "~/lib/links";

const COLS: [string, [string, string][]][] = [
  [
    "Product",
    [
      ["Features", "/#features"],
      ["GPUs", "/#gpus"],
      ["Download", "/#download"],
      ["Changelog", CHANGELOG_URL],
    ],
  ],
  ["Guides", GUIDES.map((g): [string, string] => [g.label, g.path])],
  [
    "Community",
    [
      ["GitHub", GITHUB_URL],
      ["Sponsor", SPONSOR_URL],
      ["Report a bug", ISSUES_URL],
      ["Releases", `${GITHUB_URL}/releases`],
    ],
  ],
  [
    "Legal",
    [
      ["Privacy", "/privacy"],
      ["Terms", "/terms"],
      ["Licenses", "/licenses"],
      ["Trademarks", "/trademarks"],
      ["Security", "/security"],
    ],
  ],
];

export function Footer() {
  return (
    <footer className="footer">
      <div className="footer-grid">
        <div>
          <a href="/" className="flex items-center gap-3" aria-label="A1Edit home">
            <Mark size={32} />
            <span className="font-semibold tracking-tight text-[15px]">A1Edit</span>
          </a>
          <p className="mt-3 text-[13.5px] text-mute max-w-[30ch]">An open-source video editor for Linux, Windows and macOS.</p>
        </div>
        {COLS.map(([title, links]) => (
          <nav key={title} aria-label={title}>
            <p className="footer-h">{title}</p>
            <ul className="mt-4 grid gap-2.5">
              {links.map(([t, h]) => (
                <li key={t}>
                  <a className="footer-link" href={h}>
                    {t}
                  </a>
                </li>
              ))}
            </ul>
          </nav>
        ))}
      </div>
      <div className="footer-base">
        <span>© 2026 A1Edit contributors</span>
        <span className="mono">a1edit.app</span>
      </div>
    </footer>
  );
}
