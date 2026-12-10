import { Add01Icon } from "@hugeicons/core-free-icons";
import { FAQ } from "~/lib/faq";
import { Icon } from "./Icon";

export function Faq() {
  return (
    <section id="faq" className="section" aria-labelledby="faq-title">
      <p className="eyebrow eyebrow-blue">FAQ</p>
      <h2 id="faq-title" className="h2">
        Questions, answered.
      </h2>
      <div className="faq">
        {FAQ.map(([q, a]) => (
          <details key={q} className="faq-item">
            <summary>
              <h3>{q}</h3>
              <Icon icon={Add01Icon} size={16} className="faq-plus" />
            </summary>
            <p>{a}</p>
          </details>
        ))}
      </div>
    </section>
  );
}
