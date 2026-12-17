// Included by fx.frag (FX_FAMILY 2: modes 0 to 2, a source converted,
// cropped and graded into a layer) and fx_composite.frag (FX_FAMILY 1:
// modes 3 to 7, every other pass). One shader for all of them made each
// composite, solid and blur draw pay the registers of the source path, the
// largest by far, which lowers occupancy on Intel Gen7-9, Vega and old GL
// drivers (#99). GpuRenderer picks fx.frag only for a layer's source draw.
// Every pass of the renderer in one shader, picked by misc.x:
// 0 RGBA source, 1 YUV 4:2:0, 2 NV12 (8 or 16-bit planes): convert, crop and grade into a layer
// 3 solid color, 4 one direction of a Gaussian blur, 5 composite a layer,
// 6 blend a layer onto the backdrop with one of Premiere's blend modes,
// 7 the scopes' copy: crop.xy/zw (a part of t0, top-left origin) with
// Viewer Gamma undone (raised to 1 / fx3.y).

layout(location = 0) in vec2 vUv;
layout(location = 1) in vec2 vPos;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform Fx {
    mat4 mvp;
    mat4 model;
    mat4 yuv;       // YUV to RGB, offsets in the last column
    vec4 crop;      // left, top, right, bottom as fractions
    vec4 c1;        // exposure, contrast, highlights, shadows
    vec4 c2;        // whites, blacks, temperature, tint
    vec4 c3;        // saturation, vibrance, black & white, invert
    vec4 tintBlack; // rgb, amount
    vec4 tintWhite; // rgb, size of the Lumetri look table in t3 (0 for none)
    vec4 misc;      // mode, flip y, opacity, grade on
    vec4 wipe;      // HDR timelines: working space (0 SDR, 1 PQ, 2 HLG), an SDR source to lift into it, output conversion (final pass: 0 none, 1 to SDR, 2 to PQ, 3 to HLG); premultiplied source
    vec4 solid;     // rgba
    vec4 blur;      // step x, step y, radius in texels; Lumetri HDR Specular (layers)
    vec4 seq;       // viewport x, y, width, height in target pixels
    vec4 fx1;       // mosaic x, mosaic y, flips (1 h, 2 v), sharpen
    vec4 fx2;       // key on, tolerance, softness, spill
    vec4 keyColor;  // rgb, dominant channel
    vec4 fx3;       // brightness, gamma, vignette amount, vignette midpoint
    vec4 fx4;       // vignette feather, source texel width and height, blend mode
    vec4 mask1;     // mask shape, Mask Opacity (negative inverted), feather and expansion in uv
    vec4 mask2;     // mask x, y, width, height in uv
    vec4 fx5;       // mirror on, mirror center x, y (uv), mirror angle (radians)
    vec4 fx6;       // noise amount, noise in color, noise seed, lens curvature
    vec4 fx7;       // unsharp amount (fraction), radius in source pixels, threshold (0..1), mask rotation (radians)
    vec4 fx8;       // track matte on, luma, reverse; Composite in Linear Color (1 to linear, 2 back; an HDR sequence's working space in wipe.x)
    vec4 fx9;       // transfer (0 SDR, 1 PQ, 2 HLG), sample scale for 16-bit planes, LUT tetrahedral, HDR graphics white (nits)
    vec4 fx10;      // padding around the layer as a fraction of the texture (x, y), silhouette on, exposure in linear light
    vec4 fx11;      // silhouette color rgb, Field Options (1 keep upper field, 2 keep lower, 3 flicker removal)
    vec4 fx12;      // HDR tone mapping: method (0 clip, 1 neutral, 2 filmic), SDR Conform gain, contrast, knee
    vec4 fx13;      // HDR tone mapping: highlight saturation (1 keeps all), gamut compression on; vignette roundness; Lumetri HDR White (nits)
    vec4 fx14;      // Style Vignette: center x, y (uv), angle (radians), aspect
    vec4 fx15;      // Style Vignette: amount, size, feather, roundness
    vec4 fx16;      // Style Vignette: color (0 black, 1 white), softness, opacity
};

layout(binding = 1) uniform sampler2D t0;
layout(binding = 2) uniform sampler2D t1;
layout(binding = 3) uniform sampler2D t2;
layout(binding = 4) uniform sampler2D t3; // Lumetri look: N slices of N x N, blue picks the slice
layout(binding = 5) uniform sampler2D t4; // masks drawn across the layer: red Opacity's polygon or path, green Lumetri's

float luma(vec3 c) { return dot(c, vec3(0.2126, 0.7152, 0.0722)); }

// A loop bound the shader compiler can't see through (fx7.y, a radius, is
// never that low), so it keeps one copy of the loop body instead of
// unrolling it. The source reads and their camera-log conversions are big;
// unrolled into every tap they made the Metal compile take over a minute
// (the window stays blank until it's done).
int rolled(int n) { return fx7.y < -1e30 ? 0 : n; }
// Inside a rolled() loop Direct3D's fxc fails (X3511) on anything that
// forces an unroll: an implicit-gradient texture() or indexing a vector by
// the loop counter. So every read here is textureLod(..., 0.0), the same
// texel since the textures have no mipmaps (gpurenderer.cpp's sampler uses
// no mip filter), and loops pick vector components with a one-hot dot().

// Keep in step with gradePixel() in compositor.cpp, the software path.
vec3 gradeSdr(vec3 c)
{
    if (fx10.w > 0.5)   // color space aware: exposure scales light, not the encoded signal
        c = pow(pow(max(c, vec3(0.0)), vec3(2.4)) * exp2(c1.x), vec3(1.0 / 2.4));
    else
        c *= exp2(c1.x);
    float l = luma(c);
    c += c1.z * 0.005 * smoothstep(0.4, 1.0, l);
    c += c1.w * 0.005 * (1.0 - smoothstep(0.0, 0.6, l));
    c = (c - 0.5) * (1.0 + c1.y * 0.01) + 0.5;
    c = c * (1.0 + c2.x * 0.005) + c2.y * 0.005;
    c.r += c2.z * 0.003;
    c.b -= c2.z * 0.003;
    c.g -= c2.w * 0.003;
    l = luma(c);
    c = vec3(l) + (c - vec3(l)) * (c3.x * 0.01);
    float mx = max(c.r, max(c.g, c.b));
    float mn = min(c.r, min(c.g, c.b));
    c = vec3(l) + (c - vec3(l)) * (1.0 + c3.y * 0.01 * (1.0 - clamp(mx - mn, 0.0, 1.0)));
    c += (vec3(l) - c) * c3.z;
    c += (vec3(1.0) - 2.0 * c) * c3.w;
    if (tintBlack.a > 0.0) {
        vec3 mapped = mix(tintBlack.rgb, tintWhite.rgb, clamp(l, 0.0, 1.0));
        c += (mapped - c) * tintBlack.a;
    }
    c += vec3(fx3.x);
    if (abs(fx3.y - 1.0) > 0.0001)
        c = pow(max(c, vec3(0.0)), vec3(1.0 / max(fx3.y, 0.01)));
    return clamp(c, 0.0, 1.0);
}

