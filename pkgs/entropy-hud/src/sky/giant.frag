#version 440
#extension GL_GOOGLE_include_directive : enable
// The world with rings: every belt of cloud has its own wind, every ringlet its own pace, and the light and the shadows
// hold still. All paces are whole turns in two hours, so nothing jumps when the numbers begin again. spin: that part, 0 to 1.
#define MORE float spin;
#include "sky.glsl"
layout(binding = 2) uniform sampler2D ball;
layout(binding = 3) uniform sampler2D ring;
layout(binding = 4) uniform sampler2D shine;
layout(binding = 5) uniform sampler2D fixed_;
layout(binding = 6) uniform sampler2D clouds;
layout(binding = 7) uniform sampler2D rings;
layout(binding = 8) uniform sampler2D grain;
const float LANES = 170.0, BELTS = 22.0;
vec2 two(vec3 c) { vec3 b = floor(c * 255.0 + 0.5); float m = floor(b.g / 16.0); return vec2(b.r * 16.0 + m, (b.g - m * 16.0) * 256.0 + b.b) / 4096.0; }
float wind(float belt) { return 18.0 + floor(5.0 * sin(belt * 2.4) + 0.5); }
float cloud(vec2 at, float belt) { return textureLod(clouds, vec2((fract(at.x + spin * wind(belt)) * 1024.0 + 1.0) / 1026.0, at.y), 0.0).r; }
void main() {
    vec3 light = texelFetch(shine, p, 0).rgb, held = texelFetch(fixed_, p, 0).rgb;
    float level = held.b * 8.0;
    if (light.b > 0.5) {
        vec2 at = two(texelFetch(ball, p, 0).rgb); float b = at.y * BELTS, n = floor(b);
        level = (1.05 + 5.3 * 1.25 * mix(cloud(at, n), cloud(at, n + 1.0), smoothstep(0.3, 0.7, b - n))) * light.r + 0.25;
    }
    if (light.g > 0.0) {
        vec2 at = two(texelFetch(ring, p, 0).rgb); float lane = min(floor(at.y * LANES), LANES - 1.0);
        vec3 r = texelFetch(rings, ivec2(int(at.y * 2048.0), 0), 0).rgb;
        float turns = floor(26.0 * pow(1.28 + 1.08 * at.y, -1.5) + 3.0 * hash(ivec3(int(lane), 3, 7)) + 0.5);
        float g = 0.7 + 0.6 * textureLod(grain, vec2(at.x + spin * turns, (lane + 0.5) / LANES), 0.0).r;
        level = level * (1.0 - 0.92 * r.b) + 5.6 * g * fine(r.rg) * 1.5 * light.g;
    }
    show(max(dither(level), star(vec3(held.rg, 0.0))));
}
