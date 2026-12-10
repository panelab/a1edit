// The Worker entry: www goes to the apex, everything else to TanStack Start.
import handler, { createServerEntry } from "@tanstack/react-start/server-entry";

const APEX = "a1edit.app";

const SECURITY_HEADERS: Record<string, string> = {
  "X-Content-Type-Options": "nosniff",
  "Referrer-Policy": "strict-origin-when-cross-origin",
  "X-Frame-Options": "DENY",
  "Permissions-Policy": "camera=(), microphone=(), geolocation=()",
  "Strict-Transport-Security": "max-age=31536000; includeSubDomains",
};

/** The apex URL a www request should move to, or null when it is already there. */
export function wwwRedirect(request: Request): string | null {
  const url = new URL(request.url);
  const host = (request.headers.get("host") ?? url.host).toLowerCase().split(":")[0];
  if (host !== `www.${APEX}`) return null;
  return `https://${APEX}${url.pathname}${url.search}`;
}

export default createServerEntry({
  async fetch(request, opts) {
    const to = wwwRedirect(request);
    if (to) return Response.redirect(to, 301);

    const response = await handler.fetch(request, opts);
    const headers = new Headers(response.headers);
    for (const [k, v] of Object.entries(SECURITY_HEADERS)) if (!headers.has(k)) headers.set(k, v);
    return new Response(response.body, { status: response.status, statusText: response.statusText, headers });
  },
});