// Trilinear lookup in the 3D table laid out flat in t3: bilinear inside
// two neighboring blue slices, then mixed between them.
vec3 applyLut(vec3 c, float n)
{
    c = clamp(c, 0.0, 1.0) * (n - 1.0);
    float slice = floor(c.b);
    float next = min(slice + 1.0, n - 1.0);
    float f = c.b - slice;
    vec2 inSlice = vec2((c.r + 0.5) / (n * n), (c.g + 0.5) / n);
    vec3 a = textureLod(t3, inSlice + vec2(slice / n, 0.0), 0.0).rgb;
    vec3 b = textureLod(t3, inSlice + vec2(next / n, 0.0), 0.0).rgb;
    return mix(a, b, f);
}

// Project Settings > 3D LUT Interpolation: Tetrahedral. Each corner is read
// at its texel's center, so the bilinear sampler returns it exactly. Keep in
// step with ColorLut::applyTetrahedral() in colorlut.cpp.
vec3 lutAt(vec3 i, float n)
{
    return textureLod(t3, vec2((i.b * n + i.r + 0.5) / (n * n), (i.g + 0.5) / n), 0.0).rgb;
}
vec3 applyLutTetra(vec3 c, float n)
{
    c = clamp(c, 0.0, 1.0) * (n - 1.0);
    vec3 b = min(floor(c), vec3(n - 2.0));
    vec3 f = c - b;
    vec3 c000 = lutAt(b, n);
    vec3 c111 = lutAt(b + vec3(1.0), n);
    if (f.r > f.g) {
        if (f.g > f.b)
            return (1.0 - f.r) * c000 + (f.r - f.g) * lutAt(b + vec3(1, 0, 0), n) + (f.g - f.b) * lutAt(b + vec3(1, 1, 0), n) + f.b * c111;
        if (f.r > f.b)
            return (1.0 - f.r) * c000 + (f.r - f.b) * lutAt(b + vec3(1, 0, 0), n) + (f.b - f.g) * lutAt(b + vec3(1, 0, 1), n) + f.g * c111;
        return (1.0 - f.b) * c000 + (f.b - f.r) * lutAt(b + vec3(0, 0, 1), n) + (f.r - f.g) * lutAt(b + vec3(1, 0, 1), n) + f.g * c111;
    }
    if (f.b > f.g)
        return (1.0 - f.b) * c000 + (f.b - f.g) * lutAt(b + vec3(0, 0, 1), n) + (f.g - f.r) * lutAt(b + vec3(0, 1, 1), n) + f.r * c111;
    if (f.b > f.r)
        return (1.0 - f.g) * c000 + (f.g - f.b) * lutAt(b + vec3(0, 1, 0), n) + (f.b - f.r) * lutAt(b + vec3(0, 1, 1), n) + f.r * c111;
    return (1.0 - f.g) * c000 + (f.g - f.r) * lutAt(b + vec3(0, 1, 0), n) + (f.r - f.b) * lutAt(b + vec3(1, 1, 0), n) + f.b * c111;
}

