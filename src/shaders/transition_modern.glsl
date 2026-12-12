// The modern transitions (Premiere 25.5 to 27.0: Dissolve, Lights & Blurs,
// Grunge & Distort, Motion, Slide, Transformers, Wipe, Smart Tools), kinds
// 60 and up. One source for both renderers: transition.frag includes it as
// GLSL and transitions.cpp includes it inside its software shader as C++,
// so the GPU and the CPU run the very same lines. Write it in the subset
// both languages share: no swizzles (only .x .y .z .w), no global
// constants, no inout parameters, literals as floats, constant loop
// bounds, every function marked MT_CONST, and nothing whose result GLSL
// leaves undefined (pow() of a negative, smoothstep() with edges reversed).
//
// Numbers: shape (a, b, c), center.w (d), frame.z (e), frame.w (f),
// extra (easing, angle in radians, g, seed); colors in borderColor (the
// first) and fill (the second). Lengths are fractions of the frame height.

#ifndef MT_CONST
#define MT_CONST
#endif
#define MT_PI 3.14159265359
#define MT_TAU 6.28318530718

vec3 mtRgb(vec4 c) MT_CONST { return vec3(c.x, c.y, c.z); }
vec4 mtColor1() MT_CONST { return vec4(vec3(borderColor.x, borderColor.y, borderColor.z) * borderColor.w, borderColor.w); }
vec4 mtColor2() MT_CONST { return vec4(vec3(fill.x, fill.y, fill.z) * fill.w, fill.w); }
float mtAspect() MT_CONST { return frame.x / max(frame.y, 1.0); }
float mtD() MT_CONST { return center.w; }
float mtE() MT_CONST { return frame.z; }
float mtF() MT_CONST { return frame.w; }

// Easing: Linear, Ease In, Ease Out, Ease In and Out (the default).
float mtEase(float t) MT_CONST
{
    float mode = extra.x;
    if (mode < 0.5)
        return t;
    if (mode < 1.5)
        return t * t * t;
    if (mode < 2.5) {
        float u = 1.0 - t;
        return 1.0 - u * u * u;
    }
    return t < 0.5 ? 4.0 * t * t * t : 1.0 - 4.0 * (1.0 - t) * (1.0 - t) * (1.0 - t);
}
// GLSL's pow() is undefined for a negative base: square with this.
float mtSq(float x) MT_CONST { return x * x; }
float mtBump(float t) MT_CONST { return max(sin(MT_PI * clamp(t, 0.0, 1.0)), 0.0); }
// A quick crossfade around the middle, `width` either side.
float mtSwap(float t, float width) MT_CONST { return smoothstep(0.5 - width, 0.5 + width, t); }

vec2 mtRot(vec2 v, float a) MT_CONST
{
    float c = cos(a), s = sin(a);
    return vec2(c * v.x - s * v.y, s * v.x + c * v.y);
}
// From uv to round units (height 1, centered on `o`) and back.
vec2 mtToUnits(vec2 p, vec2 o) MT_CONST { return vec2((p.x - o.x) * mtAspect(), p.y - o.y); }
vec2 mtFromUnits(vec2 q, vec2 o) MT_CONST { return vec2(q.x / mtAspect() + o.x, q.y + o.y); }
vec2 mtMirror(vec2 p) MT_CONST
{
    return vec2(1.0 - abs(1.0 - mod(p.x, 2.0)), 1.0 - abs(1.0 - mod(p.y, 2.0)));
}
vec4 mtA(vec2 p) MT_CONST { return pictureA(clamp(p, vec2(0.0), vec2(1.0))); }
vec4 mtB(vec2 p) MT_CONST { return pictureB(clamp(p, vec2(0.0), vec2(1.0))); }
vec4 mtAB(vec2 p, float k) MT_CONST
{
    // Most samples are all one side: read only that picture.
    if (k <= 0.0)
        return mtA(p);
    if (k >= 1.0)
        return mtB(p);
    return mix(mtA(p), mtB(p), k);
}

float mtNoise(vec2 x) MT_CONST
{
    vec2 i = floor(x);
    vec2 f = x - i;
    f = f * f * (3.0 - 2.0 * f);
    float a = hash(i), b = hash(i + vec2(1.0, 0.0)), c = hash(i + vec2(0.0, 1.0)), d = hash(i + vec2(1.0, 1.0));
    return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}
float mtFbm(vec2 x) MT_CONST
{
    float sum = 0.0, amp = 0.5;
    for (int i = 0; i < 4; i++) {
        sum += amp * mtNoise(x);
        x = x * 2.03 + vec2(17.1, 9.7);
        amp *= 0.5;
    }
    return sum;
}

// A disk of 16 samples, `radius` frame heights, of A mixed into B by k.
vec4 mtDisk(vec2 p, float radius, float k) MT_CONST
{
    vec4 sum = vec4(0.0);
    for (int i = 0; i < 16; i++) {
        float r = sqrt((float(i) + 0.5) / 16.0) * radius;
        float a = float(i) * 2.39996323;
        sum += mtAB(p + vec2(cos(a) * r / mtAspect(), sin(a) * r), k);
    }
    return sum / 16.0;
}
// 16 samples along `d` (uv), centered on p.
vec4 mtLine(vec2 p, vec2 d, float k) MT_CONST
{
    vec4 sum = vec4(0.0);
    for (int i = 0; i < 16; i++)
        sum += mtAB(p + d * (float(i) / 15.0 - 0.5), k);
    return sum / 16.0;
}
// A polygon's edge distance factor for bokeh and iris shapes: 1 on a
// circle, less toward a polygon's flat sides (sides < 3 is round).
float mtPolygon(float angle, float sides) MT_CONST
{
    if (sides < 2.5)
        return 1.0;
    float seg = MT_TAU / sides;
    float local = mod(angle, seg) - seg * 0.5;
    return cos(seg * 0.5) / cos(local);
}
// A star's radius at `angle`: `points` tips at 1, valleys at `inner`.
float mtStar(float angle, float points, float inner) MT_CONST
{
    float seg = MT_TAU / max(points, 2.0);
    float local = abs(mod(angle, seg) - seg * 0.5) / (seg * 0.5); // 0 at a valley, 1 at a tip... reversed below
    return mix(1.0, inner, 1.0 - local);
}
vec4 mtLight(vec4 base, vec3 light) MT_CONST { return addLight(base, light); }
vec4 mtShade(vec4 c, float s) MT_CONST { return vec4(mtRgb(c) * s, c.w); }
vec4 mtGray(vec4 c, float k) MT_CONST
{
    float y = luma(mtRgb(c));
    return vec4(mix(mtRgb(c), vec3(y), k), c.w);
}
// A coverage from a signed distance (negative inside) over `soft` heights.
float mtCover(float d, float soft) MT_CONST
{
    float aa = max(soft, 1.0 / max(frame.y, 1.0));
    return clamp(0.5 - d / aa, 0.0, 1.0);
}

// ---- Dissolve -----------------------------------------------------------------------

