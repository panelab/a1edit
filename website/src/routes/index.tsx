import { createFileRoute } from "@tanstack/react-router";
import { getSiteData } from "~/lib/site";
import { PLATFORM_NAME, RELEASES_URL, assetFor, type Platform, type Release } from "~/lib/release";
import { Nav } from "~/components/Nav";
import { Hero, type PrimaryDownload } from "~/components/Hero";
import { Idea } from "~/components/Idea";
import { Window } from "~/components/Window";
import { Download } from "~/components/Download";
import { Footer } from "~/components/Footer";
export const Route = createFileRoute("/")({
  loader: () => getSiteData(),
  component: Home,
});

const MAIN: Record<Platform, string> = { linux: "x86_64.AppImage", windows: "windows-x64-setup.exe", mac: "arm64.dmg" };

function primaryFor(detected: Platform | null, release: Release | null): PrimaryDownload {
  const tag = release?.tag ?? "v0.2.0";
  if (!detected) return { label: "Download", href: "#download", note: `${tag} · Linux, Windows, macOS · Free and MIT` };
  const a = assetFor(release, MAIN[detected]);
  const what = detected === "mac" ? "macOS, Apple Silicon" : detected === "windows" ? "Windows 10/11 x64" : "Linux x86_64 AppImage";
  return {
    label: `Download for ${PLATFORM_NAME[detected]}`,
    href: a?.url ?? RELEASES_URL,
    note: `${tag} · ${what} · Free`,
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
      <Nav downloadHref="#download" />
      <main id="main">
        <Hero primary={primary} />
        <Window />
        <Idea version={release?.tag ?? "v0.2.0"} />
        <Download release={release} detected={detected} />
      </main>
      <Footer />
    </>
  );
}
