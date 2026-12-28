#version 440
#extension GL_GOOGLE_include_directive : enable
#define SPIRAL
#define SPRITE
#include "galaxy.glsl"
void main() { show(max(mine.z < 8.0 ? min(picture() + mine.z, 7.0) : max(picture(), mine.z - 8.0), star(held))); }