vec4 mtDissolve(int kind, vec2 p, float t) MT_CONST
{
    float e = mtEase(t);
    if (kind == 60) { // Blur Dissolve
        float r = shape.x * 0.04 * mtBump(t);
        return r > 0.0005 ? mtDisk(p, r, e) : mtAB(p, e);
    }
    if (kind == 61) { // Dip To Color, blurred into the color when Blur is set
        float r = shape.x * 0.04 * mtBump(t);
        vec4 pic = r > 0.0005 ? mtDisk(p, r, t < 0.5 ? 0.0 : 1.0) : (t < 0.5 ? mtA(p) : mtB(p));
        float k = t < 0.5 ? mtEase(2.0 * t) : mtEase(2.0 - 2.0 * t);
        return mix(pic, mtColor1(), k);
    }
    if (kind == 62) { // Luma Fade: the lights (or darks) of A go first
        vec4 a = mtA(p);
        float g = a.w > 0.0 ? luma(mtRgb(a) / a.w) : 0.0;
        if (shape.y > 0.5) g = 1.0 - g;
        g = 1.0 - g;
        float soft = max(shape.x, 0.001);
        return mix(a, mtB(p), clamp((e * (1.0 + soft) - g) / soft, 0.0, 1.0));
    }
    if (kind == 63) { // Burn Alpha: A burns away in ragged holes with a glowing rim
        float n = mtFbm(mtToUnits(p, vec2(0.5)) * max(shape.x, 0.1) * 0.2 + vec2(extra.w * 3.1));
        float edge = max(shape.y, 0.005);
        float level = e * (1.0 + edge * 2.0) - edge;
        float d = n - level;
        vec4 color = mix(mtB(p), mtA(p), smoothstep(0.0, edge * 0.25, d));
        float rim = (1.0 - smoothstep(0.0, edge, abs(d))) * step(0.001, e) * step(e, 0.999);
        return mtLight(color, mtRgb(mtColor1()) * rim * 1.5);
    }
    // Mosaic: tiles grow to the middle and shrink into B
    float tile = shape.x * 0.25 * mtBump(t) + 1.0 / max(frame.y, 1.0);
    vec2 u = mtToUnits(p, vec2(0.0));
    vec2 cell = (floor(u / tile) + 0.5) * tile;
    vec2 q = mtFromUnits(cell, vec2(0.0));
    float k = clamp(e * 1.6 - hash(floor(u / tile)) * 0.6, 0.0, 1.0);
    return mtAB(q, k);
}

// ---- Lights & Blurs -----------------------------------------------------------------

vec4 mtLights(int kind, vec2 p, float t) MT_CONST
{
    float e = mtEase(t);
    float bump = mtBump(t);
    vec2 o = vec2(center.x, center.y);
    if (kind == 70) { // Directional Blur
        vec2 d = vec2(cos(extra.y) / mtAspect(), sin(extra.y)) * shape.x * 0.25 * bump;
        return mtLine(p, d, mtSwap(e, 0.15));
    }
    if (kind == 71 || kind == 72 || kind == 73) { // Radial Blur, Zoom Blur, Cross Zoom
        vec2 u = mtToUnits(p, o);
        vec4 sum = vec4(0.0);
        float k = mtSwap(e, 0.12);
        float zoom = 1.0;
        if (kind == 73) // A rushes in, B arrives from far in front
            zoom = t < 0.5 ? 1.0 / (1.0 + 3.0 * mtEase(2.0 * t)) : 1.0 + 3.0 * mtEase(2.0 - 2.0 * t);
        for (int i = 0; i < 16; i++) {
            float s = float(i) / 15.0 - 0.5;
            vec2 q = u;
            if (kind == 71)
                q = mtRot(u, s * shape.x * bump);
            else
                q = u * (1.0 + s * shape.x * 0.4 * bump);
            sum += mtAB(mtFromUnits(q * zoom, o), k);
        }
        return sum / 16.0;
    }
    if (kind == 74) { // Flash
        vec4 base = mtAB(p, mtSwap(t, 0.04));
        float flash = pow(bump, 4.0) * shape.x;
        return mix(base, mtColor1(), clamp(flash, 0.0, 1.0));
    }
    if (kind == 75) { // Glow
        float k = mtSwap(e, 0.2);
        vec4 base = mtAB(p, k);
        vec3 glow = vec3(0.0);
        float r = 0.03 + shape.z * 0.06;
        for (int i = 0; i < 12; i++) {
            float rr = sqrt((float(i) + 0.5) / 12.0) * r;
            float a = float(i) * 2.39996323;
            vec4 c = mtAB(p + vec2(cos(a) * rr / mtAspect(), sin(a) * rr), k);
            glow += max(mtRgb(c) - vec3(shape.y), vec3(0.0));
        }
        return mtLight(base, glow / 12.0 * shape.x * 4.0 * bump);
    }
    if (kind == 76) { // Lens Blur: bokeh blur with a shaped iris, highlights bloom
        float r = shape.x * 0.05 * bump;
        float k = mtSwap(e, 0.15);
        if (r < 0.0005)
            return mtAB(p, k);
        vec4 sum = vec4(0.0);
        float total = 0.0;
        for (int i = 0; i < 24; i++) {
            float a = float(i) * 2.39996323;
            float rr = sqrt((float(i) + 0.5) / 24.0) * r * mtPolygon(a + extra.y, shape.y);
            vec4 c = mtAB(p + vec2(cos(a) * rr / mtAspect(), sin(a) * rr), k);
            float w = 1.0 + shape.z * 4.0 * pow(luma(mtRgb(c)), 4.0);
            sum += c * w;
            total += w;
        }
        return sum / total;
    }
    if (kind == 77) { // Light Sweep: a beam crosses and B is behind it
        vec2 dir = vec2(cos(extra.y), sin(extra.y));
        vec2 u = mtToUnits(p, vec2(0.5));
        float span = 0.5 * (abs(dir.x) * mtAspect() + abs(dir.y)) + shape.x;
        float x = dot(u, dir);
        float front = mix(-span, span, e);
        vec4 base = mix(mtA(p), mtB(p), 1.0 - smoothstep(front - shape.x * 0.5, front + shape.x * 0.5, x));
        float beam = exp(-mtSq((x - front) / max(shape.x * 0.5, 0.002))) * min(1.0, bump * 4.0);
        return mtLight(base, mtRgb(mtColor1()) * beam * shape.y);
    }
    if (kind == 78) { // Phosphor: the channels fade at their own pace, with afterglow
        vec4 a = mtA(p), b = mtB(p);
        float lag = shape.y * 0.35;
        float kr = clamp((e - 0.0) / max(1.0 - lag, 0.01), 0.0, 1.0);
        float kg = clamp((e - lag * 0.5) / max(1.0 - lag, 0.01), 0.0, 1.0);
        float kb = clamp((e - lag) / max(1.0 - lag, 0.01), 0.0, 1.0);
        vec4 c = vec4(mix(a.x, b.x, kr), mix(a.y, b.y, kg), mix(a.z, b.z, kb), mix(a.w, b.w, e));
        vec3 glow = max(mtRgb(a) * (1.0 - e) + mtRgb(b) * e - vec3(0.6), vec3(0.0)) * vec3(0.4, 1.0, 0.6);
        return mtLight(c, glow * shape.x * 2.0 * bump);
    }
    if (kind == 79) { // Solarize
        vec4 c = mtAB(p, mtSwap(e, 0.1));
        vec3 s = c.w > 0.0 ? mtRgb(c) / c.w : vec3(0.0);
        float th = shape.y;
        vec3 sol = vec3(s.x > th ? 1.0 - s.x : s.x, s.y > th ? 1.0 - s.y : s.y, s.z > th ? 1.0 - s.z : s.z);
        sol = clamp((sol - vec3(0.5)) * 1.8 + vec3(0.5), 0.0, 1.0);
        return vec4(mix(s, sol, clamp(shape.x * bump, 0.0, 1.0)) * c.w, c.w);
    }
    if (kind == 80) { // Stripe: bands of light run across and B shows band by band
        vec2 dir = vec2(cos(extra.y), sin(extra.y));
        vec2 u = mtToUnits(p, vec2(0.5));
        float x = dot(u, vec2(-dir.y, dir.x));
        float bands = max(floor(shape.x + 0.5), 1.0);
        float band = floor((x + 1.5) * bands * 0.5);
        float order = hash(vec2(band, 7.0 + extra.w));
        float k = smoothstep(order * 0.6, order * 0.6 + 0.4, e);
        float light = mtBump(clamp((e - order * 0.6) / 0.4, 0.0, 1.0));
        return mtLight(mtAB(p, k), mtRgb(mtColor1()) * light * shape.y * 0.8);
    }
    if (kind == 81) { // Ray: light rays burst from the center
        vec2 u = mtToUnits(p, o);
        float ang = atan(u.y, u.x);
        float rays = max(floor(shape.y + 0.5), 1.0);
        float ray = pow(abs(sin(ang * rays * 0.5 + hash(vec2(floor(ang * rays / MT_TAU), 3.0)) * 2.0)), 8.0);
        float fall = exp(-length(u) * 1.2);
        float light = (ray * 0.8 + 0.4) * fall * shape.x * 2.5 * pow(bump, 2.0);
        return mtLight(mtAB(p, mtSwap(e, 0.08)), mtRgb(mtColor1()) * light);
    }
    if (kind == 82) { // Flare: a lens flare crosses and hides the cut
        vec2 from = vec2(center.x, center.y);
        vec2 at = mix(from, vec2(1.0) - from, e);
        vec2 u = mtToUnits(p, at);
        float core = exp(-dot(u, u) * 30.0);
        float halo = exp(-mtSq(length(u) - 0.25) * 300.0) * 0.3;
        float streak = exp(-abs(u.y) * 60.0) * exp(-abs(u.x) * 1.5);
        vec2 g = mtToUnits(p, vec2(1.0) - at);
        float ghost = exp(-dot(g, g) * 80.0) * 0.4;
        vec3 light = mtRgb(mtColor1()) * (core * 2.0 + halo + streak + ghost) + vec3(1.0) * pow(bump, 6.0) * 0.8;
        return mtLight(mtAB(p, mtSwap(t, 0.06)), light * shape.x * sqrt(bump));
    }
    // 83 Chroma Leaks, 84 Light Leak, 85 Burn Chroma
    vec2 u = mtToUnits(p, vec2(0.5));
    float seed = extra.w * 5.3;
    if (kind == 85) {
        float n = mtFbm(u * max(shape.x, 0.1) * 0.25 + vec2(seed));
        float edge = max(shape.y, 0.01);
        float level = e * (1.0 + edge * 2.0) - edge;
        float d = n - level;
        float chroma = shape.z * 0.01 * (1.0 - smoothstep(0.0, edge * 2.0, abs(d))) * bump;
        vec4 a = vec4(mtA(p + vec2(chroma, 0.0)).x, mtA(p).y, mtA(p - vec2(chroma, 0.0)).z, mtA(p).w);
        vec4 color = mix(mtB(p), a, smoothstep(0.0, edge * 0.3, d));
        float rim = (1.0 - smoothstep(0.0, edge, abs(d))) * step(0.001, e) * step(e, 0.999);
        return mtLight(color, hue(fract(n * 3.0 + e)) * rim * 1.6);
    }
    float f1 = mtFbm(u * 1.3 + vec2(seed + t * 1.5, seed * 0.7));
    float f2 = mtFbm(u * 2.1 - vec2(t * 1.1, seed));
    float leak = smoothstep(0.35, 0.85, f1) * (0.5 + f2);
    vec3 tint = kind == 83 ? hue(fract(f2 * 1.3 + t * 0.4 + u.x * 0.3)) : mix(mtRgb(mtColor1()), vec3(1.0, 0.95, 0.75), f2);
    float amount = shape.x * pow(bump, 1.5) * 1.8;
    return mtLight(mtAB(p, mtSwap(e, 0.18)), tint * leak * amount);
}

