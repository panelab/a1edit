import { createServerFn } from "@tanstack/react-start";
import { getRequestHeader } from "@tanstack/react-start/server";
import { getRelease, platformFromUA } from "./release";

/** What the first paint needs: the visitor's OS and the release links. */
export const getSiteData = createServerFn({ method: "GET" }).handler(async () => {
  const ua = getRequestHeader("user-agent") ?? "";
  return { detected: platformFromUA(ua), release: await getRelease() };
});
