import { Add01Icon, Download04Icon, GithubIcon } from "@hugeicons/core-free-icons";
import type { ReactNode } from "react";
import { GUIDES } from "~/lib/guides";
import { GITHUB_URL } from "~/lib/links";
import { Footer } from "./Footer";
import { Icon } from "./Icon";
import { Nav } from "./Nav";
import { Shot } from "./Shot";

export type LandingShot = { src: string; alt: string; width: number; height: number };

/** A topic page: breadcrumb, one h1, a short lede, a screenshot, the body, its own questions and links onward. */
export function Landing({
  path,
  crumb,
  eyebrow,
  title,
  lede,
  shot,
  faq,
  children,
}: {
  path: string;
  crumb: string;
  eyebrow: string;
  title: string;
  lede: ReactNode;
  shot: LandingShot;
  faq: [string, string][];
  children: ReactNode;
}) {
  const related = GUIDES.filter((g) => g.path !== path);
  return (
    <>
      <a className="skip" href="#main">
        Skip to content
      </a>
      <Nav />
      <main id="main">
        <article className="doc landing">
          <nav aria-label="Breadcrumb" className="crumbs">
            <ol>
              <li>
                <a href="/">Home</a>
              </li>
              <li aria-current="page">{crumb}</li>
            </ol>
          </nav>
          <p className="eyebrow">{eyebrow}</p>
          <h1>{title}</h1>
          <p className="landing-lede">{lede}</p>
          <div className="cta-row">
            <a className="btn btn-primary" href="/#download">
              Download A1Edit free
              <Icon icon={Download04Icon} size={17} />
            </a>
            <a className="btn btn-ghost" href={GITHUB_URL}>
              <Icon icon={GithubIcon} size={16} />
              Source code on GitHub
            </a>
          </div>
          <Shot className="landing-shot">
            <img src={shot.src} width={shot.width} height={shot.height} alt={shot.alt} loading="lazy" decoding="async" />
          </Shot>

          {children}

          <section aria-labelledby="landing-faq">
            <h2 id="landing-faq">Questions</h2>
            <div className="faq">
              {faq.map(([q, a]) => (
                <details key={q} className="faq-item">
                  <summary>
                    <h3>{q}</h3>
                    <Icon icon={Add01Icon} size={16} className="faq-plus" />
                  </summary>
                  <p>{a}</p>
                </details>
              ))}
            </div>
          </section>

          <nav aria-labelledby="landing-more" className="related">
            <h2 id="landing-more">More about A1Edit</h2>
            <ul>
              {related.map((g) => (
                <li key={g.path}>
                  <a href={g.path}>{g.label}</a>
                </li>
              ))}
              <li>
                <a href="/#features">All features, with screenshots</a>
              </li>
              <li>
                <a href="/#download">Download for Linux, Windows or macOS</a>
              </li>
            </ul>
          </nav>
        </article>
      </main>
      <Footer />
    </>
  );
}