// ---- Grunge & Distort ---------------------------------------------------------------

vec4 mtGrunge(int kind, vec2 p, float t) MT_CONST
{
    float e = mtEase(t);
    float bump = mtBump(t);
    float seed = extra.w * 7.7;
    if (kind == 90) { // Chaos: blocks fly apart and collapse into B
        float blocks = max(shape.y, 2.0);
        vec2 u = mtToUnits(p, vec2(0.5));
        vec2 cell = floor(u * blocks);
        vec2 jump = (vec2(hash(cell + seed), hash(cell + 31.0 + seed)) - 0.5) * shape.x * 0.6 * bump;
        float turn = (hash(cell + 77.0) - 0.5) * 2.0 * shape.x * bump;
        vec2 local = (u * blocks - cell - 0.5) / blocks;
        vec2 q = cell / blocks + 0.5 / blocks + mtRot(local, turn) - jump;
        return mtAB(mtMirror(mtFromUnits(q, vec2(0.5))), mtSwap(e, 0.05));
    }
    if (kind == 91) { // Earthquake
        float time = t * max(shape.y, 1.0);
        vec2 shake = (vec2(mtNoise(vec2(time, seed)), mtNoise(vec2(seed, time + 9.0))) - 0.5) * shape.x * 0.12 * bump;
        float turn = (mtNoise(vec2(time * 0.7, seed + 4.0)) - 0.5) * shape.x * 0.06 * bump;
        vec2 u = mtRot(mtToUnits(p, vec2(0.5)), turn) * (1.0 - 0.06 * shape.x * bump);
        vec2 q = mtFromUnits(u, vec2(0.5)) + shake;
        vec2 smear = shake * 0.4;
        vec4 c = (mtAB(mtMirror(q - smear), mtSwap(e, 0.1)) + mtAB(mtMirror(q), mtSwap(e, 0.1)) + mtAB(mtMirror(q + smear), mtSwap(e, 0.1))) / 3.0;
        return c;
    }
    if (kind == 92) { // Flicker: exposure pulses, the shots alternate faster toward B
        float flashes = max(floor(shape.x + 0.5), 1.0);
        float step1 = floor(t * flashes * 2.0);
        float r = hash(vec2(step1, seed + 1.0));
        bool showB = r < e * 1.2 - 0.1 || t > 0.98;
        float gain = 1.0 + (hash(vec2(step1, seed + 2.0)) - 0.3) * 1.5 * bump;
        vec2 off = vec2((hash(vec2(step1, seed + 3.0)) - 0.5) * shape.y * 0.05 * bump, 0.0);
        vec4 c = showB ? mtB(p + off) : mtA(p + off);
        vec3 tint = mix(vec3(1.0), hue(hash(vec2(step1, seed + 4.0))), shape.z * bump);
        return vec4(min(mtRgb(c) * gain * tint, vec3(c.w)), c.w);
    }
    if (kind == 93) { // Glass: refracting blocks, each turning to B on its own time
        float blocks = max(shape.x, 1.0);
        vec2 u = mtToUnits(p, vec2(0.0));
        vec2 cell = floor(u * blocks);
        vec2 local = u * blocks - cell - 0.5;
        float order = hash(cell + seed);
        float k = smoothstep(order * 0.7, order * 0.7 + 0.3, e);
        float lens = shape.y * 0.08 * mtBump(clamp((e - order * 0.7) / 0.3, 0.0, 1.0));
        vec2 q = mtFromUnits((cell + 0.5 + local * (1.0 - lens * 4.0)) / blocks, vec2(0.0)) + local * lens * 0.2;
        vec4 c = mtAB(q, k);
        float rim = smoothstep(0.42, 0.5, max(abs(local.x), abs(local.y))) * 0.25 * bump;
        return mtLight(c, vec3(rim));
    }
    if (kind == 94) { // Glitch: tears, RGB split, block offsets, a cut in the middle
        float time = floor(t * 24.0);
        float rows = 6.0 + shape.z;
        float row = floor(p.y * rows + hash(vec2(time, seed)) * 3.0);
        float tear = (hash(vec2(row, time + seed)) - 0.5) * step(0.6, hash(vec2(row + 3.0, time))) * shape.x * 0.12 * bump;
        float split = shape.y * 0.02 * bump * (0.5 + hash(vec2(time, 5.0)));
        vec2 q = vec2(p.x + tear, p.y);
        float k = hash(vec2(row, time + 11.0)) < e ? 1.0 : 0.0;
        if (t > 0.97) k = 1.0;
        if (t < 0.03) k = 0.0;
        vec4 r = mtAB(q + vec2(split, 0.0), k), g = mtAB(q, k), b = mtAB(q - vec2(split, 0.0), k);
        return vec4(r.x, g.y, b.z, max(max(r.w, g.w), b.w));
    }
    if (kind == 95) { // Grunge: scratches, dust and strobing film
        float frameNo = floor(t * 24.0);
        float strobe = 1.0 + (hash(vec2(frameNo, seed)) - 0.5) * shape.z * 0.8 * bump;
        vec4 c = mtAB(p, mtSwap(e, 0.12));
        vec3 s = mtRgb(c) * strobe;
        float scratchX = hash(vec2(frameNo, 2.0 + seed));
        float scratch = (1.0 - smoothstep(0.0, 0.002, abs(p.x - scratchX))) * step(hash(vec2(frameNo, 9.0)), shape.x);
        float dust = step(1.0 - shape.y * 0.004, hash(floor(p * vec2(frame.x, frame.y) / 3.0) + frameNo));
        s = mix(s, vec3(0.05), dust * bump) + vec3(scratch * 0.6 * bump);
        vec3 aged = mix(s, vec3(luma(s)) * vec3(1.05, 0.95, 0.8), 0.5 * bump);
        return vec4(clamp(aged, vec3(0.0), vec3(c.w)), c.w);
    }
    if (kind == 96) { // Kaleidoscope
        vec2 o = vec2(center.x, center.y);
        vec2 u = mtToUnits(p, o);
        float segs = max(floor(shape.x + 0.5), 2.0);
        float seg = MT_TAU / segs;
        float ang = atan(u.y, u.x) + shape.y * e;
        float local = mod(ang, seg);
        local = local > seg * 0.5 ? seg - local : local;
        vec2 k = vec2(cos(local), sin(local)) * length(u);
        vec2 q = mtMirror(mtFromUnits(mix(u, k, bump), o));
        return mtAB(q, mtSwap(e, 0.15));
    }
    if (kind == 97) { // Liquid Distortion
        vec2 u = mtToUnits(p, vec2(0.5));
        float scale = 1.0 + shape.y * 0.1;
        vec2 flow = vec2(mtFbm(u * scale + vec2(t, seed)), mtFbm(u * scale + vec2(seed + 5.2, 1.3 - t))) - 0.5;
        vec2 q = mtMirror(p + flow * shape.x * 0.3 * bump);
        float k = clamp(e * 2.0 - 0.5 + flow.x, 0.0, 1.0);
        return mtAB(q, smoothstep(0.0, 1.0, k));
    }
    if (kind == 98) { // TV Power: A shrinks to a bright line and a dot, B opens from it
        float h = t < 0.5 ? 1.0 - mtEase(clamp(t * 2.4, 0.0, 1.0)) : mtEase(clamp((t - 0.5) * 2.4, 0.0, 1.0));
        float w = t < 0.5 ? 1.0 - smoothstep(0.32, 0.5, t) * 0.98 : 0.02 + smoothstep(0.5, 0.68, t) * 0.98;
        float hh = max(h, 0.004), ww = max(w, 0.004);
        vec2 q = vec2((p.x - 0.5) / ww + 0.5, (p.y - 0.5) / hh + 0.5);
        bool inside = q.x >= 0.0 && q.x <= 1.0 && q.y >= 0.0 && q.y <= 1.0;
        vec4 pic = t < 0.5 ? pictureA(q) : pictureB(q);
        float line = exp(-mtSq((p.y - 0.5) / max(hh * 0.5, 0.002))) * exp(-mtSq((p.x - 0.5) / max(ww * 0.6, 0.002)));
        float bright = (1.0 - h) * shape.x;
        vec4 c = inside ? vec4(min(mtRgb(pic) + vec3(bright * 0.5) * pic.w, vec3(pic.w)), pic.w) : vec4(0.0, 0.0, 0.0, 1.0);
        return mtLight(c, mtRgb(mtColor1()) * line * bright * 1.5);
    }
    // 99 VHS Damage: rolling frame slip, snow, color loss and tracking lines
    float frameNo = floor(t * 30.0);
    float slip = shape.z * 0.4 * pow(bump, 2.0) * (0.6 + 0.4 * hash(vec2(frameNo, seed)));
    vec2 q = vec2(p.x, fract(p.y + slip));
    float wobble = (mtNoise(vec2(q.y * 40.0, frameNo)) - 0.5) * 0.02 * bump;
    q.x += wobble + step(0.985, fract(q.y * 3.0 + t * 2.0)) * 0.03 * bump;
    float k = mtSwap(e, 0.08);
    float shift = 0.006 * shape.y * bump;
    vec4 base = mtAB(q, k);
    vec3 col = vec3(mtAB(q + vec2(shift, 0.0), k).x, base.y, mtAB(q - vec2(shift, 0.0), k).z);
    col = mix(col, vec3(luma(col)), shape.y * 0.8 * bump);
    float snow = hash(floor(p * vec2(frame.x, frame.y) / 2.0) + vec2(frameNo * 13.0, seed));
    col = mix(col, vec3(snow), shape.x * 0.7 * pow(bump, 1.5) * step(0.4, snow));
    return vec4(clamp(col, vec3(0.0), vec3(1.0)) * max(base.w, 0.0), base.w);
}

