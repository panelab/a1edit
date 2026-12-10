import { createFileRoute } from "@tanstack/react-router";
import { getSiteData } from "~/lib/site";
import { SITE } from "~/lib/meta";
import { PLATFORM_NAME, RELEASES_URL, assetFor, type Platform, type Release } from "~/lib/release";
import { Nav } from "~/components/Nav";
import { Hero, type PrimaryDownload } from "~/components/Hero";
import { Roadmap } from "~/components/Roadmap";
import { Features } from "~/components/Features";
import { Gpus } from "~/components/Gpus";
import { Pricing } from "~/components/Pricing";
import { Faq } from "~/components/Faq";
import { Download } from "~/components/Download";
import { Footer } from "~/components/Footer";
export const Route = createFileRoute("/")({
  head: () => ({
    meta: [{ property: "og:url", content: `${SITE}/` }],
    links: [{ rel: "canonical", href: `${SITE}/` }],
  }),
  loader: () => getSiteData(),
  component: Home,
});

const MAIN: Record<Platform, string> = { linux: "x86_64.AppImage", windows: "windows-x64-setup.exe", mac: "arm64.dmg" };

function primaryFor(detected: Platform | null, release: Release | null): PrimaryDownload {
  const tag = release?.tag ?? "v0.2.0";
  if (!detected) return { label: "Download", href: "#download", note: "No account needed. Free forever.", tag };
  const a = assetFor(release, MAIN[detected]);
  const what = detected === "mac" ? "macOS, Apple Silicon" : detected === "windows" ? "Windows 10/11 x64" : "Linux x86_64 AppImage";
  return {
    label: `Download for ${PLATFORM_NAME[detected]}`,
    href: a?.url ?? RELEASES_URL,
    note: `${what} · No account needed`,
    tag,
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
      <Nav />
      <main id="main">
        <Hero primary={primary} />
        <Features />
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
