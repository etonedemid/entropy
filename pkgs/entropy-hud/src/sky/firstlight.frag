#version 440
#extension GL_GOOGLE_include_directive : enable
// The sphere turns while its waves ring: each square of the oval goes back to longitude and latitude and adds up eight
// groups of waves there. hand: the tick the pointer is at, shine: how much of it shows.
#define MORE float turn; float hand; float shine; vec4 ca; vec4 cb; vec4 sa; vec4 sb;
#include "sky.glsl"
layout(binding = 2) uniform sampler2D waves;
layout(binding = 3) uniform sampler2D fixed_;
vec3 map(float k, vec2 at) { return (textureLod(waves, vec2(at.x, at.y + k * 384.0) / vec2(770.0, 2304.0), 0.0).rgb * 255.0 - 128.0) / 64.0; }
void main() {
    vec3 held = texelFetch(fixed_, p, 0).rgb;
    int mark = int(held.b * 255.0 + 0.5);
    if (mark != 255) {
        float level = star(held);
        if (mark > 0) {
            float near = max(1.0 - abs(mod(float(mark - 1) - hand + 36.0, 72.0) - 36.0), 0.0) * shine;
            if (near > 0.0) level = max(level, dither(mix(level, 5.0, near), 1.0));
        }
        show(level);
        return;
    }
    float th = asin(clamp((250.0 - float(p.y) - 0.5) / 165.0, -1.0, 1.0));
    float lat = asin(clamp((2.0 * th + sin(2.0 * th)) / 3.14159265, -1.0, 1.0));
    float lon = 3.14159265 * (float(p.x) + 0.5 - 560.0) / 330.0 / max(cos(th), 0.000001);
    vec2 at = vec2(fract((lon - turn) / 6.2831853 + 0.5) * 768.0 + 1.0, clamp((lat / 3.14159265 + 0.5) * 384.0, 0.5, 383.5));
    vec3 m0 = map(0.0, at), m1 = map(1.0, at), m2 = map(2.0, at), m3 = map(3.0, at), m4 = map(4.0, at), m5 = map(5.0, at);
    float T = dot(vec4(m0.r, m0.b, m1.g, m2.r), ca) + dot(vec4(m0.g, m1.r, m1.b, m2.g), sa)
            + dot(vec4(m2.b, m3.g, m4.r, m4.b), cb) + dot(vec4(m3.r, m3.b, m4.g, m5.r), sb) + m5.g;
    float warm = max(T, 0.0);
    show(dither(clamp(2.85 + 0.86 * T + 0.05 * warm * warm, 1.0, 6.4), 0.7));
}