// ---- Motion -------------------------------------------------------------------------

// A plane through the picture turned by `ang` about the vertical (axis 0)
// or horizontal (axis 1) axis through its middle, pushed back by `depth`
// frame heights, seen through the lens that frames it at depth 0. Returns
// where on the plane the ray through p lands (uv in x, y; z 1 for a hit).
vec3 mtPlane(vec2 p, float ang, float axis, float depth) MT_CONST
{
    float aspect = mtAspect();
    float dist = 2.5;
    vec3 ray = vec3((p.x - 0.5) * aspect, p.y - 0.5, dist);
    float ca = cos(ang), sa = sin(ang);
    vec3 n = axis < 0.5 ? vec3(-sa, 0.0, ca) : vec3(0.0, -sa, ca);
    vec3 c0 = vec3(0.0, 0.0, dist + depth);
    float facing = dot(n, ray);
    if (abs(facing) < 0.00001)
        return vec3(0.0);
    float s = dot(n, c0) / facing;
    vec3 hit = ray * s - c0;
    vec2 local = axis < 0.5 ? vec2(hit.x * ca + hit.z * sa, hit.y) : vec2(hit.x, hit.y * ca + hit.z * sa);
    vec2 uv = vec2(local.x / aspect + 0.5, local.y + 0.5);
    if (s <= 0.0 || uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0)
        return vec3(0.0);
    return vec3(uv.x, uv.y, 1.0);
}

// A card turned `ang` (any number of half turns): A on its faces before
// `swap`, B after; each face reads the right way round.
vec4 mtCard(vec2 p, float ang, float axis, float depth, float swap) MT_CONST
{
    float wrapped = mod(ang + MT_PI * 0.5, MT_PI) - MT_PI * 0.5;
    vec3 h = mtPlane(p, wrapped, axis, depth);
    if (h.z < 0.5)
        return vec4(0.0);
    vec2 q = vec2(h.x, h.y);
    vec4 c = abs(ang) > swap ? pictureB(q) : pictureA(q);
    return mtShade(c, 1.0 - 0.4 * abs(sin(wrapped)));
}

