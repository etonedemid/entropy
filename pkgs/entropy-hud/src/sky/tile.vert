#version 440
#extension GL_GOOGLE_include_directive : enable
// A loose tile or one of the six squares it falls into, by its age: 0 when it leaves the slab, 1.5 far away. Seven to a tile.
layout(location = 0) in vec4 qt_Vertex;
layout(location = 1) in vec2 qt_MultiTexCoord0;
layout(location = 0) out vec2 qt_TexCoord0;
layout(location = 1) flat out vec4 box;               // the middle of its top, half its width and height; no width: a square of dust
layout(location = 2) flat out vec4 look;              // thickness, level, how much of it is there yet, whose grain
#include "tiles.glsl"
layout(std140, binding = 0) uniform buf { mat4 qt_Matrix; float qt_Opacity; float t; float wake; float spare;
    vec4 c0; vec4 c1; vec4 c2; vec4 c3; vec4 c4; vec4 c5; vec4 c6; vec4 c7;
    float first; float count; float total; MORE };
layout(binding = 4) uniform sampler2D list;
float fine(vec2 b) { return (b.x * 65280.0 + b.y * 255.0) / 65535.0; }
void main() {
    int column = int(qt_MultiTexCoord0.x * (4.0 * count - 1.0) + 0.5), corner = column % 4, n = column / 4 + (corner == 3 ? 1 : 0) + int(first);
    vec2 edge = vec2(corner == 1 || corner == 2 ? 1.0 : 0.0, qt_MultiTexCoord0.y > 0.5 && corner < 2 ? 1.0 : 0.0);
    int who = n / 7, part = n % 7; ivec2 at = ivec2(who % 128 * 14, who / 128);
    vec3 d[8]; for (int i = 0; i < 8; i++) d[i] = texelFetch(list, at + ivec2(i, 0), 0).rgb * 255.0;
#define two(i) fine(d[i].rg / 255.0)
    float rounds = d[0].b, period = 7200.0 / rounds, u = two(0) + hour * rounds / 7200.0, since = fract(u) * period, rest = d[1].b / 8.0;
    bool still = begun > 0.5 && u < 1.0;              // the round it was in when the picture began to move
    float age = (since - rest) / 120.0, a = max(age, 0.0), whole = two(1) * 2.0, end = two(2) * 2.0;
    int kind = int(d[7].r + 0.5); bool big = (kind & 1) == 1, there = !(still && (kind & 8) == 8);

    // the way of art/sky/tiles.py; a new one first comes two squares up, out of its hollow
    vec2 bell = (vec2(d[5].b, d[6].r) / 255.0 - 0.5) * 8.0;
    vec2 come = vec2(189.5 * a * a / (a + 0.13) + pow(a, 1.5) * (110.0 + 190.0 * d[4].b / 255.0) + 12.0 * a * bell.x,
                     10.0 * a * bell.y - pow(a, 1.7) * (90.0 + 110.0 * d[3].b / 255.0) - 2.0 * (1.0 - exp(-a / 0.02)));
    vec2 from = still ? vec2(two(3), two(4)) * 2048.0 - 512.0 : vec2(375.0 + (d[5].r - 36.0) * 10.0, 154.0 + d[5].g * 5.0), here = from + come;
    float heat = 2.0 + a * 5.2 + d[2].b / 255.0 * 1.4 * (still ? 1.0 : smoothstep(0.0, 0.1, a));

    // the still picture has whole colors only: a tile that begins halfway to the next one waits for it
    if (still) { float then_ = (two(0) * period - rest) / 120.0; heat -= max(fract(2.0 + then_ * 5.2 + d[2].b / 255.0 * 1.4) - 0.9, 0.0) * clamp(1.0 - (a - then_) * 5.0, 0.0, 1.0); }

    vec2 corner0 = vec2(0.0), size = vec2(0.0); box = vec4(0.0); look = vec4(0.0, 0.0, 2.0, float(who));
    if (part == 0 && there && age < whole) {
        float late = clamp((a - whole + 0.06) / 0.06, 0.0, 1.0);      // it thins into a spark
        float shrink = big ? max(0.5, 1.5 - a * 0.6) : max(0.25, 1.12 - a * 0.62);
        shrink = mix(1.0, shrink, still ? 1.0 : smoothstep(0.0, big ? 0.35 : 0.12, a)) * (1.0 - 0.85 * late);
        float w = max(late > 0.8 ? 2.0 : 4.0, floor(9.0 * shrink + 0.001) * 2.0), h = w / 2.0;
        if ((kind & 2) == 2) h *= mix(1.0, 0.6667 + 0.3333 * cos(6.2831853 * fract(a * d[6].g / 25.0 + d[6].b / 255.0)), still ? 1.0 : smoothstep(0.1, 0.35, a));
        h = max(1.0, floor(floor(h + 0.02) / 2.0));
        float thick = max(1.0, floor(6.0 * shrink + 0.5)); if (!still) thick = min(thick, 1.0 + floor(come.x * 0.25 - come.y));
        // some tremble before they go
        float left = rest - since; if ((kind & 4) == 4 && (left > 0.0 && left < 0.3 || left > 0.8 && left < 1.3)) here.y -= 1.0;
        box = vec4(floor(here + 0.5), w / 2.0, h); look = vec4(thick, heat + 1.5 * late, still ? 2.0 : since / min(3.5, rest * 0.4), float(who));
        corner0 = box.xy - box.zw; size = vec2(w, 2.0 * h + thick);
    } else if (part > 0 && there) {
        vec3 bit = texelFetch(list, at + ivec2(7 + part, 0), 0).rgb * 255.0; int b = int(bit.b + 0.5), darker = b >> 1 & 3;
        float start = whole - 0.04, o = (age - start) / (end - start), out_ = 0.8 + float(b >> 3) / 155.0;
        if (darker < 3 && o > 0.0 && o < out_) {
            float level = min(clamp(min(floor(heat), 7.0) - float(darker), 2.0, 7.0), floor((out_ - o) / 0.35 * 7.0) + 1.0);
            corner0 = floor(here + (bit.rg - 128.0) * 0.6 * (1.0 - 0.85 * (1.0 - o) * (1.0 - o))); size = vec2(1.0 + float(b & 1)); look.y = level;
        }
    }
    vec2 pos = n >= int(total) ? vec2(0.0) : corner0 + size * edge;
    qt_TexCoord0 = pos / vec2(960.0, 540.0);
    gl_Position = qt_Matrix * vec4(pos, 0.0, 1.0);
}
