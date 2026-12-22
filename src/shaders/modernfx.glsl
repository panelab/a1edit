// The modern video effects (Premiere 25.5 to 27.0), one layer pass each,
// kinds 100 and up. One source for both renderers: modernfx.frag includes
// it as GLSL and fx_modern.cpp includes it inside its software shader as
// C++ (glslmath.h), so the GPU and the CPU run the same lines. Write it in
// the subset both share: only .x .y .z .w, no global constants, no inout,
// float literals, constant loop bounds, every function marked MF_CONST,
// and nothing GLSL leaves undefined (pow() of a negative, smoothstep()
// with reversed edges, division by zero).
//
// The shader around it provides src(uv) (the layer, premultiplied),
// src1(uv) (another track or a picture drawn on the CPU), info (kind,
// aspect, texel size) and p[24], laid out per kind in fx_modern.cpp.
// Positions are layer uv; lengths are "units", fractions of the layer's
// height, so circles stay round.

#ifndef MF_CONST
#define MF_CONST
#endif
// The loops of lookups with a reach of their own at every pixel, under names
// the CPU puts faster ones behind (fx_modern.cpp).
#ifndef MF_DISK
#define MF_DISK mfDisk
#define MF_SWEEP mfSweep
#define MF_RAYS mfRays
#endif
#define MF_PI 3.14159265359
#define MF_TAU 6.28318530718