vec4 mtMotion(int kind, vec2 p, float t) MT_CONST
{
    float e = mtEase(t);
    float bump = mtBump(t);
    float dir = direction.w;
    if (kind == 100) { // Block Motion: a block turns a face, pulled back as it does
        vec2 q = (p - 0.5) * (1.0 + shape.x * bump) + 0.5;
        return motion(36, q, e);
    }
    if (kind == 101) // Flip Motion
        return mtCard(p, e * MT_PI, shape.y, shape.x * 0.8 * bump, MT_PI * 0.5);
    if (kind == 102) { // Fold Motion: A folds shut along its middle over B
        float axis = shape.y;
        float x = axis < 0.5 ? p.x : p.y;
        float y = axis < 0.5 ? p.y : p.x;
        float ang = e * MT_PI * 0.5;
        float side = x < 0.5 ? -1.0 : 1.0;
        float w = 0.5 * cos(ang);
        float rel = (x - 0.5) * side;
        vec4 b = pictureB(p);
        if (rel > w)
            return b;
        float u = 0.5 + side * (w > 0.0001 ? rel / w * 0.5 : 0.0);
        float squeeze = 1.0 - 0.15 * sin(ang) * (rel / max(w, 0.0001));
        float v = (y - 0.5) / squeeze + 0.5;
        vec2 q = axis < 0.5 ? vec2(u, v) : vec2(v, u);
        vec4 a = mtShade(pictureA(q), 1.0 - 0.5 * sin(ang));
        return a + b * (1.0 - a.w);
    }
    if (kind == 103) { // Pop Motion: A swells and fades, B pops in over it with an overshoot
        float over = shape.x;
        float sa = 1.0 + over * 0.5 * mtEase(clamp(t * 1.4, 0.0, 1.0));
        vec4 a = mtShade(pictureA((p - 0.5) / sa + 0.5), 1.0 - 0.5 * smoothstep(0.2, 0.7, t));
        a = a * (1.0 - smoothstep(0.55, 0.85, t));
        float u = clamp((t - 0.2) / 0.8, 0.0, 1.0);
        float back = 1.70158 * (1.0 + over * 3.0);
        float q1 = u - 1.0;
        float s = 1.0 + q1 * q1 * ((back + 1.0) * q1 + back);
        if (s <= 0.001)
            return a;
        vec4 b = pictureB((p - 0.5) / s + 0.5);
        return b + a * (1.0 - b.w);
    }
    if (kind == 104 || kind == 140) { // Pull Motion, Motion Camera
        vec2 pan = vec2(0.0);
        if (kind == 140) {
            vec2 d = dir < 0.5 ? vec2(1.0, 0.0) : dir < 1.5 ? vec2(-1.0, 0.0) : dir < 2.5 ? vec2(0.0, 1.0) : vec2(0.0, -1.0);
            pan = d * (t < 0.5 ? mtEase(t * 2.0) : mtEase(t * 2.0 - 1.0) - 1.0) * 0.5;
        }
        float z = t < 0.5 ? 1.0 + shape.x * 2.0 * mtEase(t * 2.0) : 1.0 / (1.0 + shape.x * 0.8 * mtEase(2.0 - t * 2.0));
        float blur = shape.y * 0.3 * bump;
        vec4 sum = vec4(0.0);
        for (int i = 0; i < 12; i++) {
            float s = 1.0 + (float(i) / 11.0 - 0.5) * blur;
            vec2 q = (p - 0.5) / (z * s) + 0.5 + pan;
            sum += t < 0.5 ? mtA(mtMirror(q)) : mtB(mtMirror(q));
        }
        return sum / 12.0;
    }
    if (kind == 105) { // Spin Motion
        float turns = max(shape.x, 0.25);
        float ang = (t < 0.5 ? mtEase(t * 2.0) : mtEase(t * 2.0 - 1.0) - 1.0) * turns * MT_PI;
        float z = 1.0 + shape.z * 1.5 * bump;
        float speed = shape.y * 0.6 * bump;
        vec4 sum = vec4(0.0);
        for (int i = 0; i < 12; i++) {
            float a = ang + (float(i) / 11.0 - 0.5) * speed;
            vec2 q = mtFromUnits(mtRot(mtToUnits(p, vec2(0.5)), a) / z, vec2(0.5));
            sum += t < 0.5 ? mtA(mtMirror(q)) : mtB(mtMirror(q));
        }
        return sum / 12.0;
    }
    // Spring, Travel, Push, Slide and Whip: B comes in along a direction.
    vec2 d;
    if (kind == 113 || kind == 114 || kind == 117) {
        d = vec2(cos(extra.y), sin(extra.y));
    } else if (kind == 107) {
        float r = 0.7071068;
        d = dir < 0.5 ? vec2(1.0, 0.0) : dir < 1.5 ? vec2(-1.0, 0.0) : dir < 2.5 ? vec2(0.0, 1.0) : dir < 3.5 ? vec2(0.0, -1.0)
          : dir < 4.5 ? vec2(r, r) : dir < 5.5 ? vec2(-r, r) : dir < 6.5 ? vec2(r, -r) : vec2(-r, -r);
    } else {
        d = dir < 0.5 ? vec2(1.0, 0.0) : dir < 1.5 ? vec2(-1.0, 0.0) : dir < 2.5 ? vec2(0.0, 1.0) : vec2(0.0, -1.0);
    }
    float s = e;
    float blurAmount = shape.x;
    if (kind == 106) { // a damped spring
        float freq = max(shape.y, 0.5);
        float damp = mix(9.0, 2.5, clamp(shape.x, 0.0, 1.0));
        s = t > 0.999 ? 1.0 : 1.0 - exp(-damp * t) * cos(freq * MT_TAU * t);
        blurAmount = 0.3;
    }
    if (kind == 114) { // Slide: Speed, then the motion style (Linear, Eased, Bounce, Elastic)
        float u = clamp(t * max(shape.x, 1.0), 0.0, 1.0);
        float style = mtE();
        s = style < 0.5 ? u : style < 1.5 ? mtEase(u)
          : style < 2.5 ? 1.0 - pow(1.0 - u, 3.0) + shape.z * sin(MT_PI * u) * (1.0 - u) * 1.5
          : 1.0 - exp(-6.0 * u) * cos(u * MT_TAU * (1.0 + shape.z * 2.0));
        if (u >= 1.0) s = 1.0;
        blurAmount = shape.y;
    }
    if (kind == 117) blurAmount = shape.x * 2.0;
    vec2 span = vec2(abs(d.x) > 0.001 ? 1.0 / abs(d.x) : 1000.0, abs(d.y) > 0.001 ? 1.0 / abs(d.y) : 1000.0);
    float reach = min(span.x, span.y); // how far to clear the frame along d
    vec4 sum = vec4(0.0);
    for (int i = 0; i < 12; i++) {
        float ss = s + (float(i) / 11.0 - 0.5) * blurAmount * 0.15 * bump;
        vec4 b = pictureB(p + d * (1.0 - ss) * reach);
        vec4 a = kind == 114 ? pictureA(p) : pictureA(p - d * ss * reach);
        sum += b + a * (1.0 - b.w);
    }
    return sum / 12.0;
}

// ---- Slide and Transformers ---------------------------------------------------------

