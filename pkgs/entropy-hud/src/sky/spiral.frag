#version 440
#extension GL_GOOGLE_include_directive : enable
#define SPIRAL
#include "galaxy.glsl"
void main() { show(max(picture(), star(held))); }
