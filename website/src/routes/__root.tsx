/// <reference types="vite/client" />
import { HeadContent, Scripts, createRootRoute } from "@tanstack/react-router";
import { NuqsAdapter } from "nuqs/adapters/tanstack-router";
import type { ReactNode } from "react";
import appCss from "~/styles/app.css?url";
import { NotFound } from "~/components/NotFound";

const TITLE = "A1Edit: stories, edited freely";
const DESCRIPTION =
  "A1Edit is an open-source non-linear video editor, built from scratch in C++ and Qt for Linux, Windows and macOS. MIT licensed, no account, no subscription.";
const URL = "https://a1edit.app/";

const jsonLd = {
  "@context": "https://schema.org",
  "@type": "SoftwareApplication",
  name: "A1Edit",
  applicationCategory: "MultimediaApplication",
  applicationSubCategory: "Video editor",
  operatingSystem: "Windows 10, Windows 11, macOS, Linux",
  softwareVersion: "0.2.0",
  datePublished: "2026-12-04",
  license: "https://opensource.org/licenses/MIT",
  url: URL,
  downloadUrl: "https://github.com/panelab/a1edit/releases/latest",
  image: "https://a1edit.app/og.jpg",
  description: DESCRIPTION,
  author: { "@type": "Person", name: "broisnischal", url: "https://github.com/broisnischal" },
  offers: { "@type": "Offer", price: "0", priceCurrency: "USD" },
};

export const Route = createRootRoute({
  head: () => ({
    meta: [
      { charSet: "utf-8" },
      { name: "viewport", content: "width=device-width, initial-scale=1, viewport-fit=cover" },
      { title: TITLE },
      { name: "description", content: DESCRIPTION },
      { name: "theme-color", content: "#18181a" },
      { name: "color-scheme", content: "dark" },
      { property: "og:type", content: "website" },
      { property: "og:site_name", content: "A1Edit" },
      { property: "og:title", content: TITLE },
      { property: "og:description", content: DESCRIPTION },
      { property: "og:url", content: URL },
      { property: "og:image", content: "https://a1edit.app/og.jpg" },
      { property: "og:image:width", content: "1200" },
      { property: "og:image:height", content: "630" },
      { property: "og:image:alt", content: "A1Edit: stories, edited freely. The A1Edit logo over chunky editor glyphs: a playhead, a razor blade, a clapperboard, ripple brackets and a waveform." },
      { name: "twitter:card", content: "summary_large_image" },
      { name: "twitter:title", content: TITLE },
      { name: "twitter:description", content: DESCRIPTION },
      { name: "twitter:image", content: "https://a1edit.app/og.jpg" },
    ],
    links: [
      { rel: "stylesheet", href: appCss },
      { rel: "canonical", href: URL },
      { rel: "icon", href: "/favicon.svg", type: "image/svg+xml" },
      { rel: "icon", href: "/favicon-32.png", type: "image/png", sizes: "32x32" },
      { rel: "apple-touch-icon", href: "/apple-touch-icon.png" },
    ],
    scripts: [{ type: "application/ld+json", children: JSON.stringify(jsonLd) }],
  }),
  notFoundComponent: () => <NotFound />,
  shellComponent: RootDocument,
});

function RootDocument({ children }: { children: ReactNode }) {
  return (
    <html lang="en">
      <head>
        <HeadContent />
      </head>
      <body>
        <NuqsAdapter>{children}</NuqsAdapter>
        <Scripts />
      </body>
    </html>
  );
}