vec4 mtTransform(int kind, vec2 p, float t) MT_CONST
{
    float e = mtEase(t);
    float bump = mtBump(t);
    float dir = direction.w;
    float axis4 = dir < 1.5 ? 0.0 : 1.0;                                    // the four sides
    float way4 = (dir < 0.5 || (dir > 1.5 && dir < 2.5)) ? 1.0 : -1.0;
    if (kind == 110) { // 3D Roll: A winds up on a roller that crosses the frame
        float x = axis4 < 0.5 ? p.x : p.y;
        if (way4 < 0.0) x = 1.0 - x;
        float R = 0.12;
        float front = mix(-R * 2.0, 1.0 + R * MT_PI, e);
        if (x > front)
            return pictureA(p);
        vec4 b = pictureB(p);
        float dx = front - x;
        if (dx > R)
            return b;
        float theta = asin(clamp(dx / R, 0.0, 1.0));
        float top = front + R * (MT_PI - theta);
        float under = front + R * theta;
        float use = top <= 1.0 ? top : under;
        if (use > 1.0)
            return b;
        float ux = way4 < 0.0 ? 1.0 - use : use;
        vec2 q = axis4 < 0.5 ? vec2(ux, p.y) : vec2(p.x, ux);
        vec4 a = mtShade(pictureA(q), top <= 1.0 ? 0.65 + 0.35 * cos(theta) : 0.9);
        return a + b * (1.0 - a.w);
    }
    if (kind == 111) { // Film Roll: frames run through the gate with a frame line
        float way = dir < 0.5 ? 1.0 : -1.0;
        float line = shape.y * 0.05;
        float blur = shape.x * 0.12 * bump;
        vec4 sum = vec4(0.0);
        for (int i = 0; i < 12; i++) {
            float y = p.y + way * (e + (float(i) / 11.0 - 0.5) * blur) * (1.0 + line);
            float f = floor(y / (1.0 + line));
            float local = y - f * (1.0 + line);
            sum += local > 1.0 ? vec4(0.0, 0.0, 0.0, 1.0) : (abs(f) < 0.5 ? pictureA(vec2(p.x, local)) : pictureB(vec2(p.x, local)));
        }
        return mtShade(sum / 12.0, 1.0 - 0.15 * bump * hash(vec2(floor(t * 24.0), 1.0)));
    }
    if (kind == 112) { // Roll: A turns away about a corner, B turns in behind it
        float way = dir < 0.5 ? 1.0 : -1.0;
        vec2 pivot = vec2(way > 0.0 ? 0.0 : 1.0, 1.0);
        vec2 u = mtToUnits(p, pivot);
        vec4 b = pictureB(mtFromUnits(mtRot(u, (1.0 - e) * MT_PI * 0.5 * way), pivot));
        vec4 a = pictureA(mtFromUnits(mtRot(u, -e * MT_PI * 0.5 * way), pivot));
        return b + a * (1.0 - b.w);
    }
    if (kind == 115) { // Split: sections slide away in turn
        float n = max(floor(shape.x + 0.5), 1.0);
        float axis = shape.y;
        float x = axis < 0.5 ? p.y : p.x;
        float section = floor(clamp(x, 0.0, 0.9999) * n);
        float way = mod(section, 2.0) < 0.5 ? 1.0 : -1.0;
        float delay = n > 1.0 ? section / n * 0.3 : 0.0;
        float s = mtEase(clamp((t - delay) / 0.7, 0.0, 1.0));
        vec2 q = axis < 0.5 ? vec2(p.x - way * s, p.y) : vec2(p.x, p.y - way * s);
        vec4 a = pictureA(q);
        return a + pictureB(p) * (1.0 - a.w);
    }
    if (kind == 116 || kind == 138) { // Stretch (B squeezed in), Stretch Wipe (B revealed)
        float x = axis4 < 0.5 ? p.x : p.y;
        if (way4 < 0.0) x = 1.0 - x;
        float k = max(shape.x, 0.01) * 3.0;
        float v;
        bool inB = x < e;
        if (inB) {
            float u = e > 0.0001 ? x / e : 0.0;
            v = kind == 138 ? x : 1.0 - pow(1.0 - u, 1.0 + k * (1.0 - e));
        } else {
            float u = (x - e) / max(1.0 - e, 0.0001);
            v = pow(u, 1.0 + k * e);
        }
        float ux = way4 < 0.0 ? 1.0 - v : v;
        vec2 q = axis4 < 0.5 ? vec2(ux, p.y) : vec2(p.x, ux);
        return inB ? pictureB(q) : pictureA(q);
    }
    if (kind == 118 || kind == 119) { // 3D Spin, 3D Spinback
        float axis = shape.y;
        float turns = max(floor(shape.z + 0.5), 1.0);
        float total = MT_PI * (2.0 * turns - 1.0);
        float ang = total * e;
        float blur = shape.x * 0.12 * bump;
        if (kind == 119) {
            // Winds back a little, then spins the other way past it.
            float c1 = 1.70158 * (0.3 + shape.z * 0.7);
            float back = e * e * ((c1 + 1.0) * e - c1);
            ang = -MT_PI * back;
            total = -MT_PI;
            blur = shape.x * 0.3 * bump;
        }
        vec4 sum = vec4(0.0);
        for (int i = 0; i < 8; i++)
            sum += mtCard(p, ang + (float(i) / 7.0 - 0.5) * blur, axis, 0.8 * bump, abs(total) * 0.5);
        return sum / 8.0;
    }
    if (kind == 120) { // Frame: a border scales up (or slides in) with B inside
        float bw = shape.x;
        bool slide = shape.y > 0.5;
        vec2 shift = slide ? vec2((1.0 - e) * (mtAspect() + bw * 2.0), 0.0) : vec2(0.0);
        vec2 u = abs(mtToUnits(p, vec2(0.5)) - shift);
        vec2 halfSize = vec2(mtAspect() * 0.5, 0.5) * (slide ? 1.0 : e) + vec2(bw);
        float inner = max(u.x - (halfSize.x - bw), u.y - (halfSize.y - bw));
        float outer = max(u.x - halfSize.x, u.y - halfSize.y);
        vec4 b = slide ? pictureB(mtFromUnits(mtToUnits(p, vec2(0.5)) - shift, vec2(0.5))) : pictureB(p);
        vec4 c = mix(pictureA(p), b, mtCover(inner, 0.0));
        float ring = mtCover(outer, 0.0) * (1.0 - mtCover(inner, 0.0)) * smoothstep(0.0, 0.05, t) * (1.0 - smoothstep(0.92, 1.0, t));
        return mix(c, mtColor1(), ring);
    }
    if (kind == 121 || kind == 134) {
        // Louver: blinds turn over one after another. Plateau Wipe: tiles
        // tip over in diagonal order. Gaps between them show black.
        float axis = shape.y;
        vec2 grid;
        if (kind == 121) {
            float n = max(floor(shape.x + 0.5), 1.0);
            grid = axis < 0.5 ? vec2(1.0, n) : vec2(n, 1.0);
        } else {
            float cols = max(floor(shape.x + 0.5), 1.0);
            grid = vec2(cols, max(floor(cols / mtAspect() + 0.5), 1.0));
            axis = 0.0;
        }
        vec2 cell = min(floor(p * grid), grid - 1.0);
        vec2 local = p * grid - cell - 0.5;
        float order = kind == 121 ? (axis < 0.5 ? cell.y / max(grid.y - 1.0, 1.0) : cell.x / max(grid.x - 1.0, 1.0))
                                  : (cell.x + cell.y) / max(grid.x + grid.y - 2.0, 1.0);
        float ang = mtEase(clamp((t - order * 0.4) / 0.6, 0.0, 1.0)) * MT_PI;
        float c = cos(ang);
        float across = axis < 0.5 ? local.y : local.x;
        float halfW = 0.5 * abs(c);
        if (abs(across) > halfW)
            return vec4(0.0, 0.0, 0.0, 1.0);
        float face = halfW > 0.0001 ? across / halfW * 0.5 : 0.0;
        float persp = 1.0 + 0.25 * sin(ang) * face;
        vec2 l2 = axis < 0.5 ? vec2(local.x * persp, face) : vec2(face, local.y * persp);
        vec2 q = (cell + 0.5 + l2) / grid;
        return mtShade(ang > MT_PI * 0.5 ? pictureB(q) : pictureA(q), 0.6 + 0.4 * abs(c));
    }
    if (kind == 122) { // Mirror: A parts from the middle, its edges reflected on B
        float axis = shape.y;
        float x = axis < 0.5 ? p.x : p.y;
        float gap = e * 0.5;
        float dx = abs(x - 0.5);
        if (dx >= gap) {
            float xs = x < 0.5 ? x + gap : x - gap;
            return pictureA(axis < 0.5 ? vec2(xs, p.y) : vec2(p.x, xs));
        }
        float edge = x < 0.5 ? 0.5 - gap : 0.5 + gap;
        float mirrored = 2.0 * edge - x;
        float xs = x < 0.5 ? mirrored + gap : mirrored - gap;
        float strength = 0.4 * bump * (1.0 - smoothstep(0.0, 0.2, abs(x - edge)));
        vec4 r = mtA(axis < 0.5 ? vec2(xs, p.y) : vec2(p.x, xs));
        return mix(pictureB(p), r, strength);
    }
    if (kind == 124) { // Slice: slices slide off, staggered
        float n = max(floor(shape.x + 0.5), 1.0);
        float axis = shape.z;
        float x = axis < 0.5 ? p.y : p.x;
        float slice = floor(clamp(x, 0.0, 0.9999) * n);
        float stagger = clamp(shape.y, 0.0, 1.0) * 0.6;
        float delay = (hash(vec2(slice, extra.w + 1.0)) * 0.5 + slice / n * 0.5) * stagger;
        float s = mtEase(clamp((t - delay) / max(1.0 - stagger, 0.05), 0.0, 1.0));
        float way = dir < 0.5 ? 1.0 : -1.0;
        vec2 qa = axis < 0.5 ? vec2(p.x - way * s, p.y) : vec2(p.x, p.y - way * s);
        vec2 qb = axis < 0.5 ? vec2(p.x + way * (1.0 - s), p.y) : vec2(p.x, p.y + way * (1.0 - s));
        vec4 b = pictureB(qb);
        return b + pictureA(qa) * (1.0 - b.w);
    }
    // 125 Wave
    float axis = shape.z;
    float amp = shape.x * 0.06 * bump;
    float y = axis < 0.5 ? p.y : p.x;
    float off = sin((y * max(shape.y, 0.5) + t * 2.0) * MT_TAU) * amp;
    vec2 q = axis < 0.5 ? vec2(p.x + off, p.y) : vec2(p.x, p.y + off);
    return mtAB(mtMirror(q), smoothstep(0.0, 1.0, clamp((e - 0.5) * 2.5 + 0.5 + off * 4.0, 0.0, 1.0)));
}

