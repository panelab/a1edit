#version 440
#extension GL_GOOGLE_include_directive : enable

// Every pass but a layer's source: solid, blur, composite, blend, scopes' copy (modes 3 to 7).
#define FX_FAMILY 1
#include "fx_body.glsl"
