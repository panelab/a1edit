import { ArrowRight01Icon } from "@hugeicons/core-free-icons";
import { Icon } from "./Icon";

const shortDate = (iso?: string) =>
  iso ? new Date(iso).toLocaleDateString("en-US", { month: "short", day: "numeric", timeZone: "UTC" }) : "";

/** The thin bar over the nav: always synced with the latest GitHub release. */
export function Announce({ tag, published }: { tag: string; published?: string }) {
  const when = shortDate(published);
  return (
    <a className="announce" href="/#roadmap">
      <span>
        <b>{`A1Edit ${tag} is out${when ? ` (${when})` : ""}.`}</b> See what changed and download
      </span>
      <Icon icon={ArrowRight01Icon} size={14} />
    </a>
  );
}
