#version 440
#extension GL_GOOGLE_include_directive : enable

// Two-sided transitions: the classic transitions, kinds below 60.
#define TR_FAMILY 1
#include "transition_body.glsl"
