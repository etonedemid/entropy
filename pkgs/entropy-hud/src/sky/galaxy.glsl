// The disk turns as one, arms trailing. picture(): what is there without its stars.
#include "disk.glsl"
#include "sky.glsl"
layout(binding = 2) uniform sampler2D disk;
layout(binding = 3) uniform sampler2D fixed_;
vec3 held = texelFetch(fixed_, p, 0).rgb;
float picture() {
    vec2 q = vec2(p) - AT;
    float c = cos(LEAN), s = sin(LEAN), sky = held.b * 4.0, level = 0.0;
    vec2 a = vec2(q.x * c + q.y * s, -q.x * s + q.y * c), u = vec2(a.x, a.y / FLAT);
    if NEAR {
        float ct = cos(turn), st = sin(turn);
        vec2 d = textureLod(disk, vec2(u.x * ct + u.y * st, -u.x * st + u.y * ct) / 860.0 + 0.5, 0.0).rg;
        float flat_ = -log(max(1.0 - d.r, 0.0015)) / 1.25;
        float bulge = GAIN * exp(-pow(length(vec2(a.x, a.y / SQUASH)) / SIZE, 1.25));
        level = 7.6 * (1.0 - exp(-1.25 * (flat_ * (1.0 - d.g) + bulge * (1.0 - VEIL * d.g))));
    }
    return dither(max(level, sky) + min(level, sky) * 0.25);
}