// HDR to the Rec. 709 sequence. Keep in step with hdr::toSdr() in
// videodecoder.cpp, the software path.
float pqToNits(float e)
{
    float p = pow(clamp(e, 0.0, 1.0), 1.0 / 78.84375);
    return 10000.0 * pow(max(p - 0.8359375, 0.0) / (18.8515625 - 18.6875 * p), 1.0 / 0.1593017578125);
}
float hlgToScene(float e)
{
    e = clamp(e, 0.0, 1.0);
    return e <= 0.5 ? e * e / 3.0 : (exp((e - 0.55991073) / 0.17883277) + 0.28466892) / 12.0;
}
// Input color spaces to linear light. Keep in step with
// colorpipe::inputToLinear() and logToSdr() in colorlut.cpp (the numbers
// are colorpipe::LogTransfer).
float logToLinear(float decoded, int t)
{
    float x = (decoded * 876.0 + 64.0) / 1023.0; // back to code values over 1023
    float d = decoded;
    if (t == 3 || t == 18) {
        float cv = x * 1023.0;
        return cv >= 171.2102946929 ? pow(10.0, (cv - 420.0) / 261.5) * 0.19 - 0.01
                                    : (cv - 95.0) * 0.01125 / (171.2102946929 - 95.0);
    }
    if (t == 4)
        return x < 0.181 ? (x - 0.125) / 5.6 : pow(10.0, (x - 0.598206) / 0.241514) - 0.00873;
    if (t == 5)
        return x > 5.367655 * 0.010591 + 0.092809 ? (pow(10.0, (x - 0.385537) / 0.247190) - 0.052272) / 5.555556
                                                  : (x - 0.092809) / 5.367655;
    if (t == 6 || t == 19)
        return x >= 0.100537775 ? (pow(10.0, (x - 0.790453) / 0.344676) - 0.009468) / 0.555556
                                : (x - 0.092864) / 8.735631;
    if (t == 7) {
        const float r0 = -0.05641088, c = 47.28711236, g = 0.08550479, be = 0.69336945;
        float pt = c * (0.01 - r0) * (0.01 - r0);
        return x >= pt ? exp2((x - be) / g) - 0.00964052 : (x >= 0.0 ? sqrt(x / c) + r0 : r0);
    }
    if (t == 8)
        return d <= 0.155251141552511 ? (d - 0.0729055341958355) / 10.5402377416545 : exp2(d * 17.52 - 9.72);
    if (t == 9)
        return x < 0.138 ? (x - 0.09) / 8.0 : (pow(10.0, (x - 0.6) / 0.27) - 0.0115) / 1.3;
    if (t == 10) {
        const float a = (262144.0 - 16.0) / 117.45, b = (1023.0 - 95.0) / 1023.0, c = 95.0 / 1023.0;
        float s = (7.0 * log(2.0) * exp2(7.0 - 14.0 * c / b)) / (a * b);
        float tt = (exp2(14.0 * (-c / b) + 6.0) - 64.0) / a;
        return x >= 0.0 ? (exp2(14.0 * (x - c) / b + 6.0) - 64.0) / a : x * s + tt;
    }
    if (t == 11)
        return 0.9 * (d >= 0.0730597 ? (pow(10.0, (d - 0.0730597) / 0.529136) - 1.0) / 10.1596
                                     : -(pow(10.0, (0.0730597 - d) / 0.529136) - 1.0) / 10.1596);
    if (t == 12)
        return 0.9 * (d >= 0.092864125 ? (pow(10.0, (d - 0.092864125) / 0.24136077) - 1.0) / 87.09937546
                                       : -(pow(10.0, (0.092864125 - d) / 0.24136077) - 1.0) / 87.09937546);
    if (t == 13)
        return 0.9 * (d < 0.04076162 ? -(pow(10.0, (0.069886632 - d) / 0.42889912) - 1.0) / 14.98325
                      : d <= 0.105357102 ? (d - 0.073059361) / 2.3069815
                                         : (pow(10.0, (d - 0.069886632) / 0.42889912) - 1.0) / 14.98325);
    if (t == 14)
        return x <= 0.14 ? (x - 0.0929) / 6.025 : (pow(10.0, 3.89616 * x - 2.27752) - 0.0108) / 0.9892;
    if (t == 15)
        return d < 0.0 ? d / 15.1927 - 0.01 : (pow(10.0, d / 0.224282) - 1.0) / 155.975327 - 0.01;
    if (t == 16)
        return 0.9 * (pow(10.0, (d - 0.646596) / 0.432699) - 0.037584);
    if (t == 17)
        return 0.9 * (d >= 0.030001222851889303 ? 219.0 * (pow(10.0, (d - 0.646596) / 0.432699) - 0.037584) / 155.0
                                                : (d - 0.030001222851889303) / 5.0);
    float refWhite = clamp(fx9.w > 0.0 ? fx9.w : 203.0, 50.0, 1000.0);
    if (t == 20)
        return 52.37 / 48.0 * pow(max(d, 0.0), 2.6);
    if (t == 22)
        return pqToNits(d) / refWhite;
    if (t == 28)
        return pow(pqToNits(d) / refWhite, 1.0 / 1.2);
    if (t == 21 || t == 27)
        return hlgToScene(d) / 0.26496256;
    if (t == 23 || t == 24)
        return pow(max(d, 0.0), 2.4);
    if (t == 25 || t == 26) {
        d = clamp(d, 0.0, 1.0);
        return d < 0.081 ? d / 4.5 : pow((d + 0.099) / 1.099, 1.0 / 0.45);
    }
    if (t == 29)
        return d <= 0.04045 ? d / 12.92 : pow((d + 0.055) / 1.055, 2.4);
    return x;
}
// Rows, the space's primaries to Rec. 709 (see gamutMatrix in colorlut.cpp).
mat3 gamutToRec709(int t)
{
    if (t == 3)
        return mat3(1.6269474, -0.5401385, -0.0868089, -0.1785155, 1.4179409, -0.2394254, -0.0444361, -0.1959199, 1.2403560);
    if (t == 4)
        return mat3(1.806576, -0.695697, -0.110879, -0.170090, 1.305955, -0.135865, -0.025206, -0.154468, 1.179674);
    if (t == 5)
        return mat3(1.617523, -0.537287, -0.080237, -0.070573, 1.334613, -0.264040, -0.021102, -0.226954, 1.248056);
    if (t == 16 || t == 17 || t == 18)
        return mat3(1.877915, -0.794169, -0.083746, -0.176807, 1.351000, -0.174193, -0.026201, -0.148422, 1.174623);
    if (t == 11 || t == 12 || t == 13)
        return mat3(1.923861, -0.798761, -0.125101, -0.204311, 1.495899, -0.291588, -0.023685, -0.420127, 1.443812);
    if (t == 14)
        return mat3(1.674723, -0.579789, -0.094934, -0.098088, 1.333984, -0.235896, -0.040967, -0.242984, 1.283951);
    if (t == 15)
        return mat3(1.981976, -0.900432, -0.081544, -0.178143, 1.500468, -0.322325, -0.101796, -0.535263, 1.637059);
    if (t == 10)
        return mat3(1.893123, -0.780882, -0.112242, -0.205700, 1.340257, -0.134557, -0.012706, -0.152185, 1.164891);
    if (t == 21 || t == 22)
        return mat3(1.224940, -0.224940, 0.0, -0.042057, 1.042057, 0.0, -0.019638, -0.078636, 1.098274);
    if (t == 23)
        return mat3(0.939542, 0.050181, 0.010277, 0.017772, 0.965793, 0.016435, -0.001622, -0.004370, 1.005991);
    if (t == 24)
        return mat3(1.044043, -0.044043, 0.0, 0.0, 1.0, 0.0, 0.0, 0.011793, 0.988207);
    if (t == 8)
        return mat3(1.705051, -0.621792, -0.083259, -0.130256, 1.140805, -0.010548, -0.024003, -0.128969, 1.152972);
    if (t == 20)
        return mat3(3.240970, -1.537383, -0.498611, -0.969244, 1.875968, 0.041555, 0.055630, -0.203977, 1.056972);
    if (t == 25 || t == 29)
        return mat3(1.0);
    return mat3(1.6605, -0.5876, -0.0728, -0.1246, 1.1329, -0.0083, -0.0182, -0.1006, 1.1187);
}
vec3 logToSdr(vec3 e, int t)
{
    // Picks the channel with a one-hot mask instead of l[k] = ...(e[k]):
    // Direct3D's fxc can't index a vector by a variable, so it must unroll
    // a loop that does, and it can't unroll a rolled() loop (X3511). Left
    // as HLSL source, D3DCompile then fails at draw time and the monitors
    // stay blank.
    vec3 l = vec3(0.0);
    for (int k = 0; k < rolled(3); ++k) {
        vec3 pick = vec3(k == 0 ? 1.0 : 0.0, k == 1 ? 1.0 : 0.0, k == 2 ? 1.0 : 0.0);
        l += pick * logToLinear(dot(e, pick), t);
    }
    if (t == 21) {
        float refWhite = clamp(fx9.w > 0.0 ? fx9.w : 203.0, 50.0, 1000.0);
        float y = dot(l, vec3(0.2627, 0.6780, 0.0593)) * 0.26496256;
        l *= 1000.0 * pow(max(y, 1e-6), 0.2) * 0.26496256 / refWhite;
    }
    vec3 c = l * gamutToRec709(t); // row vector times the transposed columns = matrix rows applied
    bool display = t == 20 || t == 23 || t == 24 || t == 29;
    const float knee = 0.8, white = 8.0;
    float mx = max(c.r, max(c.g, c.b));
    if (!display && mx > knee) {
        float u = (mx - knee) / (1.0 - knee);
        float mapped = knee + (1.0 - knee) * u * (1.0 + u / (white * white)) / (1.0 + u);
        c *= mapped / mx;
    }
    return pow(clamp(c, 0.0, 1.0), vec3(1.0 / 2.4));
}

