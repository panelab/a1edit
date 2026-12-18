import { createFileRoute } from "@tanstack/react-router";
import { getSiteData } from "~/lib/site";
import { SITE, faqPage, ldJson } from "~/lib/meta";
import { FAQ } from "~/lib/faq";
import { VERSION_TAG } from "~/lib/version";
import { PLATFORM_NAME, RELEASES_URL, assetFor, type Platform, type Release } from "~/lib/release";
import { Nav } from "~/components/Nav";
import { Hero, type PrimaryDownload } from "~/components/Hero";
import { COMMANDS } from "~/lib/install";
import { Roadmap } from "~/components/Roadmap";
import { Announce } from "~/components/Announce";
import { Story } from "~/components/Story";
import { Chapters } from "~/components/Chapters";
import { Gpus } from "~/components/Gpus";
import { Pricing } from "~/components/Pricing";
import { Faq } from "~/components/Faq";
import { Download } from "~/components/Download";
import { Footer } from "~/components/Footer";
export const Route = createFileRoute("/")({
  head: () => ({
    meta: [{ property: "og:url", content: `${SITE}/` }],
    links: [
      { rel: "canonical", href: `${SITE}/` },
      {
        rel: "preload",
        as: "image",
        href: "/shots/hero-1200.webp?v=3",
        imageSrcSet: "/shots/hero-1200.webp?v=3 1200w, /shots/hero.webp?v=3 2000w",
        imageSizes: "(max-width: 1020px) 100vw, 980px",
      },
    ],
    scripts: [ldJson([faqPage("/", FAQ)])],
  }),
  loader: () => getSiteData(),
  component: Home,
});

const MAIN: Record<Platform, string> = { linux: "x86_64.AppImage", windows: "windows-x64-setup.exe", mac: "arm64.dmg" };

function primaryFor(detected: Platform | null, release: Release | null): PrimaryDownload {
  const tag = release?.tag ?? VERSION_TAG;
  if (!detected) return { label: "Download", href: "#download", note: "No account needed. Free forever.", tag };
  const a = assetFor(release, MAIN[detected]);
  const what = detected === "mac" ? "macOS, Apple Silicon" : detected === "windows" ? "Windows 10/11 x64" : "Linux x86_64 AppImage";
  return {
    label: `Download for ${PLATFORM_NAME[detected]}`,
    href: a?.url ?? RELEASES_URL,
    note: `${what} · No account needed`,
    tag,
    install: COMMANDS[detected][0].cmd,
  };
}

function Home() {
  const { detected, release } = Route.useLoaderData();
  const primary = primaryFor(detected, release);
  return (
    <>
      <a className="skip" href="#main">
        Skip to content
      </a>
      <Announce tag={primary.tag} />
      <Nav />
      <main id="main">
        <Hero primary={primary} />
        <Story />
        <Chapters />
        <Gpus />
        <Roadmap />
        <Download release={release} detected={detected} />
        <Pricing />
        <Faq />
      </main>
      <Footer />
    </>
  );
}
