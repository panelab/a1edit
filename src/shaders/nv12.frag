#version 440

// RGBA to NV12 for an export (#77): BT.709, limited range, chroma the mean
// of each 2x2 block, as rgbaToNv12() in exporter.cpp does on the CPU. The
// GPU encoders take NV12 straight; converting a 4K frame on the CPU first
// capped them on 2-4 cores, and the pipe carries 1.5 bytes a pixel, not 4.

layout(location = 0) in vec2 vMem;
layout(location = 0) out vec4 fragColor;

// Named the same in both stages: OpenGL links them as one uniform, and
// unnamed blocks got a different generated name in each, so the fragment
// stage read zeros there.
layout(std140, binding = 0) uniform Nv12 {
    vec4 size;
    vec4 flags;
} u;
layout(binding = 1) uniform sampler2D picture;

vec3 rgbAt(float x, float y)
{
    float row = u.flags.z > 0.5 ? u.size.y - 1.0 - y : y;
    return texture(picture, vec2((x + 0.5) / u.size.x, (row + 0.5) / u.size.y)).rgb;
}

void main()
{
    vec2 o = floor(vMem * vec2(u.size.x, u.size.y * 1.5));
    float v;
    if (o.y < u.size.y) {
        float luma = dot(rgbAt(o.x, o.y), vec3(0.2126, 0.7152, 0.0722));
        v = (16.0 + 219.0 * luma) / 255.0;
    } else {
        float x = 2.0 * floor(o.x * 0.5), y = 2.0 * (o.y - u.size.y);
        vec3 c = (rgbAt(x, y) + rgbAt(x + 1.0, y) + rgbAt(x, y + 1.0) + rgbAt(x + 1.0, y + 1.0)) * 0.25;
        float luma = dot(c, vec3(0.2126, 0.7152, 0.0722));
        float chroma = mod(o.x, 2.0) < 0.5 ? (c.b - luma) / 1.8556 : (c.r - luma) / 1.5748;
        v = (128.0 + 224.0 * chroma) / 255.0;
    }
    fragColor = vec4(v, 0.0, 0.0, 1.0);
}