vec3 toSdr(vec3 e, int transfer)
{
    if (transfer >= 3)
        return logToSdr(e, transfer);
    float refWhite = fx9.w > 0.0 ? fx9.w : 203.0;
    vec3 l;
    if (transfer == 1) {
        l = vec3(pqToNits(e.r), pqToNits(e.g), pqToNits(e.b)) / refWhite;
    } else {
        l = vec3(hlgToScene(e.r), hlgToScene(e.g), hlgToScene(e.b));
        float y = dot(l, vec3(0.2627, 0.6780, 0.0593));
        l *= 1000.0 * pow(max(y, 1e-6), 0.2) / refWhite;
    }
    vec3 c = vec3(dot(l, vec3(1.6605, -0.5876, -0.0728)),
                  dot(l, vec3(-0.1246, 1.1329, -0.0083)),
                  dot(l, vec3(-0.0182, -0.1006, 1.1187)));
    if (fx13.y > 0.5) {
        float y = luma(c), mn = min(c.r, min(c.g, c.b));
        if (mn < 0.0 && y > 0.0)
            c = y + (c - y) * (0.92 * y / (y - mn));
    }
    if (int(fx12.x + 0.5) == 3)
        c -= min(0.0, min(c.r, min(c.g, c.b)));
    c = max(c, vec3(0.0)) * fx12.y;
    if (fx12.z != 0.0)
        c = 0.18 * pow(c / 0.18, vec3(1.0 + fx12.z));
    int method = int(fx12.x + 0.5);
    if (method == 2) {
        vec3 x = c * 0.6;
        c = x * (2.51 * x + 0.03) / (x * (2.43 * x + 0.59) + 0.14);
    } else if (method == 1) {
        float knee = clamp(fx12.w, 0.3, 0.98);
        float white = max(1.01, (1000.0 / refWhite - knee) / (1.0 - knee));
        float m = max(c.r, max(c.g, c.b));
        if (m > knee) {
            float u = (m - knee) / (1.0 - knee);
            float mapped = knee + (1.0 - knee) * u * (1.0 + u / (white * white)) / (1.0 + u);
            c *= mapped / m;
        }
    } else if (method == 3 || method == 4) {
        float knee = clamp(fx12.w, 0.3, 0.98);
        float white = max(1.01, (1000.0 / refWhite - knee) / (1.0 - knee));
        if (method == 4) {
            vec3 u = max(c - knee, 0.0) / (1.0 - knee);
            vec3 mapped = knee + (1.0 - knee) * u * (1.0 + u / (white * white)) / (1.0 + u);
            c = mix(c, mapped, step(knee, c));
        } else {
            float y = dot(c, vec3(.2126, .7152, .0722));
            float scale = 1.0 / max(1.0, max(c.r, max(c.g, c.b)));
            if (y > knee) {
                float u = (y - knee) / (1.0 - knee);
                scale = min(scale, (knee + (1.0 - knee) * u * (1.0 + u / (white * white)) / (1.0 + u)) / y);
            }
            c *= scale;
        }
    }
    if (fx13.x < 1.0 && method != 0) {
        float knee = clamp(fx12.w, 0.3, 0.98);
        float w = smoothstep(knee, 1.0, max(c.r, max(c.g, c.b)));
        float y = luma(c);
        c = y + (c - y) * (1.0 - (1.0 - max(fx13.x, 0.0)) * w);
    }
    return pow(clamp(c, 0.0, 1.0), vec3(1.0 / 2.4));
}

// HDR timelines (A1): the working space is PQ or HLG code values with
// Rec. 2020 primaries. Keep in step with hdr::encodeHdr(), decodeHdr() and
// sdrToHdr() in videodecoder.cpp.
float nitsToPq(float n)
{
    float p = pow(clamp(n / 10000.0, 0.0, 1.0), 0.1593017578125);
    return pow((0.8359375 + 18.8515625 * p) / (1.0 + 18.6875 * p), 78.84375);
}
float sceneToHlg(float l)
{
    l = max(l, 0.0);
    return l <= 1.0 / 12.0 ? sqrt(3.0 * l) : 0.17883277 * log(12.0 * l - 0.28466892) + 0.55991073;
}
vec3 encodeHdr(vec3 nits, int t)
{
    if (t == 8) {
        vec3 x = vec3(dot(nits, vec3(.974903,.019578,.005519)), dot(nits, vec3(.002170,.995587,.002243)),
                      dot(nits, vec3(.004781,.024553,.970666))) / max(fx9.w, 50.0);
        return mix(10.54023774*x + .072905534, (log2(max(x, vec3(1e-8))) + 9.72)/17.52, greaterThan(x, vec3(.0078125)));
    }
    if (t == 1)
        return vec3(nitsToPq(nits.r), nitsToPq(nits.g), nitsToPq(nits.b));
    vec3 d = max(nits, vec3(0.0)) / 1000.0;
    float yd = dot(d, vec3(0.2627, 0.6780, 0.0593));
    vec3 sc = yd > 0.0 ? d * pow(yd, 1.0 / 1.2 - 1.0) : vec3(0.0);
    return vec3(sceneToHlg(sc.r), sceneToHlg(sc.g), sceneToHlg(sc.b));
}
vec3 decodeHdr(vec3 e, int t)
{
    if (t == 8) {
        vec3 x = mix((e-.072905534)/10.54023774, exp2(e*17.52-9.72), greaterThan(e, vec3(.15525114)));
        return max(fx9.w, 50.0) * vec3(dot(x, vec3(1.025816,-.020030,-.005786)), dot(x, vec3(-.002225,1.004534,-.002309)),
                                      dot(x, vec3(-.004997,-.025311,1.030308)));
    }
    if (t == 1)
        return vec3(pqToNits(e.r), pqToNits(e.g), pqToNits(e.b));
    vec3 l = vec3(hlgToScene(e.r), hlgToScene(e.g), hlgToScene(e.b));
    return l * 1000.0 * pow(max(dot(l, vec3(0.2627, 0.6780, 0.0593)), 1e-6), 0.2);
}
vec3 sdrToWorking(vec3 c, int w)
{
    vec3 l = pow(clamp(c, 0.0, 1.0), vec3(2.4));
    vec3 wide = vec3(dot(l, vec3(0.6274, 0.3293, 0.0433)), dot(l, vec3(0.0691, 0.9195, 0.0114)),
                     dot(l, vec3(0.0164, 0.0880, 0.8956)));
    return encodeHdr(wide * (fx9.w > 0.0 ? fx9.w : 203.0), w);
}
vec3 toWorking(vec3 rgb, int transfer, int w)
{
    if (transfer == w)
        return rgb;
    if (transfer == 1 || transfer == 2)
        return encodeHdr(decodeHdr(rgb, transfer), w);
    return sdrToWorking(transfer >= 3 ? logToSdr(rgb, transfer) : rgb, w);
}

