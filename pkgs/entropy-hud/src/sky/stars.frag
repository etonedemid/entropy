#version 440
#extension GL_GOOGLE_include_directive : enable
// A star of the disk: most lighten what is behind them, the bright ones cover it.
#define SPRITE
#include "galaxy.glsl"
void main() { show(max(mine.z < 8.0 ? min(picture() + mine.z, 7.0) : max(picture(), mine.z - 8.0), star(held))); }
