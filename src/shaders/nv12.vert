#version 440

// The quad for nv12.frag, filling an R8 target as large as an NV12 frame
// in memory: the luma rows, then half as many rows of interleaved chroma.

layout(location = 0) in vec2 position; // -1 to 1

// x across, y the output's memory row as a fraction (row 0 first in the
// readback, whichever way up the backend's framebuffer is).
layout(location = 0) out vec2 vMem;

// Named the same in both stages: OpenGL links them as one uniform, and
// unnamed blocks got a different generated name in each, so the fragment
// stage read zeros there.
layout(std140, binding = 0) uniform Nv12 {
    vec4 size;  // the picture's width and height
    vec4 flags; // x: NDC has y up, y: framebuffer has y up, z: the picture's rows run bottom up
} u;

void main()
{
    float fromTop = u.flags.x > 0.5 ? (1.0 - position.y) * 0.5 : (1.0 + position.y) * 0.5;
    vMem = vec2((position.x + 1.0) * 0.5, u.flags.y > 0.5 ? 1.0 - fromTop : fromTop);
    gl_Position = vec4(position, 0.0, 1.0);
}