// Composite in Linear Color: SDR code values through gamma 2.2; an HDR
// sequence's PQ or HLG as linear light relative to HDR Graphics White
// (1.0 = that white, highlights above), so layers mix as light does there
// too (A1 143).
vec3 toLinearLight(vec3 e, int w)
{
    if (w > 0)
        return decodeHdr(clamp(e, 0.0, 1.0), w) / (fx9.w > 0.0 ? fx9.w : 203.0);
    return pow(max(e, vec3(0.0)), vec3(2.2));
}
vec3 fromLinearLight(vec3 l, int w)
{
    if (w > 0)
        return encodeHdr(max(l, vec3(0.0)) * (fx9.w > 0.0 ? fx9.w : 203.0), w);
    return pow(max(l, vec3(0.0)), vec3(1.0 / 2.2));
}

// Basic Correction in an HDR sequence (A1 145): on light relative to
// Lumetri's HDR White, so the sliders act on the picture up to that white
// as they do in SDR (gamma-encoded for them), and what's above it, the
// specular highlights, keeps its level: scaled by Exposure, and by HDR
// Specular about a stop either way.
vec3 grade(vec3 c)
{
    int w = int(wipe.x + 0.5);
    if (w == 0 || fx13.w <= 0.0) {
        vec3 outRgb = gradeSdr(c);
        if (tintWhite.a > 1.5)
            outRgb = fx9.z > 0.5 ? applyLutTetra(outRgb, tintWhite.a) : applyLut(outRgb, tintWhite.a);
        return outRgb;
    }
    vec3 l = decodeHdr(clamp(c, 0.0, 1.0), w) / fx13.w;
    vec3 base = clamp(l, 0.0, 1.0);
    vec3 above = max(l - vec3(1.0), vec3(0.0));
    if (w == 8)
        base = vec3(dot(base, vec3(.974903,.019578,.005519)), dot(base, vec3(.002170,.995587,.002243)),
                    dot(base, vec3(.004781,.024553,.970666)));
    vec3 graded = pow(gradeSdr(pow(base, vec3(1.0 / 2.4))), vec3(2.4));
    if (w == 8)
        graded = clamp(vec3(dot(graded, vec3(1.025816,-.020030,-.005786)), dot(graded, vec3(-.002225,1.004534,-.002309)),
                            dot(graded, vec3(-.004997,-.025311,1.030308))), 0.0, 1.0);
    if (tintWhite.a > 1.5) {
        vec3 before = clamp(vec3(dot(graded, vec3(1.6605,-.5876,-.0728)), dot(graded, vec3(-.1246,1.1329,-.0083)),
                                 dot(graded, vec3(-.0182,-.1006,1.1187))), 0.0, 1.0);
        vec3 code = pow(before, vec3(1.0/2.4));
        vec3 look = fx9.z > 0.5 ? applyLutTetra(code, tintWhite.a) : applyLut(code, tintWhite.a);
        vec3 delta = pow(look, vec3(2.4)) - before;
        graded = clamp(graded + vec3(dot(delta, vec3(.6274,.3293,.0433)), dot(delta, vec3(.0691,.9195,.0114)),
                                      dot(delta, vec3(.0164,.0880,.8956))), 0.0, 1.0);
    }
    float gain = exp2(c1.x) * exp2(blur.w / 100.0);
    vec3 v = graded + above * gain;
    // HDR Peak (blur.z, nits): the highlights roll off into that ceiling
    // instead of running to the format's peak.
    if (blur.z > 0.0) {
        float top = max(blur.z / fx13.w - 1.0, 0.001);
        vec3 over = max(v - vec3(1.0), vec3(0.0));
        v = min(v, vec3(1.0)) + top * (vec3(1.0) - exp(-over / top));
    }
    return encodeHdr(v * fx13.w, w);
}

vec4 sampleRaw(int mode, vec2 uv)
{
    int working = int(wipe.x + 0.5);
    if (mode == 1 || mode == 2) {
        vec3 s = mode == 1 ? vec3(textureLod(t0, uv, 0.0).r, textureLod(t1, uv, 0.0).r, textureLod(t2, uv, 0.0).r)
                           : vec3(textureLod(t0, uv, 0.0).r, textureLod(t1, uv, 0.0).rg);
        if (fx9.y > 0.0)
            s *= fx9.y;
        vec3 rgb = (yuv * vec4(s, 1.0)).rgb;
        int transfer = int(fx9.x + 0.5);
        rgb = clamp(rgb, 0.0, 1.0);
        if (transfer == 8 && working > 0) {
            if (working != 8) rgb = encodeHdr(decodeHdr(rgb, 8), working);
        } else if (transfer >= 3) {
            // One camera-log conversion for both cases (see rolled()).
            rgb = logToSdr(rgb, transfer);
            if (working > 0)
                rgb = sdrToWorking(rgb, working);
        } else if (working > 0) {
            rgb = toWorking(rgb, transfer, working);
        } else if (transfer > 0) {
            rgb = toSdr(rgb, transfer);
        }
        return vec4(rgb, 1.0);
    }
    vec4 c = textureLod(t0, uv, 0.0);
    if (wipe.w > 0.5 && c.a > 0.0)
        c.rgb /= c.a;
    // A picture made in SDR (a title, a still, a graphic) in an HDR
    // sequence: white at HDR Graphics White.
    if (working > 0 && wipe.y > 0.5)
        c.rgb = sdrToWorking(c.rgb, working);
    return c;
}

