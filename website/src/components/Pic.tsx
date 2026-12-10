type PicProps = {
  name: string;
  widths: [number, number];
  w: number;
  h: number;
  alt: string;
  sizes: string;
  eager?: boolean;
  className?: string;
  imgClassName?: string;
};

/** An AVIF/WebP pair from /img at two widths. */
export function Pic({ name, widths, w, h, alt, sizes, eager, className, imgClassName }: PicProps) {
  const set = (ext: string) => widths.map((x) => `/img/${name}-${x}.${ext} ${x}w`).join(", ");
  return (
    <picture className={className}>
      <source type="image/avif" srcSet={set("avif")} sizes={sizes} />
      <img
        src={`/img/${name}-${widths[1]}.webp`}
        srcSet={set("webp")}
        sizes={sizes}
        width={w}
        height={h}
        alt={alt}
        loading={eager ? "eager" : "lazy"}
        decoding="async"
        className={imgClassName}
      />
    </picture>
  );
}