// ---- Wipe ---------------------------------------------------------------------------

vec4 mtWipe(int kind, vec2 p, float t) MT_CONST
{
    float e = mtEase(t);
    vec2 o = vec2(center.x, center.y);
    float px = 1.0 / max(frame.y, 1.0);
    if (kind == 131 || kind == 132 || kind == 136) { // Linear, Neon and Soft Wipe
        vec2 dir = vec2(cos(extra.y), sin(extra.y));
        vec2 u = mtToUnits(p, vec2(0.5));
        float span = 0.5 * (abs(dir.x) * mtAspect() + abs(dir.y));
        float feather = kind == 136 ? shape.x * 0.3 + 0.01 : (kind == 131 ? shape.x * 0.2 : 0.0);
        float d = dot(u, dir) - mix(-span - feather, span + feather, e);
        float cover = feather > 0.0 ? clamp(0.5 - d / feather, 0.0, 1.0) : mtCover(d, px);
        if (kind == 136) {
            // Lens-like: the blur is deepest where the edge passes.
            float r = shape.x * 0.03 * (1.0 - abs(cover - 0.5) * 2.0);
            return r > 0.0005 ? mtDisk(p, r, cover) : mtAB(p, cover);
        }
        vec4 c = mtAB(p, cover);
        if (kind == 132) {
            float w = max(shape.y * 0.004, px);
            float glow = exp(-abs(d) / max(shape.x * 0.03, px)) * 0.8 + (1.0 - smoothstep(0.0, w, abs(d)));
            return mtLight(c, mtRgb(mtColor1()) * glow * step(0.0001, e) * step(e, 0.9999));
        }
        return c;
    }
    if (kind == 133) { // Panel Wipe: glass panels slide in one after another
        float n = max(floor(shape.x + 0.5), 1.0);
        float axis = shape.y;
        float x = axis < 0.5 ? p.x : p.y;
        float y = axis < 0.5 ? p.y : p.x;
        float panel = floor(clamp(x, 0.0, 0.9999) * n);
        float delay = n > 1.0 ? panel / n * 0.5 : 0.0;
        float s = mtEase(clamp((t - delay) / 0.5, 0.0, 1.0));
        float top = 1.0 - s;
        if (s <= 0.0 || y < top)
            return pictureA(p);
        float edge = 1.0 - smoothstep(0.0, 0.02, y - top);
        return mtLight(mix(pictureB(p), mtColor1(), 0.15 * (1.0 - s)), vec3(edge * 0.5 * (1.0 - s)));
    }
    if (kind == 135 || kind == 137) { // Radial Wipe (round or a polygon), Star Wipe
        vec2 u = mtToUnits(p, o);
        float ang = atan(u.y, u.x) - extra.y - MT_PI * 0.5;
        float reach = length(vec2(max(o.x, 1.0 - o.x) * mtAspect(), max(o.y, 1.0 - o.y)));
        float radius = kind == 135 ? mtPolygon(ang, shape.x) : mtStar(ang, shape.x, clamp(shape.y, 0.1, 1.0));
        float least = kind == 135 ? (shape.x < 2.5 ? 1.0 : cos(MT_PI / shape.x)) : clamp(shape.y, 0.1, 1.0);
        float feather = (kind == 135 ? shape.y : shape.z) * 0.1;
        float d = length(u) - e * (reach / least + feather * 2.0) * radius;
        return mtAB(p, feather > 0.0 ? clamp(0.5 - d / feather, 0.0, 1.0) : mtCover(d, px));
    }
    // 139 Shape Dissolve: a pattern of shapes grows across the frame
    float size = max(shape.x, 1.0);
    vec2 u = mtToUnits(p, vec2(0.5));
    vec2 cellF = u * size;
    vec2 cell = floor(cellF);
    vec2 local = cellF - cell - 0.5;
    vec2 dir = vec2(cos(extra.y), sin(extra.y));
    float spanD = 0.5 * (abs(dir.x) * mtAspect() + abs(dir.y));
    float along = clamp((dot((cell + 0.5) / size, dir) + spanD) / max(2.0 * spanD, 0.001), 0.0, 1.0);
    float spread = clamp(mtE(), 0.0, 0.95);
    float grow = clamp((e - along * spread) / (1.0 - spread), 0.0, 1.0);
    local = mtRot(local, shape.z * grow);
    float which = shape.y;
    float a = atan(local.y, local.x);
    float r = length(local);
    float d;
    if (which < 0.5) d = r - 0.71 * grow;                                    // circle
    else if (which < 1.5) d = max(abs(local.x), abs(local.y)) - 0.5 * grow;  // square
    else if (which < 2.5) d = abs(local.x) + abs(local.y) - 1.0 * grow;      // diamond
    else if (which < 3.5) d = r - mtStar(a + MT_PI * 0.5, 5.0, 0.45) * 1.6 * grow; // star
    else if (which < 4.5) d = r - mtPolygon(a, 6.0) * 0.82 * grow;           // hexagon
    else d = r - mtPolygon(a + MT_PI * 0.5, 3.0) * 1.42 * grow;               // triangle
    if (grow >= 0.999) d = -1.0;
    return mtAB(p, mtCover(d / size, max(mtD(), 0.0) * 0.5 / size));
}