// Field Options on the way in: a dropped field's lines are the mean of the
// lines around them; flicker removal filters every line [1 2 1].
vec4 sampleSource(int mode, vec2 uv)
{
    int fields = int(fx11.w + 0.5);
    vec2 dy = vec2(0.0, fx4.z);
    // Taps at -dy, 0, +dy with these weights; one sampleRaw() in a loop
    // (see rolled()).
    vec3 w = vec3(0.0, 1.0, 0.0);
    if (fields != 0 && fx4.z > 0.0) {
        if (fields == 3) {
            w = vec3(0.25, 0.5, 0.25);
        } else {
            float row = floor(uv.y / fx4.z);
            if (mod(row, 2.0) == (fields == 1 ? 1.0 : 0.0))
                w = vec3(0.5, 0.0, 0.5);
        }
    }
    vec4 sum = vec4(0.0);
    for (int k = 0; k < rolled(3); ++k) {
        // dot() with a one-hot mask, not w[k]: see logToSdr().
        float wk = dot(w, vec3(k == 0 ? 1.0 : 0.0, k == 1 ? 1.0 : 0.0, k == 2 ? 1.0 : 0.0));
        if (wk != 0.0)
            sum += wk * sampleRaw(mode, uv + dy * float(k - 1));
    }
    return sum;
}

// Blend modes, after the W3C Compositing and Blending spec.
float lumOf(vec3 c) { return dot(c, vec3(0.3, 0.59, 0.11)); }
vec3 clipColor(vec3 c)
{
    float l = lumOf(c);
    float n = min(c.r, min(c.g, c.b));
    float x = max(c.r, max(c.g, c.b));
    if (n < 0.0) c = vec3(l) + (c - vec3(l)) * l / max(l - n, 0.0001);
    if (x > 1.0) c = vec3(l) + (c - vec3(l)) * (1.0 - l) / max(x - l, 0.0001);
    return c;
}
vec3 setLum(vec3 c, float l) { return clipColor(c + vec3(l - lumOf(c))); }
float satOf(vec3 c) { return max(c.r, max(c.g, c.b)) - min(c.r, min(c.g, c.b)); }
vec3 setSat(vec3 c, float s)
{
    float mx = max(c.r, max(c.g, c.b));
    float mn = min(c.r, min(c.g, c.b));
    return mx > mn ? (c - vec3(mn)) * s / (mx - mn) : vec3(0.0);
}
float burn(float b, float s) { return b >= 1.0 ? 1.0 : (s <= 0.0 ? 0.0 : 1.0 - min(1.0, (1.0 - b) / s)); }
float dodge(float b, float s) { return b <= 0.0 ? 0.0 : (s >= 1.0 ? 1.0 : min(1.0, b / (1.0 - s))); }
float hard(float b, float s) { return s <= 0.5 ? 2.0 * b * s : 1.0 - 2.0 * (1.0 - b) * (1.0 - s); }
float soft(float b, float s)
{
    if (s <= 0.5)
        return b - (1.0 - 2.0 * s) * b * (1.0 - b);
    float d = b <= 0.25 ? ((16.0 * b - 12.0) * b + 4.0) * b : sqrt(b);
    return b + (2.0 * s - 1.0) * (d - b);
}
float vivid(float b, float s) { return s <= 0.5 ? burn(b, 2.0 * s) : dodge(b, 2.0 * s - 1.0); }
float pin(float b, float s) { return s <= 0.5 ? min(b, 2.0 * s) : max(b, 2.0 * s - 1.0); }
float divideBy(float b, float s) { return s <= 0.0 ? 1.0 : min(1.0, b / s); }
vec3 blendColor(int m, vec3 b, vec3 s)
{
    if (m == 2) return min(b, s);
    if (m == 3) return b * s;
    if (m == 4) return vec3(burn(b.r, s.r), burn(b.g, s.g), burn(b.b, s.b));
    if (m == 5) return max(b + s - vec3(1.0), vec3(0.0));
    if (m == 6) return lumOf(s) < lumOf(b) ? s : b;
    if (m == 7) return max(b, s);
    if (m == 8) return b + s - b * s;
    if (m == 9) return vec3(dodge(b.r, s.r), dodge(b.g, s.g), dodge(b.b, s.b));
    if (m == 10) return min(b + s, vec3(1.0));
    if (m == 11) return lumOf(s) > lumOf(b) ? s : b;
    if (m == 12) return vec3(hard(s.r, b.r), hard(s.g, b.g), hard(s.b, b.b));
    if (m == 13) return vec3(soft(b.r, s.r), soft(b.g, s.g), soft(b.b, s.b));
    if (m == 14) return vec3(hard(b.r, s.r), hard(b.g, s.g), hard(b.b, s.b));
    if (m == 15) return vec3(vivid(b.r, s.r), vivid(b.g, s.g), vivid(b.b, s.b));
    if (m == 16) return clamp(b + 2.0 * s - vec3(1.0), 0.0, 1.0);
    if (m == 17) return vec3(pin(b.r, s.r), pin(b.g, s.g), pin(b.b, s.b));
    if (m == 18) return step(vec3(1.0), b + s);
    if (m == 19) return abs(b - s);
    if (m == 20) return b + s - 2.0 * b * s;
    if (m == 21) return max(b - s, vec3(0.0));
    if (m == 22) return vec3(divideBy(b.r, s.r), divideBy(b.g, s.g), divideBy(b.b, s.b));
    if (m == 23) return setLum(setSat(s, satOf(b)), lumOf(b));
    if (m == 24) return setLum(setSat(b, satOf(s)), lumOf(b));
    if (m == 25) return setLum(s, lumOf(b));
    if (m == 26) return setLum(b, lumOf(s));
    return s;
}

