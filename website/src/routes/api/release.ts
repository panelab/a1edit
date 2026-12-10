import { createFileRoute } from "@tanstack/react-router";
import { releaseResponse } from "~/lib/release";

export const Route = createFileRoute("/api/release")({
  server: {
    handlers: {
      GET: () => releaseResponse(),
    },
  },
});
