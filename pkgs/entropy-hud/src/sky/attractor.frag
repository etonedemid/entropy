#version 440
#extension GL_GOOGLE_include_directive : enable
// Light runs through the sheets: a square has as many points as ever, but they are bright in turn, by where they came
// from. beat: the wave's angle, grow: 0 the still picture.
#define MORE float beat; float grow;
#include "sky.glsl"
layout(binding = 2) uniform sampler2D light;
layout(binding = 3) uniform sampler2D ground;
layout(binding = 4) uniform sampler2D flow;
layout(binding = 5) uniform sampler2D flow2;
void main() {
    vec3 l = texelFetch(light, p, 0).rgb, g = texelFetch(ground, p, 0).rgb, f = texelFetch(flow, p, 0).rgb;
    vec2 one = f.rg * 255.0 / 127.5 - 1.0, two = texelFetch(flow2, p, 0).rg * 255.0 / 127.5 - 1.0;
    float full = f.b * 255.0 / 16.0, thick = fine(l.rg) * 2.0, count = exp(thick * full) - 1.0, sky = fine(g.rg) * 8.0;
    float wave = 0.9 * dot(one, vec2(cos(beat), sin(beat))) + 0.35 * dot(two, vec2(cos(2.0 * beat), sin(2.0 * beat)));
    // The power below holds the faint veils down, so the wave is stronger there; 0.08 keeps the mean brightness.
    float lit = count * pow(max(1.0 + grow * (wave + 0.08), 0.08), 1.25 + 1.8 * clamp(1.0 - thick / 0.65, 0.0, 1.0));
    float level = 7.1 * pow(clamp(log(1.0 + lit) / full, 0.0, 1.0), 1.75);
    show(max(dither(max(level, sky) + min(level, sky) * 0.2), star(vec3(l.b, g.b, 0.0))));
}
