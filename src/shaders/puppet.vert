#version 440

// Puppet's mesh for layerfx.frag: each vertex where the pins moved it,
// carrying the layer uv it came from, so the fragment shader reads the
// picture there (fx_puppet.cpp rasterizes the same triangles on the CPU).

layout(location = 0) in vec2 position; // deformed, layer uv (0..1, y down)
layout(location = 1) in vec2 rest;     // where it was, layer uv

layout(location = 0) out vec2 vUv;

layout(std140, binding = 0) uniform LayerFx {
    mat4 mvp;
    vec4 info;
    vec4 info2;
    vec4 sil;
    vec4 p[24];
};

void main()
{
    vUv = rest;
    gl_Position = mvp * vec4(position - vec2(0.5), 0.0, 1.0);
}
