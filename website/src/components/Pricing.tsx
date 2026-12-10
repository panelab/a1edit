import { Download04Icon, FavouriteIcon, Tick02Icon } from "@hugeicons/core-free-icons";
import { SPONSOR_URL } from "~/lib/links";
import { Icon } from "./Icon";

const List = ({ items }: { items: string[] }) => (
  <ul className="price-list">
    {items.map((t) => (
      <li key={t}>
        <Icon icon={Tick02Icon} size={15} stroke={2} />
        {t}
      </li>
    ))}
  </ul>
);

export function Pricing() {
  return (
    <section id="sponsor" className="section" aria-labelledby="price-title">
      <p className="eyebrow eyebrow-green">Pricing</p>
      <h2 id="price-title" className="h2">
        Free forever.
        <br />
        Sponsor it if you can.
      </h2>
      <div className="prices">
        <div className="price">
          <h3 className="price-name">Free</h3>
          <p className="price-amount">
            <small>$</small>0 <span>forever</span>
          </p>
          <p className="price-what">What's included</p>
          <List items={["Every feature, no limits", "Linux, Windows and macOS", "No account, no watermark", "All future updates"]} />
          <a className="btn btn-ghost w-full mt-auto" href="#download">
            Download
            <Icon icon={Download04Icon} size={16} />
          </a>
        </div>
        <div className="price">
          <h3 className="price-name">Sponsor</h3>
          <p className="price-amount">
            Any amount <span>monthly or once</span>
          </p>
          <p className="price-copy">A1Edit has no investors and no ads. Sponsors keep it that way.</p>
          <p className="price-what">Where it goes</p>
          <List items={["Build machines for every platform", "Signed and notarized releases", "Time to ship what's next"]} />
          <a className="btn btn-sponsor w-full mt-auto" href={SPONSOR_URL}>
            Sponsor A1Edit
            <Icon icon={FavouriteIcon} size={16} />
          </a>
        </div>
      </div>
    </section>
  );
}