// Motion Tween: A moves, scales and turns to where B sits while B comes
// from where A was, crossfading on the way. Pivot: A's center (center.xy);
// B's offset from it (d, e, frame heights), log of B's scale over A's (f),
// B's turn (extra.y).
float mtInside(vec2 q) MT_CONST { return q.x >= 0.0 && q.x <= 1.0 && q.y >= 0.0 && q.y <= 1.0 ? 1.0 : 0.0; }
vec4 mtTween(vec2 p, float t) MT_CONST
{
    float e = mtEase(t);
    vec2 pivot = vec2(center.x, center.y);
    vec2 delta = vec2(mtD(), mtE());
    vec2 q = mtToUnits(p, pivot) - delta * e;
    vec2 qa = mtRot(q, -extra.y * e) / exp(mtF() * e);
    vec2 qb = mtRot(q, extra.y * (1.0 - e)) * exp(mtF() * (1.0 - e)) + delta;
    vec2 pa = mtFromUnits(qa, pivot);
    vec2 pb = mtFromUnits(qb, pivot);
    vec4 a = mtA(pa) * mtInside(pa);
    vec4 b = mtB(pb) * mtInside(pb);
    return mix(a, b, mtSwap(t, max(shape.x * 0.5, 0.001)));
}

// Shape Flow: a stream of shapes flows in from upstream along the angle,
// each growing as it settles into its cell, lanes a little apart in time;
// a band of colored shapes (Color Lead) runs ahead of the ones that show
// B. Size: cells across (a); shape (b); flow, cells travelled (c, 0..1 for
// 0..3); lead (d); timing spread (e); seed (extra.w).
float mtFlowShape(vec2 l, float which, float g) MT_CONST
{
    // Full grown, each covers its own cell even with the jitter.
    if (which < 0.5) return length(l) - 1.02 * g;
    if (which < 1.5) return max(abs(l.x), abs(l.y)) - 0.72 * g;
    if (which < 2.5) return abs(l.x) + abs(l.y) - 1.44 * g;
    return length(l) - mtPolygon(atan(l.y, l.x), 6.0) * 1.18 * g;
}
vec4 mtShapeFlow(vec2 p, float t) MT_CONST
{
    float e = mtEase(t);
    float size = max(shape.x, 1.0);
    vec2 dir = vec2(cos(extra.y), sin(extra.y));
    vec2 u = mtToUnits(p, vec2(0.5));
    vec2 v = vec2(dot(u, dir), dot(u, vec2(-dir.y, dir.x))) * size;
    float spanD = max(0.5 * (abs(dir.x) * mtAspect() + abs(dir.y)), 0.001);
    float spread = clamp(mtE(), 0.0, 0.95);
    float lead = clamp(mtD(), 0.0, 0.9);
    float flow = max(shape.z, 0.0) * 3.0;
    float aa = size / max(frame.y, 1.0);
    vec2 cell = floor(v);
    float lift = e * (1.0 + lead);
    // Its own cell settled on B: nothing else can change the pixel. No
    // cell in reach started yet: still A.
    float ownLane = hash(vec2(cell.y, 11.0 + extra.w));
    float ownAlong = clamp(((cell.x + 0.5) / size + spanD) / (2.0 * spanD), 0.0, 1.0);
    float ownStart = clamp(ownAlong * spread + (ownLane - 0.5) * 0.25 * spread, 0.0, spread);
    if (lift - lead - ownStart >= 1.0 - spread)
        return mtB(p);
    float firstAlong = clamp(((cell.x - 0.5) / size + spanD) / (2.0 * spanD), 0.0, 1.0);
    if (lift <= clamp(firstAlong * spread - 0.125 * spread, 0.0, spread))
        return mtA(p);
    float coverB = 0.0;
    float coverC = 0.0;
    for (int j = -1; j <= 1; j++) {
        float lane = hash(vec2(cell.y + float(j), 11.0 + extra.w));
        for (int i = -1; i <= 3; i++) {
            vec2 c = cell + vec2(float(i), float(j));
            float along = clamp(((c.x + 0.5) / size + spanD) / (2.0 * spanD), 0.0, 1.0);
            float start = clamp(along * spread + (lane - 0.5) * 0.25 * spread, 0.0, spread);
            float run = lift - start;
            if (run <= 0.0)
                continue;
            float gC = clamp(run / (1.0 - spread), 0.0, 1.0);
            float gB = clamp((run - lead) / (1.0 - spread), 0.0, 1.0);
            // Out of the shapes' reach (their size plus the jitter): skip
            // the hashes and the outlines.
            vec2 rel = v - c - vec2(0.5);
            float reachB = 1.44 * gB + 0.3 + aa, reachC = 1.44 * gC + 0.3 + aa;
            bool nearB = gB > 0.0 && coverB < 1.0 && abs(rel.y) < reachB && abs(rel.x + flow * (1.0 - gB)) < reachB;
            bool nearC = gC > 0.0 && lead > 0.0 && coverC < 1.0 && abs(rel.y) < reachC && abs(rel.x + flow * (1.0 - gC)) < reachC;
            if (!nearB && !nearC)
                continue;
            vec2 jitter = (vec2(hash(c + 17.0 + extra.w), hash(c + 43.0 + extra.w)) - 0.5) * 0.4;
            vec2 q = rel - jitter;
            if (nearB) {
                float dB = mtFlowShape(q + vec2(flow * (1.0 - gB), 0.0), shape.y, gB);
                coverB = max(coverB, clamp(0.5 - dB / aa, 0.0, 1.0));
            }
            if (nearC) {
                float dC = mtFlowShape(q + vec2(flow * (1.0 - gC), 0.0), shape.y, gC);
                coverC = max(coverC, clamp(0.5 - dC / aa, 0.0, 1.0));
            }
        }
    }
    return mix(mtAB(p, coverB), mtColor1(), max(coverC - coverB, 0.0));
}

// MT_FAMILY: 0 every kind (the software path), 1 only 60 to 99, 2 only 100
// and up (one GPU shader each, transition_mt1.frag and transition_mt2.frag).
#ifndef MT_FAMILY
#define MT_FAMILY 0
#endif
vec4 modern(int kind, vec2 p, float t) MT_CONST
{
#if MT_FAMILY != 2
    if (kind < 70) return mtDissolve(kind, p, t);
    if (kind < 90) return mtLights(kind, p, t);
#if MT_FAMILY == 1
    return mtGrunge(kind, p, t);
#else
    if (kind < 100) return mtGrunge(kind, p, t);
#endif
#endif
#if MT_FAMILY != 1
    if (kind == 141) return mtTween(p, t);
    if (kind == 142) return mtShapeFlow(p, t);
    if (kind < 110 || kind == 113 || kind == 114 || kind == 117 || kind == 140) return mtMotion(kind, p, t);
    if (kind < 130 || kind == 134 || kind == 138) return mtTransform(kind, p, t);
    return mtWipe(kind, p, t);
#endif
}
