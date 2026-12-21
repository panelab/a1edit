import { ArrowRight01Icon } from "@hugeicons/core-free-icons";
import { Icon } from "./Icon";

/** The thin bar over the nav: what just shipped and what is coming. */
export function Announce({ tag }: { tag: string }) {
  return (
    <a className="announce" href="/#roadmap">
      <span>
        <b>A1Edit {tag} is out.</b> See what changed and what’s next
      </span>
      <Icon icon={ArrowRight01Icon} size={14} />
    </a>
  );
}
