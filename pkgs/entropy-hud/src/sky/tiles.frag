#version 440
#extension GL_GOOGLE_include_directive : enable
// What stands while the tiles fly: the slab, the hollows they left, the night. Its 21 lit tiles
// breathe, one after the other, twelve seconds each.
#include "tiles.glsl"
#include "sky.glsl"
layout(binding = 3) uniform sampler2D fixed_;
void main() {
    vec3 held = texelFetch(fixed_, p, 0).rgb;
    float level = star(held), lamp = floor(held.b * 255.0 + 0.5), turn = hour / 12.0;
    if (lamp > 0.0 && level == 3.0 && lamp == 1.0 + mod(floor(turn), 21.0)) { float s = sin(3.1415927 * fract(turn)); level = dither(3.0 + s * s, 1.0); }
    show(level);
}
