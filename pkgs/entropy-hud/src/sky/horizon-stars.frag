#version 440
#extension GL_GOOGLE_include_directive : enable
// A star behind the hole: one color, and only where it is brighter than the gas in front of it.
#define SPRITE
#include "horizon.glsl"
layout(location = 1) in vec2 at;
layout(location = 2) flat in vec4 arc;
// A circle of squares: one in each column where it lies flat, one in each row where it stands.
bool on() {
    vec2 q = vec2(p) + 0.25 - hole; q.y = -q.y;
    float off = atan(q.y, q.x) - arc.y; off -= whole * floor(off / whole + 0.5);
    if (abs(off) > arc.z) return false;
    bool flat_ = abs(q.y) >= abs(q.x); vec2 v = flat_ ? q : q.yx;
    float edge = sign(v.y) * sqrt(max(arc.x * arc.x - v.x * v.x, 0.0)), over = floor(edge - v.y + 0.5 * arc.w);
    return over >= 0.0 && over < arc.w;
}
void main() {
    p = ivec2(floor(at)); fragColor = vec4(0.0);
    if (arc.w > 0.0 && !on()) return;
    if (mine.z > picture() && clear > 0.6 && level < 5.0) show(mine.z);
}
