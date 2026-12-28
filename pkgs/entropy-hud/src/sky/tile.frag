#version 440
#extension GL_GOOGLE_include_directive : enable
// A tile as the wallpaper draws it, in whole squares: the diamond of its top, a lit side and a dark one. The next color moves
// over it from the corner it flies to; a new tile comes in through the grain, which belongs to it and moves with it.
#include "tiles.glsl"
#include "sky.glsl"
layout(location = 1) flat in vec4 box;
layout(location = 2) flat in vec4 look;
void main() {
    if (box.z < 0.5) { show(look.y); return; }
    ivec2 q = p - ivec2(box.xy); int w = int(box.z), h = int(box.w), who = int(look.w);
    int in_ = (2 * w - abs(2 * q.x + 1)) * h, down = (2 * q.y + 1) * w, side = 2 * int(look.x) * w;    // 2 w times the squares: no fractions
    float grain = threshold(q + ivec2(who * 17, who * 29) + 1024);
    if (down < -in_ || down >= in_ + side || grain >= look.z) { fragColor = vec4(0.0); return; }
    float reached = mix(float(-2 * w * h), float(2 * w * h + side), (fract(look.y) - 0.9) / 0.1);
    float hot = min(floor(look.y) + (float(down - (2 * q.x + 1) * h) < reached ? 1.0 : 0.0), 7.0);
    if (look.z < 2.0 && look.z - 1.0 <= grain) hot = 1.0;
    show(down < in_ ? hot : q.x < 0 ? max(hot - 2.0, 1.0) : max(hot - 3.0, 0.0));
}
