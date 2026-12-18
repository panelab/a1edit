import { CutDemo } from "./CutDemo";
import { Shot } from "./Shot";

/** The letter under the hero: why A1Edit exists, a timeline to try, and the whole editor. */
export function Story() {
  return (
    <section className="section prose" aria-labelledby="story-title">
      <h2 id="story-title" className="sr-only">
        Why A1Edit
      </h2>
      <p>Editing video shouldn’t need a subscription.</p>
      <p>
        The professional editors are rented by the month. The free ones often stop just short of what a real project needs: a
        proper trim, a real color grade, a mixer you can trust.
      </p>
      <p>
        A1Edit is a complete editor that is free and open source. It works the way editors already think: tracks, In and Out
        points, ripple and roll, keyframes, color wheels and scopes, a mixer with automation.
      </p>
      <p>
        <b>No account, no watermark, no subscription. Not now, not later.</b>
      </p>
      <CutDemo />
      <p>
        Every edit behaves the way your hands expect, on a two-minute clip or a two-hour timeline. The decoding and the drawing run
        on your GPU, so the timeline stays smooth on older machines too.
      </p>
      <figure className="figure">
        <Shot>
          <img
            src="/shots/hero-1200.webp?v=3"
            srcSet="/shots/hero-1200.webp?v=3 1200w, /shots/hero.webp?v=3 2000w"
            sizes="(max-width: 760px) 100vw, 720px"
            width={2000}
            height={1255}
            alt="A1Edit editing a sequence: the Source and Program monitors, Effect Controls with Motion and Opacity, the Project panel and a timeline with one video and one audio clip."
            loading="lazy"
            decoding="async"
          />
        </Shot>
        <figcaption>The Editing workspace: Source and Program monitors, Effect Controls, the Project panel and the timeline.</figcaption>
      </figure>
    </section>
  );
}
