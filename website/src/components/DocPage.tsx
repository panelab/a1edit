import { Nav } from "./Nav";
import { Footer } from "./Footer";

/** The shell for the text pages: nav, one readable column, footer. */
export function DocPage({ title, updated, children }: { title: string; updated: string; children: React.ReactNode }) {
  return (
    <>
      <a className="skip" href="#main">
        Skip to content
      </a>
      <Nav downloadHref="/#download" />
      <main id="main">
        <article className="doc">
          <h1>{title}</h1>
          <p className="updated">Last updated {updated}</p>
          {children}
        </article>
      </main>
      <Footer />
    </>
  );
}
