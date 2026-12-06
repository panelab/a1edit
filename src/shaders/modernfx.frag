#version 440
#extension GL_GOOGLE_include_directive : enable

// The modern video effects (kinds 100 and up), a second layer-effect
// shader beside layerfx.frag with the same inputs. The effects themselves
// are in modernfx.glsl, which fx_modern.cpp also compiles as the CPU twin.

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform LayerFx {
    mat4 mvp;
    vec4 info;  // kind, aspect (width / height), texel width, texel height
    vec4 info2; // flip t0 vertically, silhouette on, flip t1 vertically, masked
    vec4 sil;   // silhouette color
    vec4 p[24]; // the effect's numbers, laid out per kind in fx_modern.cpp
};

layout(binding = 1) uniform sampler2D t0; // the layer so far (premultiplied)
layout(binding = 2) uniform sampler2D t1; // another track, or a picture drawn on the CPU
layout(binding = 3) uniform sampler2D t2; // the effect's mask coverage in red, when info2.w is set

vec4 src(vec2 q)
{
    if (info2.x > 0.5)
        q.y = 1.0 - q.y;
    return texture(t0, q);
}
vec4 src1(vec2 q)
{
    if (info2.z > 0.5)
        q.y = 1.0 - q.y;
    return texture(t1, q);
}

#include "modernfx.glsl"

void main()
{
    vec2 uv = vUv;
    vec4 outc = modernFx(int(info.x + 0.5), uv);
    if (info2.w > 0.5)
        outc = mix(src(uv), outc, texture(t2, vUv).r);
    if (info2.y > 0.5)
        outc = vec4(sil.rgb * outc.a, outc.a);
    fragColor = outc;
}