void main()
{
    int mode = int(misc.x + 0.5);
    vec2 uv = vUv;
    if (misc.y > 0.5)
        uv.y = 1.0 - uv.y;

#if FX_FAMILY == 1
    if (mode == 3) {
        int w = int(wipe.x + 0.5);
        vec3 rgb = w > 0 && wipe.y < 0.5 ? sdrToWorking(solid.rgb, w) : solid.rgb;
        if (fx8.w > 0.5)
            rgb = toLinearLight(rgb, w);
        fragColor = vec4(rgb * solid.a, solid.a) * misc.z;
        return;
    }
    if (mode == 4) {
        float radius = max(blur.z, 0.001);
        float sigma = radius / 3.0;
        vec4 sum = vec4(0.0);
        float total = 0.0;
        for (int i = -16; i <= 16; ++i) {
            float x = float(i) * radius / 16.0;
            float w = exp(-0.5 * x * x / (sigma * sigma));
            sum += textureLod(t0, uv + blur.xy * x, 0.0) * w;
            total += w;
        }
        fragColor = sum / total;
        return;
    }
    if (mode == 6) {
        // Blend a rendered layer (t1) onto the backdrop (t0).
        vec4 back = textureLod(t0, uv, 0.0);
        vec4 src = textureLod(t1, uv, 0.0);
        vec3 cb = back.a > 0.0 ? back.rgb / back.a : vec3(0.0);
        vec3 cs = src.a > 0.0 ? src.rgb / src.a : vec3(0.0);
        int m = int(fx4.w + 0.5);
        if (m == 1) {
            float n = fract(sin(dot(gl_FragCoord.xy, vec2(12.9898, 78.233))) * 43758.5453);
            fragColor = vec4(n < src.a ? cs : cb, 1.0);
            return;
        }
        fragColor = vec4(mix(cb, clamp(blendColor(m, cb, cs), 0.0, 1.0), src.a), 1.0);
        return;
    }
    if (mode == 7) {
        // The scopes' copy. Sampled at level 0 with no gradients, and placed
        // after the blur loop: an implicit-gradient sample before that loop
        // made Direct3D's compiler (fxc) fail to unroll it (X3511).
        vec2 p = crop.xy + vUv * crop.zw;
        if (misc.y > 0.5)
            p.y = 1.0 - p.y;
        vec4 c = textureLod(t0, p, 0.0);
        fragColor = vec4(pow(clamp(c.rgb, 0.0, 1.0), vec3(1.0 / max(fx3.y, 0.001))), 1.0);
        return;
    }
    if (mode == 5) {
        vec2 sp = (vPos - seq.xy) / max(seq.zw, vec2(1.0));
        vec4 c = textureLod(t0, uv, 0.0);
        if (fx8.x > 0.5) {
            // Track Matte Key: the matte track's picture, rendered to a
            // sequence-sized texture, sets how much of this layer shows.
            vec2 mp = vec2(sp.x, misc.y > 0.5 ? 1.0 - sp.y : sp.y);
            vec4 m = textureLod(t1, mp, 0.0);
            float k = fx8.y > 0.5 ? luma(m.rgb) : m.a;
            if (sp.x < 0.0 || sp.y < 0.0 || sp.x > 1.0 || sp.y > 1.0)
                k = 0.0;
            c *= fx8.z > 0.5 ? 1.0 - k : k;
        }
        if (fx8.w > 0.5 && c.a > 0.0) {
            int lw = int(wipe.x + 0.5);
            vec3 s = c.rgb / c.a;
            c.rgb = (fx8.w > 1.5 ? fromLinearLight(s, lw) : toLinearLight(s, lw)) * c.a;
        }
        if (wipe.z > 0.5 && c.a > 0.0) {
            // An HDR sequence's composite to what the output takes: SDR
            // tone-mapped for the monitors and SDR exports, or the other
            // HDR transfer.
            int w = int(wipe.x + 0.5), to = int(wipe.z + 0.5) - 1;
            vec3 e = clamp(c.rgb / c.a, 0.0, 1.0);
            if (w == 8 && to == 0) {
                e = encodeHdr(decodeHdr(e, w), 1);
                w = 1;
            }
            e = to == 0 ? toSdr(e, w) : encodeHdr(decodeHdr(e, w), to);
            c.rgb = e * c.a;
        }
        fragColor = c * misc.z;
        return;
    }
    fragColor = vec4(0.0);
#else

    // A layer with room around it (a drop shadow's blur spreads into it):
    // lv is the position inside the layer proper.
    vec2 lv = vUv;
    if (fx10.x > 0.0 || fx10.y > 0.0) {
        vec2 inner = vec2(1.0) - 2.0 * fx10.xy;
        lv = (vUv - fx10.xy) / inner;
        uv = (uv - fx10.xy) / inner;
        if (lv.x < 0.0 || lv.y < 0.0 || lv.x > 1.0 || lv.y > 1.0) {
            fragColor = vec4(0.0);
            return;
        }
    }
    if (lv.x < crop.x || lv.y < crop.y || lv.x > 1.0 - crop.z || lv.y > 1.0 - crop.w) {
        fragColor = vec4(0.0);
        return;
    }
    // Source-space effects: lens distortion, mirror, flips, mosaic, sharpen.
    vec2 suv = uv;
    if (fx6.w != 0.0) {
        // Barrel (positive) or pincushion (negative), from the center.
        vec2 d = suv - 0.5;
        suv = 0.5 + d * (1.0 + fx6.w * dot(d, d) * 1.6);
        if (suv.x < 0.0 || suv.y < 0.0 || suv.x > 1.0 || suv.y > 1.0) {
            fragColor = vec4(0.0);
            return;
        }
    }
    if (fx5.x > 0.5) {
        // Reflect what lies past the line through the center at the angle.
        vec2 n = vec2(cos(fx5.w), sin(fx5.w));
        float side = dot(suv - fx5.yz, n);
        if (side > 0.0)
            suv -= 2.0 * side * n;
    }
    int flips = int(fx1.z + 0.5);
    if (flips == 1 || flips == 3) suv.x = 1.0 - suv.x;
    if (flips >= 2) suv.y = 1.0 - suv.y;
    if (fx1.x > 0.5 && fx1.y > 0.5)
        suv = (floor(suv * fx1.xy) + 0.5) / fx1.xy;
    vec4 color = sampleSource(mode, suv);
    if (fx1.w != 0.0) {
        vec2 texel = fx4.yz;
        vec4 around = vec4(0.0);
        for (int k = 0; k < rolled(4); ++k) {
            vec2 o = k == 0 ? vec2(texel.x, 0.0) : k == 1 ? vec2(-texel.x, 0.0) : k == 2 ? vec2(0.0, texel.y) : vec2(0.0, -texel.y);
            around += sampleSource(mode, suv + o);
        }
        color.rgb = color.rgb * (1.0 + 4.0 * fx1.w) - around.rgb * fx1.w;
    }
    if (fx7.x != 0.0) {
        // Unsharp Mask: push each pixel away from a Gaussian blur of its
        // neighborhood, where the difference clears the threshold. A 7 x 7
        // grid of taps 0.75 sigma apart; the software path takes the same taps.
        float sigma = max(fx7.y, 0.1);
        vec3 sum = vec3(0.0);
        float total = 0.0;
        int reach = rolled(3);
        for (int j = -reach; j <= reach; ++j)
            for (int i = -reach; i <= reach; ++i) {
                vec2 o = vec2(float(i), float(j)) * 0.75;
                float w = exp(-0.5 * dot(o, o));
                sum += sampleSource(mode, suv + o * sigma * fx4.yz).rgb * w;
                total += w;
            }
        vec3 diff = color.rgb - sum / total;
        if (abs(luma(diff)) > fx7.z)
            color.rgb += diff * fx7.x;
    }
    color.rgb = clamp(color.rgb, 0.0, 1.0);
    if (fx6.x > 0.0) {
        // Noise: per pixel and per frame, grey or colored.
        vec2 p = gl_FragCoord.xy + vec2(fx6.z * 17.0, fx6.z * 31.0);
        float n1 = fract(sin(dot(p, vec2(12.9898, 78.233))) * 43758.5453) - 0.5;
        vec3 n = vec3(n1);
        if (fx6.y > 0.5) {
            n.g = fract(sin(dot(p, vec2(39.3468, 11.1353))) * 24634.6345) - 0.5;
            n.b = fract(sin(dot(p, vec2(73.156, 52.235))) * 31415.9265) - 0.5;
        }
        color.rgb = clamp(color.rgb + n * fx6.x, 0.0, 1.0);
    }
    if (fx2.x > 0.5) {
        // Ultra Key: distance in chroma from the key color sets alpha.
        float cb = dot(color.rgb, vec3(-0.1146, -0.3854, 0.5));
        float cr = dot(color.rgb, vec3(0.5, -0.4542, -0.0458));
        float kcb = dot(keyColor.rgb, vec3(-0.1146, -0.3854, 0.5));
        float kcr = dot(keyColor.rgb, vec3(0.5, -0.4542, -0.0458));
        float d = length(vec2(cb - kcb, cr - kcr)) * 2.0;
        float keep = smoothstep(fx2.y, fx2.y + max(fx2.z, 0.001), d);
        int dominant = int(keyColor.a + 0.5);
        vec3 c = color.rgb;
        if (dominant == 0) c.r -= max(0.0, c.r - max(c.g, c.b)) * fx2.w;
        else if (dominant == 1) c.g -= max(0.0, c.g - max(c.r, c.b)) * fx2.w;
        else c.b -= max(0.0, c.b - max(c.r, c.g)) * fx2.w;
        color = vec4(c, color.a * keep);
    }
    if (mask1.x > 2.5) {
        // Polygon and path masks come drawn, feathered, as a picture.
        float inside = textureLod(t4, lv, 0.0).r;
        float shown = abs(mask1.y);
        color.a *= (mask1.y < 0.0 ? 1.0 - inside : inside) * shown;
    } else if (mask1.x > 0.5) {
        // Opacity mask: distance from the shape's edge, softened by feather.
        vec2 halfSize = max(mask2.zw * 0.5 + vec2(mask1.w), vec2(0.0001));
        vec2 offset = lv - (mask2.xy + mask2.zw * 0.5);
        if (fx7.w != 0.0) {
            // Mask Rotation, turned in pixels rather than uv.
            float aspect = fx4.y > 0.0 ? fx4.z / fx4.y : 1.0;
            vec2 px = vec2(offset.x * aspect, offset.y);
            float cs = cos(-fx7.w), sn = sin(-fx7.w);
            px = vec2(cs * px.x - sn * px.y, sn * px.x + cs * px.y);
            offset = vec2(px.x / aspect, px.y);
        }
        vec2 d = offset / halfSize;
        float edge = mask1.x < 1.5 ? length(d) : max(abs(d.x), abs(d.y));
        float soft = max(mask1.z / min(halfSize.x, halfSize.y), 0.0001);
        float inside = 1.0 - smoothstep(1.0 - soft, 1.0 + soft, edge);
        float shown = abs(mask1.y);
        color.a *= (mask1.y < 0.0 ? 1.0 - inside : inside) * shown;
    }
    if (fx10.z > 0.5) {
        // A drop shadow's silhouette: the layer's shape in one color.
        fragColor = vec4(fx11.rgb * color.a, color.a);
        return;
    }
    if (misc.w > 0.5) {
        vec3 ungraded = color.rgb;
        color.rgb = grade(color.rgb);
        if (fx3.z != 0.0) {
            // Roundness (fx13.z): the frame's oval at 0, a circle at 1, a
            // rounded rectangle toward -1 (compositor.cpp's twin).
            vec2 dv = lv - 0.5;
            float rnd = fx13.z;
            float aspect = fx4.z / max(fx4.y, 1e-6);
            float d;
            if (rnd > 0.0) {
                float sx = 1.0 + (aspect - 1.0) * rnd;
                d = length(vec2(dv.x * sx, dv.y)) / length(vec2(0.5 * sx, 0.5));
            } else if (rnd < 0.0) {
                float p = 2.0 - rnd * 10.0;
                d = pow(pow(abs(2.0 * dv.x), p) + pow(abs(2.0 * dv.y), p), 1.0 / p) / pow(2.0, 1.0 / p);
            } else {
                d = length(dv) * 1.4142;
            }
            float edge = smoothstep(fx3.w, fx3.w + max(fx4.x, 0.02), d);
            color.rgb = clamp(color.rgb * (1.0 + fx3.z * edge), 0.0, 1.0);
        }
        if (fx15.x != 0.0) {
            // Color Mode's Style Vignette (styleVignette() in compositor.cpp).
            float frameAspect = fx4.z / max(fx4.y, 1e-6);
            vec2 p = lv - fx14.xy;
            p.x *= mix(1.0, frameAspect, max(fx15.w, 0.0));
            p *= vec2(exp(-fx14.w * 0.6), exp(fx14.w * 0.6));
            float ca = cos(fx14.z), sa = sin(fx14.z);
            p = vec2(ca * p.x + sa * p.y, -sa * p.x + ca * p.y);
            float pn = 2.0 + max(-fx15.w, 0.0) * 8.0;
            float d = 2.0 * pow(pow(abs(p.x), pn) + pow(abs(p.y), pn), 1.0 / pn);
            float edge = smoothstep(fx15.y, fx15.y + max(fx15.z, 0.02), d);
            edge = pow(edge, 0.5 + 1.5 * (1.0 - fx16.y));
            vec3 target = vec3(fx15.x < 0.0 ? fx16.x : 1.0 - fx16.x);
            color.rgb = mix(color.rgb, target, clamp(edge * abs(fx15.x) * fx16.z, 0.0, 1.0));
        }
        if (fx4.w != 0.0) {
            // A Lumetri mask: the grade only where it covers (green of the
            // mask picture), by its Mask Opacity (negative inverted).
            float covered = textureLod(t4, lv, 0.0).g;
            if (fx4.w < 0.0)
                covered = 1.0 - covered;
            color.rgb = mix(ungraded, color.rgb, covered * abs(fx4.w));
        }
    }
    fragColor = vec4(color.rgb * color.a, color.a);
#endif
}