float mfAspect() MF_CONST { return info.y; }
vec2 mfOff(vec2 units) MF_CONST { return vec2(units.x / info.y, units.y); }
vec2 mfUnits(vec2 uv, vec2 o) MF_CONST { return vec2((uv.x - o.x) * info.y, uv.y - o.y); }
vec3 mfRgb(vec4 c) MF_CONST { return vec3(c.x, c.y, c.z); }
vec3 mfStraight(vec4 c) MF_CONST { return c.w > 0.0 ? vec3(c.x, c.y, c.z) / c.w : vec3(0.0); }
float mfLuma(vec3 c) MF_CONST { return dot(c, vec3(0.2126, 0.7152, 0.0722)); }
float mfSq(float x) MF_CONST { return x * x; }
vec4 mfPremul(vec3 c, float a) MF_CONST { return vec4(clamp(c, vec3(0.0), vec3(1.0)) * a, a); }
vec4 mfOver(vec4 top, vec4 under) MF_CONST { return top + under * (1.0 - top.w); }
vec2 mfRot(vec2 v, float a) MF_CONST
{
    float c = cos(a), s = sin(a);
    return vec2(c * v.x - s * v.y, s * v.x + c * v.y);
}
float mfHash(vec2 p) MF_CONST
{
    vec3 p3 = fract(vec3(p.x, p.y, p.x) * 0.1031);
    p3 += dot(p3, vec3(p3.y, p3.z, p3.x) + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}
float mfNoise(vec2 x) MF_CONST
{
    vec2 i = floor(x);
    vec2 f = x - i;
    f = f * f * (3.0 - 2.0 * f);
    float a = mfHash(i), b = mfHash(i + vec2(1.0, 0.0)), c = mfHash(i + vec2(0.0, 1.0)), d = mfHash(i + vec2(1.0, 1.0));
    return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}
float mfFbm(vec2 x) MF_CONST
{
    float sum = 0.0, amp = 0.5;
    for (int i = 0; i < 4; i++) {
        sum += amp * mfNoise(x);
        x = x * 2.03 + vec2(17.1, 9.7);
        amp *= 0.5;
    }
    return sum;
}
// A regular polygon's radius at `angle` (circumradius 1); round below 3 sides.
float mfPolygon(float angle, float sides) MF_CONST
{
    if (sides < 2.5)
        return 1.0;
    float seg = MF_TAU / sides;
    float local = mod(angle, seg) - seg * 0.5;
    return cos(seg * 0.5) / cos(local);
}
vec3 mfHsv(vec3 c) MF_CONST
{
    float mx = max(c.x, max(c.y, c.z)), mn = min(c.x, min(c.y, c.z));
    float d = mx - mn;
    float h = 0.0;
    if (d > 1e-6) {
        if (mx == c.x) h = mod((c.y - c.z) / d, 6.0);
        else if (mx == c.y) h = (c.z - c.x) / d + 2.0;
        else h = (c.x - c.y) / d + 4.0;
    }
    return vec3(h / 6.0, mx > 1e-6 ? d / mx : 0.0, mx);
}
vec3 mfFromHsv(vec3 c) MF_CONST
{
    vec3 k = clamp(abs(fract(vec3(c.x) + vec3(0.0, 2.0 / 3.0, 1.0 / 3.0)) * 6.0 - 3.0) - 1.0, vec3(0.0), vec3(1.0));
    return c.z * mix(vec3(1.0), k, c.y);
}
vec3 mfYuv(vec3 c) MF_CONST
{
    float y = mfLuma(c);
    return vec3(y, (c.z - y) / 1.8556, (c.x - y) / 1.5748);
}
vec3 mfFromYuv(vec3 c) MF_CONST
{
    float r = c.x + 1.5748 * c.z, b = c.x + 1.8556 * c.y;
    return vec3(r, (c.x - 0.2126 * r - 0.0722 * b) / 0.7152, b);
}
// Blend modes on straight color: 0 Normal, 1 Add, 2 Screen, 3 Multiply,
// 4 Overlay, 5 Soft Light, 6 Hard Light, 7 Color (hue and saturation of s).
float mfOverlay(float b, float s) MF_CONST { return b < 0.5 ? 2.0 * b * s : 1.0 - 2.0 * (1.0 - b) * (1.0 - s); }
float mfSoft(float b, float s) MF_CONST { return s <= 0.5 ? b - (1.0 - 2.0 * s) * b * (1.0 - b) : b + (2.0 * s - 1.0) * (sqrt(max(b, 0.0)) - b); }
vec3 mfBlend(float mode, vec3 b, vec3 s) MF_CONST
{
    if (mode < 0.5) return s;
    if (mode < 1.5) return min(b + s, vec3(1.0));
    if (mode < 2.5) return 1.0 - (1.0 - b) * (1.0 - s);
    if (mode < 3.5) return b * s;
    if (mode < 4.5) return vec3(mfOverlay(b.x, s.x), mfOverlay(b.y, s.y), mfOverlay(b.z, s.z));
    if (mode < 5.5) return vec3(mfSoft(b.x, s.x), mfSoft(b.y, s.y), mfSoft(b.z, s.z));
    if (mode < 6.5) return vec3(mfOverlay(s.x, b.x), mfOverlay(s.y, b.y), mfOverlay(s.z, b.z));
    // Color: the tint's hue and saturation at the picture's luminance.
    vec3 c = s + vec3(mfLuma(b) - mfLuma(s));
    float l = mfLuma(c), n = min(c.x, min(c.y, c.z)), x = max(c.x, max(c.y, c.z));
    if (n < 0.0) c = vec3(l) + (c - vec3(l)) * l / max(l - n, 1e-6);
    if (x > 1.0) c = vec3(l) + (c - vec3(l)) * (1.0 - l) / max(x - l, 1e-6);
    return c;
}

// A disk of 32 samples `r` units across.
vec4 mfDisk(vec2 uv, float r) MF_CONST
{
    vec4 sum = src(uv);
    for (int i = 0; i < 32; i++) {
        float rr = sqrt((float(i) + 0.5) / 32.0) * r;
        float a = float(i) * 2.39996323;
        sum += src(uv + mfOff(vec2(cos(a), sin(a)) * rr));
    }
    return sum / 33.0;
}
// 32 samples along an arc around p[0].xy (104) or toward and away from it
// (105), for a pixel `u` units from there.
vec4 mfSweep(int kind, vec2 u, float amount) MF_CONST
{
    vec4 sum = vec4(0.0);
    for (int i = 0; i < 32; i++) {
        float s = float(i) / 31.0;
        vec2 q;
        if (kind == 104) {
            q = mfRot(u, amount * (s - 0.5));
        } else {
            float dir = p[1].z;
            float k = dir < 0.5 ? s - 0.5 : (dir < 1.5 ? -s : s);
            q = u * (1.0 + amount * k);
        }
        sum += src(vec2(q.x / info.y + p[0].x, q.y + p[0].y));
    }
    return sum / 32.0;
}
// What glows: the color above `threshold`, premultiplied, faded by alpha.
vec3 mfBright(vec4 c, float threshold) MF_CONST
{
    vec3 s = mfStraight(c);
    return max(s - vec3(threshold), vec3(0.0)) / max(1.0 - threshold, 0.001) * c.w;
}
vec3 mfGlowAt(vec2 uv, float r, float threshold) MF_CONST
{
    vec3 sum = mfBright(src(uv), threshold);
    for (int i = 0; i < 16; i++) {
        float rr = sqrt((float(i) + 0.5) / 16.0) * r;
        float a = float(i) * 2.39996323;
        sum += mfBright(src(uv + mfOff(vec2(cos(a), sin(a)) * rr)), threshold);
    }
    return sum / 17.0;
}
// The light above p[1].x on 32 samples from `uv` toward p[0].xy.
vec3 mfRays(vec2 uv) MF_CONST
{
    vec3 sum = vec3(0.0);
    float total = 0.0;
    for (int i = 0; i < 32; i++) {
        float s = float(i) / 31.0;
        float w = 1.0 - s * p[1].y;
        sum += mfBright(src(mix(uv, vec2(p[0].x, p[0].y), s * p[0].z)), p[1].x) * w;
        total += w;
    }
    return sum / max(total, 0.001);
}
// Light added over a premultiplied color; alpha grows with the light.
vec4 mfAddLight(vec4 base, vec3 light) MF_CONST
{
    vec3 rgb = min(mfRgb(base) + light, vec3(1.0));
    return vec4(rgb, max(base.w, max(rgb.x, max(rgb.y, rgb.z))));
}

// ---- Blur & Sharpen ------------------------------------------------------------------

// Sharpen: more of what sets a pixel apart from the ring around it.
vec4 mfSharpened(vec4 here, vec4 ring) MF_CONST
{
    vec4 detail = here - ring;
    float edge = smoothstep(p[0].z, p[0].z + 0.04, abs(mfLuma(mfRgb(detail))));
    vec4 c = here + detail * (p[0].x * edge);
    return vec4(clamp(mfRgb(c), vec3(0.0), vec3(max(here.w, 0.0))), here.w);
}

vec4 mfBlurs(int kind, vec2 uv, vec4 here) MF_CONST
{
    if (kind == 100) { // Bokeh Blur: a shaped iris (or a picture's shape), highlights bloom
        float r = p[0].x;
        if (r < 0.0001)
            return here;
        // Under 1: smoothstep() needs a way up, or white itself is 0 / 0.
        float sides = p[0].y, rot = p[0].z, boost = p[0].w, threshold = min(p[1].y, 0.998);
        vec4 sum = vec4(0.0);
        float total = 0.0;
        if (p[1].x > 0.5) {
            for (int j = 0; j < 8; j++) {
                for (int i = 0; i < 8; i++) {
                    vec2 g = (vec2(float(i), float(j)) + 0.5) / 8.0;
                    float w = mfLuma(mfRgb(src1(g)));
                    vec4 c = src(uv + mfOff((g - 0.5) * 2.0 * r));
                    float lift = 1.0 + boost * 4.0 * smoothstep(threshold, 1.0, mfLuma(mfStraight(c)));
                    sum += c * (w * lift);
                    total += w * lift;
                }
            }
        } else {
            for (int i = 0; i < 48; i++) {
                float a = float(i) * 2.39996323;
                float rr = sqrt((float(i) + 0.5) / 48.0) * r * mfPolygon(a - rot, sides);
                vec4 c = src(uv + mfOff(vec2(cos(a), sin(a)) * rr));
                float lift = 1.0 + boost * 4.0 * smoothstep(threshold, 1.0, mfLuma(mfStraight(c)));
                sum += c * lift;
                total += lift;
            }
        }
        return total > 0.0001 ? sum / total : here;
    }
    if (kind == 101) { // Channel Blur: each channel its own radius, in RGB, HSV or YUV
        vec4 radius = p[0];
        float mode = p[1].x;
        float rmax = max(max(radius.x, radius.y), max(radius.z, radius.w));
        if (rmax < 0.0001)
            return here;
        vec4 sumA = vec4(0.0), sumB = vec4(0.0), total = vec4(0.0);
        for (int i = 0; i < 33; i++) {
            float rr = i == 0 ? 0.0 : sqrt((float(i) - 0.5) / 32.0) * rmax;
            float a = float(i) * 2.39996323;
            vec4 c = src(uv + mfOff(vec2(cos(a), sin(a)) * rr));
            vec4 w = vec4(1.0);
            if (i > 0)
                w = vec4(radius.x > 0.0001 ? exp(-2.0 * rr * rr / (radius.x * radius.x)) : 0.0,
                         radius.y > 0.0001 ? exp(-2.0 * rr * rr / (radius.y * radius.y)) : 0.0,
                         radius.z > 0.0001 ? exp(-2.0 * rr * rr / (radius.z * radius.z)) : 0.0,
                         radius.w > 0.0001 ? exp(-2.0 * rr * rr / (radius.w * radius.w)) : 0.0);
            total += w;
            if (mode < 0.5) {
                sumA += c * w;
            } else if (mode < 1.5) {
                vec3 h = mfHsv(mfStraight(c));
                // Hue as an angle (weighted by alpha), saturation, value.
                sumA += vec4(cos(h.x * MF_TAU) * c.w * w.x, sin(h.x * MF_TAU) * c.w * w.x, h.y * c.w * w.y, h.z * c.w * w.z);
                sumB += vec4(c.w * w.y, c.w * w.z, c.w * w.w, 0.0);
            } else {
                vec3 y = mfYuv(mfStraight(c));
                sumA += vec4(y.x * c.w * w.x, y.y * c.w * w.y, y.z * c.w * w.z, c.w * w.w);
                sumB += vec4(c.w * w.x, c.w * w.y, c.w * w.z, 0.0);
            }
        }
        if (mode < 0.5)
            return sumA / max(total, vec4(0.0001));
        if (mode < 1.5) {
            float alpha = sumB.z / max(total.w, 0.0001);
            float hue = fract(atan(sumA.y, sumA.x) / MF_TAU + 1.0);
            float sat = sumA.z / max(sumB.x, 0.0001), val = sumA.w / max(sumB.y, 0.0001);
            return mfPremul(mfFromHsv(vec3(hue, sat, val)), alpha);
        }
        float alpha = sumA.w / max(total.w, 0.0001);
        vec3 yuv = vec3(sumA.x / max(sumB.x, 0.0001), sumA.y / max(sumB.y, 0.0001), sumA.z / max(sumB.z, 0.0001));
        return mfPremul(mfFromYuv(yuv), alpha);
    }
    if (kind == 102) { // Compound Blur: another layer's brightness says how much
        // Without a layer chosen, the clip's own brightness.
        float l = mfLuma(mfRgb(p[0].z > 0.5 ? here : src1(uv)));
        if (p[0].y > 0.5) l = 1.0 - l;
        float r = p[0].x * l;
        return r > 0.0001 ? MF_DISK(uv, r) : here;
    }
    if (kind == 103) { // Focus Blur: sharp inside an area, blurred outside
        vec2 u = mfRot(mfUnits(uv, vec2(p[0].x, p[0].y)), -p[1].w);
        float hw = max(p[0].z, 0.0001), hh = max(p[0].w, 0.0001);
        float mode = p[1].z;
        float d;
        if (mode < 0.5) d = max(abs(u.x) - hw, abs(u.y) - hh);
        else if (mode < 1.5) d = (length(u / vec2(hw, hh)) - 1.0) * min(hw, hh);
        else d = abs(u.y) - hh;
        float r = p[1].x * smoothstep(0.0, max(p[1].y, 0.0001), d);
        return r > 0.0001 ? MF_DISK(uv, r) : here;
    }
    if (kind == 104 || kind == 105) { // Radial Blur (spin), Zoom Blur
        vec2 o = vec2(p[0].x, p[0].y);
        vec2 u = mfUnits(uv, o);
        float dist = length(u);
        float fall = smoothstep(p[0].w, p[0].w + max(p[1].x, 0.0001), dist);
        float amount = p[0].z * fall;
        if (kind == 104 && p[1].y >= 2.0) {
            float slice = floor(fract(atan(u.y, u.x) / MF_TAU + 1.0) * p[1].y);
            amount *= mod(slice, 2.0) < 0.5 ? 1.0 : -1.0;
        }
        if (abs(amount) < 0.00001)
            return here;
        return MF_SWEEP(kind, u, amount);
    }
    // 106 Sharpen: edge contrast against a ring around the pixel
    float r = max(p[0].y, info.w);
    vec4 ring = vec4(0.0);
    for (int i = 0; i < 8; i++) {
        float a = float(i) * MF_TAU / 8.0;
        ring += src(uv + mfOff(vec2(cos(a), sin(a)) * r));
    }
    ring = ring / 8.0;
    return mfSharpened(here, ring);
}

// ---- Color, Generate and Distort -----------------------------------------------------

vec4 mfGenerate(int kind, vec2 uv, vec4 here) MF_CONST
{
    if (kind == 110 || kind == 112) {
        // Gradient Tint and Gradient: where along the gradient this pixel is.
        float type = p[0].x;
        vec2 o = vec2(p[3].x, p[3].y);
        vec2 u = mfUnits(uv, o);
        float len = max(p[3].z, 0.0001);
        float t;
        if (type < 0.5) t = dot(u, vec2(cos(p[0].y), sin(p[0].y))) / len + 0.5;
        else if (type < 1.5) t = length(u) / len;
        else t = mfLuma(mfStraight(here));
        if (kind == 112 && p[0].z > 1.0) {
            float r = t * p[0].z;
            t = p[5].x > 0.5 ? 1.0 - abs(1.0 - mod(r, 2.0)) : fract(r);
        }
        t = clamp(t, 0.0, 1.0);
        // Feather 1 is the plain ramp; less squeezes it toward a hard edge.
        float f = max(clamp(p[0].w, 0.0, 1.0), 0.002);
        t = clamp((t - 0.5) / f + 0.5, 0.0, 1.0);
        vec3 g = mix(mfRgb(p[1]), mfRgb(p[2]), t);
        if (kind == 110) {
            vec3 s = mfStraight(here);
            vec3 tinted = mfBlend(p[4].x, s, g);
            return mfPremul(mix(s, tinted, p[4].y), here.w);
        }
        // Gradient: grain to break up banding, then 8-bit or dithered.
        float n = mfHash(uv * vec2(1.0 / max(info.z, 1e-6), 1.0 / max(info.w, 1e-6))) - 0.5;
        g += vec3(n * p[3].w * 0.08);
        if (p[4].x > 0.5)
            g += vec3((mfHash(uv * 917.0 + vec2(3.1, 7.7)) - 0.5) / 255.0);
        else
            g = floor(g * 255.0 + 0.5) / 255.0;
        vec4 gen = mfPremul(g, here.w);
        return mix(gen, here, clamp(p[4].y, 0.0, 1.0));
    }
    if (kind == 111) { // Fill: a solid color that keeps the layer's alpha
        vec3 color = mfRgb(p[0]);
        float opacity = p[0].w;
        if (p[1].x > 0.5)
            return here + vec4(color, 1.0) * ((1.0 - here.w) * opacity);
        return mix(here, vec4(color * here.w, here.w), opacity);
    }
    // 113 Magnify: a lens with soft edge, border and drop shadow
    vec2 o = vec2(p[0].x, p[0].y);
    float size = max(p[0].z, 0.0001), mag = max(p[0].w, 0.01);
    float soft = p[1].x, bw = p[1].y;
    bool square = p[3].y > 0.5;
    vec2 u = mfUnits(uv, o);
    float d = square ? max(abs(u.x), abs(u.y)) : length(u);
    vec2 us = u - vec2(p[1].w, p[1].w);
    float ds = square ? max(abs(us.x), abs(us.y)) : length(us);
    float shadow = (1.0 - smoothstep(size + bw - p[3].x, size + bw + p[3].x + 0.0001, ds)) * p[1].z;
    vec4 c = mfOver(vec4(0.0, 0.0, 0.0, shadow), here);
    float rim = 1.0 - smoothstep(size + bw - 0.002, size + bw, d);
    c = mix(c, vec4(mfRgb(p[2]), 1.0), rim * step(0.0001, bw));
    float lens = 1.0 - smoothstep(size - soft - 0.0001, size, d);
    vec4 magnified = src(o + (uv - o) / mag);
    return mix(c, magnified, lens);
}

// ---- Lights & Glows ------------------------------------------------------------------

vec4 mfLights(int kind, vec2 uv, vec4 here) MF_CONST
{
    if (kind == 120) { // Echo Glow: a glow repeated as fading trails
        float threshold = p[0].x, r = p[0].y, echoes = p[0].w;
        vec2 dir = mfOff(vec2(cos(p[1].x), sin(p[1].x)) * p[1].y);
        vec3 light = vec3(0.0);
        float weight = 1.0;
        for (int k = 0; k < 6; k++) {
            if (float(k) > echoes)
                break;
            light += mfGlowAt(uv - dir * float(k), r * (1.0 + float(k) * 0.3), threshold) * weight;
            weight *= p[1].z;
        }
        vec3 tint = mix(vec3(1.0), mfRgb(p[2]), p[2].w);
        return mfAddLight(here, light * tint * p[0].z);
    }
    if (kind == 121) { // Edge Glow: the outlines glow
        float r = p[0].y;
        vec3 sum = vec3(0.0);
        for (int i = 0; i < 16; i++) {
            float rr = sqrt((float(i) + 0.5) / 16.0) * r;
            float a = float(i) * 2.39996323;
            vec2 q = uv + mfOff(vec2(cos(a), sin(a)) * rr);
            vec2 t = vec2(info.z, info.w) * 1.5;
            vec4 l = src(q - vec2(t.x, 0.0)), rt = src(q + vec2(t.x, 0.0)), up = src(q - vec2(0.0, t.y)), dn = src(q + vec2(0.0, t.y));
            float gx, gy;
            if (p[0].w > 0.5) { gx = rt.w - l.w; gy = dn.w - up.w; }
            else { gx = mfLuma(mfRgb(rt)) - mfLuma(mfRgb(l)); gy = mfLuma(mfRgb(dn)) - mfLuma(mfRgb(up)); }
            float e = max(length(vec2(gx, gy)) - p[0].x, 0.0);
            sum += vec3(e);
        }
        return mfAddLight(here, mfRgb(p[1]) * sum.x / 16.0 * p[0].z * 4.0);
    }
    if (kind == 122) { // Glint: star sparkles on the highlights
        float threshold = p[0].x, len = p[0].y, rays = clamp(p[0].w, 2.0, 8.0);
        vec3 light = vec3(0.0);
        for (int k = 0; k < 8; k++) {
            if (float(k) >= rays)
                break;
            float a = p[1].x + float(k) * MF_PI / rays;
            vec2 dir = mfOff(vec2(cos(a), sin(a)) * len);
            for (int s = 1; s <= 8; s++) {
                float f = float(s) / 8.0;
                float w = mfSq(1.0 - f);
                light += (mfBright(src(uv + dir * f), threshold) + mfBright(src(uv - dir * f), threshold)) * w;
            }
        }
        return mfAddLight(here, light * mfRgb(p[2]) * (p[0].z / rays));
    }
    if (kind == 123) { // Lens Flare: classic, anamorphic, starburst or ring
        vec2 o = vec2(p[0].x, p[0].y);
        vec2 u = mfUnits(uv, o);
        float shape = p[0].w;
        float d = length(u);
        float core = exp(-d * d * 60.0) * 1.5 + exp(-d * 6.0) * 0.25;
        vec2 ru = mfRot(u, p[1].y);
        float streak = exp(-abs(ru.y) * 90.0) * exp(-abs(ru.x) * (shape > 0.5 && shape < 1.5 ? 0.6 : 3.0)) * p[1].x;
        float extra = 0.0;
        if (shape > 1.5 && shape < 2.5) {
            float a = atan(ru.y, ru.x);
            extra = pow(abs(cos(a * 6.0)), 40.0) * exp(-d * 4.0) * 0.8;
        }
        if (shape > 2.5)
            extra = exp(-mfSq((d - 0.18) * 40.0)) * 0.5;
        // Ghosts along the line through the frame's middle.
        vec2 toMid = mfUnits(vec2(0.5), o);
        float ghosts = 0.0;
        for (int k = 1; k <= 4; k++) {
            vec2 g = u - toMid * (float(k) * 0.5);
            ghosts += exp(-dot(g, g) * (200.0 + float(k) * 150.0)) * 0.25;
        }
        vec3 light = mfRgb(p[2]) * (core + streak + extra + ghosts) * p[0].z;
        return mfAddLight(here, light);
    }
    if (kind == 124) { // Light Leaks: drifting warm light, with an occasional flare
        vec2 u = mfUnits(uv, vec2(0.5));
        float time = p[0].z, seed = p[0].w * 5.3;
        float scale = max(p[0].y, 0.05);
        float f1 = mfFbm(u * scale * 1.3 + vec2(seed + time * 0.15, seed * 0.7 - time * 0.05));
        float f2 = mfFbm(u * scale * 2.1 - vec2(time * 0.11, seed));
        float leak = smoothstep(0.35, 0.85, f1) * (0.4 + f2);
        vec3 tint = mix(mfRgb(p[1]), mfRgb(p[2]), f2);
        vec2 fu = mfUnits(uv, vec2(p[3].y, p[3].z));
        float flare = exp(-dot(fu, fu) * 3.0) * p[3].x;
        return mfAddLight(here, tint * (leak * p[0].x * 1.5 + flare));
    }
    if (kind == 125) { // RGB Split
        vec2 off = mfOff(vec2(p[0].x, p[0].y));
        if (p[0].z > 0.5)
            off = (uv - vec2(p[1].x, p[1].y)) * p[0].x;
        vec4 r = src(uv + off), b = src(uv - off);
        vec4 split = vec4(r.x, here.y, b.z, max(here.w, max(r.w, b.w)));
        return mix(here, split, p[0].w);
    }
    if (kind == 126) { // Volumetric Rays: light streams from the bright parts
        return mfAddLight(here, MF_RAYS(uv) * mfRgb(p[2]) * p[0].w * 2.0);
    }
    if (kind == 128) { // Light Sweep: a soft band of light crosses the layer
        vec2 d = vec2(cos(p[0].y), sin(p[0].y));
        float extent = 0.5 * (abs(d.x) * mfAspect() + abs(d.y));
        float hw = p[0].z * 0.5;
        float centre = mix(-extent - hw, extent + hw, p[0].x);
        float dist = abs(dot(mfUnits(uv, vec2(0.5, 0.5)), d) - centre);
        float soft = max(hw * p[0].w, 0.0001);
        float band = 1.0 - smoothstep(hw - soft, hw, dist);
        if (band <= 0.0)
            return here;
        vec3 light = mfRgb(p[1]) * band * p[2].x;
        if (p[2].y > 0.5)
            return vec4(min(mfRgb(here) + light * here.w, vec3(here.w)), here.w);
        return mfAddLight(here, light);
    }
    // 127 Wonder Glow: a wide radiant bloom with richer color
    float threshold = p[0].x, r = p[0].y;
    vec3 wide = mfGlowAt(uv, r, threshold), tight = mfGlowAt(uv, r * 0.3, threshold);
    vec3 glow = wide * 0.6 + tight * 0.8;
    float l = mfLuma(glow);
    glow = max(vec3(l) + (glow - vec3(l)) * p[0].w, vec3(0.0));
    vec3 tint = mix(vec3(1.0), mfRgb(p[1]), p[1].w);
    return mfAddLight(here, glow * tint * p[0].z * 1.5);
}

// ---- Stylize -------------------------------------------------------------------------

float mfAlphaAt(vec2 uv, float r) MF_CONST
{
    float sum = src(uv).w;
    for (int i = 0; i < 8; i++) {
        float a = float(i) * MF_TAU / 8.0;
        sum += src(uv + mfOff(vec2(cos(a), sin(a)) * r)).w;
    }
    return sum / 9.0;
}

// Bevel Alpha (130) and Bevel & Emboss (136), lit by the alpha's slope.
vec4 mfBevel(int kind, vec4 here, float gx, float gy) MF_CONST
{
    float depth = kind == 136 ? p[0].y : 1.0;
    vec3 n = normalize(vec3(-gx * depth * 2.0, -gy * depth * 2.0, 1.0));
    float angle = kind == 136 ? p[0].z : p[0].y;
    vec3 light = normalize(vec3(cos(angle), sin(angle), 0.8));
    float shade = dot(n, light) - light.z;
    if (kind == 130) {
        vec3 s = mfStraight(here);
        vec3 lit = shade > 0.0 ? s + mfRgb(p[1]) * shade * p[0].z : s * (1.0 + shade * p[0].z);
        return mfPremul(lit, here.w);
    }
    // 0 Inner Bevel (on the layer), 1 Outer Bevel (around it, under),
    // 2 Emboss (both), 3 Pillow Emboss (lit one way inside, the other outside).
    float style = p[3].x;
    float inside = here.w;
    float where = style < 0.5 ? inside : (style < 1.5 ? 1.0 - inside : 1.0);
    if (style > 2.5)
        shade = shade * (2.0 * inside - 1.0);
    float hiA = clamp(max(shade, 0.0) * p[1].w * where * 4.0, 0.0, 1.0);
    float loA = clamp(max(-shade, 0.0) * p[2].w * where * 4.0, 0.0, 1.0);
    if (style > 0.5 && style < 1.5) {
        vec4 under = vec4(mfRgb(p[1]) * hiA + mfRgb(p[2]) * loA * (1.0 - hiA), hiA + loA * (1.0 - hiA));
        return mfOver(here, under);
    }
    vec3 s = mfRgb(here);
    s = mix(s, mfRgb(p[1]) * here.w, hiA);
    s = mix(s, mfRgb(p[2]) * here.w, loA);
    vec4 c = vec4(s, here.w);
    if (style > 1.5) {
        vec4 under = vec4(mfRgb(p[1]) * hiA * (1.0 - inside) + mfRgb(p[2]) * loA * (1.0 - inside), (hiA + loA) * (1.0 - inside));
        c = mfOver(c, vec4(min(mfRgb(under), vec3(1.0)), min(under.w, 1.0)));
    }
    return c;
}

vec4 mfStylize(int kind, vec2 uv, vec4 here) MF_CONST
{
    if (kind == 130 || kind == 136) {
        // Bevel Alpha and Bevel & Emboss: the alpha's slope, lit.
        float size = max(p[0].x, info.w);
        float soft = kind == 136 ? max(p[0].w, info.w) : size * 0.5;
        vec2 dx = vec2(size / info.y, 0.0), dy = vec2(0.0, size);
        float gx = mfAlphaAt(uv + dx, soft) - mfAlphaAt(uv - dx, soft);
        float gy = mfAlphaAt(uv + dy, soft) - mfAlphaAt(uv - dy, soft);
        return mfBevel(kind, here, gx, gy);
    }
    if (kind == 131) { // Long Shadow: a flat shadow cast far along an angle
        vec2 dir = mfOff(vec2(cos(p[0].x), sin(p[0].x)) * p[0].y);
        float shadow = 0.0;
        for (int i = 1; i <= 40; i++) {
            float s = float(i) / 40.0;
            float a = src(uv - dir * s).w * (1.0 - s * p[0].w);
            shadow = max(shadow, a);
        }
        shadow *= p[0].z;
        return mfOver(here, vec4(mfRgb(p[1]) * shadow, shadow));
    }
    if (kind == 132) { // Mosaic: grid, hexagons or polygons, with soft edges
        float cell = max(p[0].x, 2.0 * info.w);
        float type = p[0].y, soft = p[0].z, seed = p[0].w;
        vec2 u = mfUnits(uv, vec2(0.0)) / cell;
        vec2 best = vec2(0.0), second = vec2(0.0);
        float d1 = 1e9, d2 = 1e9;
        if (type < 0.5) {
            vec2 c = floor(u) + 0.5;
            best = c;
            vec2 f = abs(u - c);
            d1 = 0.0;
            d2 = (0.5 - max(f.x, f.y)) * 2.0;
            vec2 away = f.x > f.y ? vec2(sign(u.x - c.x), 0.0) : vec2(0.0, sign(u.y - c.y));
            second = c + away;
        } else {
            for (int j = -1; j <= 1; j++) {
                for (int i = -1; i <= 1; i++) {
                    vec2 c;
                    if (type < 1.5) {
                        // Hexagons: rows offset by half a cell.
                        float row = floor(u.y / 0.866) + float(j);
                        float shift = mod(row, 2.0) * 0.5;
                        c = vec2(floor(u.x - shift) + float(i) + 0.5 + shift, (row + 0.5) * 0.866);
                    } else {
                        vec2 g = floor(u) + vec2(float(i), float(j));
                        c = g + vec2(mfHash(g + seed), mfHash(g + seed + 17.0)) * 0.8 + 0.1;
                    }
                    float d = length(u - c);
                    if (d < d1) { d2 = d1; second = best; d1 = d; best = c; }
                    else if (d < d2) { d2 = d; second = c; }
                }
            }
            d2 = d2 - d1;
        }
        vec4 a = src(vec2(best.x * cell / info.y, best.y * cell));
        vec4 b = src(vec2(second.x * cell / info.y, second.y * cell));
        float k = soft > 0.001 ? 0.5 + 0.5 * smoothstep(0.0, soft, d2) : 1.0;
        return mix(b, a, k);
    }
    if (kind == 133) { // Posterize: steps, phase per channel, saturation, exposure, alpha steps
        float steps = max(p[0].x, 2.0);
        vec3 s = mfStraight(here) * pow(2.0, p[0].w);
        float l = mfLuma(s);
        s = max(vec3(l) + (s - vec3(l)) * p[0].z, vec3(0.0));
        vec3 phase = vec3(0.0, 1.0 / 3.0, 2.0 / 3.0) * p[0].y;
        vec3 q = (floor(clamp(s, 0.0, 1.0) * (steps - 1.0) + 0.5 + phase) - phase) / (steps - 1.0);
        q = clamp(q, 0.0, 1.0);
        float a = here.w;
        if (p[1].y >= 2.0)
            a = floor(a * (p[1].y - 1.0) + 0.5) / (p[1].y - 1.0);
        vec3 c = mix(mfStraight(here), q, p[1].x);
        return mfPremul(c, a);
    }
    if (kind == 134) { // Strobe Light: a flash of color (or transparency) over the layer
        float level = p[0].x;
        if (p[0].y > 0.5)
            return here * (1.0 - level);
        return mix(here, vec4(mfRgb(p[1]) * here.w, here.w), level);
    }
    // 135 Emboss: relief from brightness, lit at an angle, with refraction and blend modes
    float r = max(p[0].z, info.w);
    vec2 d = mfOff(vec2(cos(p[0].y), sin(p[0].y)) * r);
    vec2 d2 = mfOff(vec2(-sin(p[0].y), cos(p[0].y)) * r);
    float h1 = mfLuma(mfStraight(src(uv + d))), h0 = mfLuma(mfStraight(src(uv - d)));
    float k1 = mfLuma(mfStraight(src(uv + d2))), k0 = mfLuma(mfStraight(src(uv - d2)));
    float relief = (h1 - h0) * p[0].x;
    vec2 slope = vec2(h1 - h0, k1 - k0);
    vec4 base = src(uv + mfOff(slope * p[0].w * 0.05));
    vec3 emboss = vec3(clamp(0.5 + relief, 0.0, 1.0));
    emboss = mix(emboss, emboss * mfRgb(p[2]) * 2.0, p[1].y);
    vec3 out3 = mfBlend(p[1].x, mfStraight(base), emboss);
    return mfPremul(out3, max(base.w, here.w));
}

// ---- Transform -----------------------------------------------------------------------

vec4 mfTransform(int kind, vec2 uv, vec4 here) MF_CONST
{
    if (kind == 140) { // Rounded Crop
        vec2 lo = vec2(p[0].x, p[0].y), hi = vec2(1.0 - p[0].z, 1.0 - p[0].w);
        vec2 c = (lo + hi) * 0.5;
        vec2 halfSize = vec2((hi.x - lo.x) * 0.5 * info.y, (hi.y - lo.y) * 0.5);
        if (halfSize.x <= 0.0 || halfSize.y <= 0.0)
            return vec4(0.0);
        float radius = min(p[1].x, min(halfSize.x, halfSize.y));
        vec2 q = abs(mfUnits(uv, c)) - halfSize + vec2(radius);
        float d = length(max(q, vec2(0.0))) + min(max(q.x, q.y), 0.0) - radius;
        float feather = max(p[1].y, info.w);
        return here * clamp(0.5 - d / feather, 0.0, 1.0);
    }
    if (kind == 141) { // Stroke: an outline outside, centered on or inside the edge
        float w = max(p[0].x, info.w);
        float position = p[0].y;
        float reach = position < 0.5 ? w : (position < 1.5 ? w * 0.5 : 0.0);
        float inward = position < 0.5 ? 0.0 : (position < 1.5 ? w * 0.5 : w);
        float grown = here.w, shrunk = here.w;
        for (int i = 0; i < 32; i++) {
            float a = float(i) * MF_TAU / 32.0;
            vec2 dir = vec2(cos(a), sin(a));
            if (reach > 0.0) {
                grown = max(grown, src(uv + mfOff(dir * reach)).w);
                grown = max(grown, src(uv + mfOff(dir * reach * 0.5)).w);
            }
            if (inward > 0.0) {
                shrunk = min(shrunk, src(uv + mfOff(dir * inward)).w);
                shrunk = min(shrunk, src(uv + mfOff(dir * inward * 0.5)).w);
            }
        }
        float ring = clamp(grown - shrunk, 0.0, 1.0) * p[0].z;
        vec4 stroke = vec4(mfRgb(p[1]) * ring, ring);
        if (position < 0.5)
            return mfOver(here, stroke);
        return mfOver(stroke, here * (1.0 - ring));
    }
    if (kind == 142) { // Motion Tile: the picture tiled, mirrored and offset
        vec2 o = vec2(p[0].x, p[0].y);
        vec2 tile = max(vec2(p[0].z, p[0].w), vec2(0.01));
        vec2 q = (uv - o) / tile + 0.5;
        vec2 cell = floor(q);
        if (p[1].z > 0.5) q.x += mod(cell.y, 2.0) * p[1].y;
        else q.y += mod(cell.x, 2.0) * p[1].y;
        cell = floor(q);
        vec2 f = q - cell;
        if (p[1].x > 0.5) {
            if (mod(cell.x, 2.0) > 0.5) f.x = 1.0 - f.x;
            if (mod(cell.y, 2.0) > 0.5) f.y = 1.0 - f.y;
        }
        return src(f);
    }
    // 143 3D Rotate: the picture turned in 3D, seen through a lens
    float sx = p[0].x * uv.x + p[0].y * uv.y + p[0].z;
    float sy = p[1].x * uv.x + p[1].y * uv.y + p[1].z;
    float sz = p[2].x * uv.x + p[2].y * uv.y + p[2].z;
    if (sz <= 0.000001)
        return vec4(0.0);
    vec2 q = vec2(sx / sz, sy / sz);
    vec2 inside = min(q, vec2(1.0) - q) / vec2(max(info.z, 1e-6), max(info.w, 1e-6));
    float edge = clamp(min(inside.x, inside.y) + 0.5, 0.0, 1.0);
    if (p[3].x > 0.5 && p[3].y < 0.5)
        return vec4(0.0); // the back faces the viewer and Show Back is off
    return edge > 0.0 ? src(clamp(q, vec2(0.0), vec2(1.0))) * edge : vec4(0.0);
}

vec4 modernFx(int kind, vec2 uv) MF_CONST
{
    vec4 here = src(uv);
    if (kind < 110) return mfBlurs(kind, uv, here);
    if (kind < 120) return mfGenerate(kind, uv, here);
    if (kind < 130) return mfLights(kind, uv, here);
    if (kind < 140) return mfStylize(kind, uv, here);
    return mfTransform(kind, uv, here);
}
