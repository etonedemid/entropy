#version 440
#extension GL_GOOGLE_include_directive : enable
// A city whose lights come and go one by one, and the river that mirrors whatever they do at this moment.
// slide, swell: how far the ripples have gone, in squares and in layers of the noise. roll, rise: the long wave and how high
// it is, for the river starts as the still picture has it. wind: the clouds. breath: the haze.
#define MORE float slide; float swell; float roll; float rise; float wind; float breath;
#include "sky.glsl"
layout(binding = 2) uniform sampler2D city;       // art/sky/blackout.py says what lies in these
layout(binding = 3) uniform sampler2D lights;
layout(binding = 4) uniform sampler2D air;
layout(binding = 5) uniform sampler2D clouds;
layout(binding = 6) uniform sampler2D ripples;
const int WATER = 452, OPEN = 8, WINDOW = 1, MAST = 2, LAMP = 3, CANDLE = 4;
const float TURN = 6.2831853;

ivec3 bytes(sampler2D s, ivec2 q) { return ivec3(texelFetch(s, q, 0).rgb * 255.0 + 0.5); }
float dithered(float v, ivec2 q) {                // as dither(), for a square that is not this one
    float low = floor(v); return clamp(low + (clamp((v - low - 0.5) / 0.55 + 0.5, 0.0, 1.0) > threshold(q) ? 1.0 : 0.0), 0.0, 7.0);
}
// The noise of wallpapers.py: x and y in cells, z a layer of sixteen.
float grained(float x, float y, float z) {
    vec3 a = vec3(x, y, mod(z, 16.0)), i = floor(a), f = a - i; f = f * f * (3.0 - 2.0 * f);
    ivec2 c = ivec2(i.xy), sheet = ivec2(int(i.z) % 4, int(i.z) / 4) * 64;
    vec2 k = mix(mix(texelFetch(ripples, sheet + (c & 63), 0).rg, texelFetch(ripples, sheet + ((c + ivec2(1, 0)) & 63), 0).rg, f.x),
                 mix(texelFetch(ripples, sheet + ((c + ivec2(0, 1)) & 63), 0).rg, texelFetch(ripples, sheet + ((c + 1) & 63), 0).rg, f.x), f.y);
    return mix(k.x, k.y, f.z);
}

// What a building's light has lost: 0 nothing, 9 all of it. Near the dark a house fails for most of a minute every quarter of an
// hour or so, and gets its floors back from the ground up; some of those that are dark try the same the other way round.
float lost(int does, int number, float high) {
    if (does == 0) return 0.0;
    float a = hash(ivec3(number, 3, 1)), every = 700.0 + 500.0 * hash(ivec3(number, 5, 2)), away = 25.0 + 40.0 * a;
    float s = mod(t + hash(ivec3(number, 7, 3)) * (every - away - 20.0), every) - (every - away), left = away - s;
    if (does == 1) return s < 0.0 ? 0.0 : s < 0.15 ? 2.0 : s < 0.5 ? 0.0 : s < 0.65 ? 9.0 : s < 1.1 ? 1.0
        : left > 0.4 + 2.4 * (1.0 - high) ? 9.0 : left > 0.2 + 2.4 * (1.0 - high) ? 2.0 : 0.0;
    return s < 0.0 ? 9.0 : left < 0.15 ? 2.0 : left < 0.4 ? 9.0 : left < 0.7 ? 1.0 : s < 0.2 ? 2.0 : s < 0.9 ? 9.0
        : s < 1.0 + 2.4 * high ? 9.0 : s < 1.2 + 2.4 * high ? 2.0 : 0.0;
}

// The light in a square at this moment, 0 for none.
float light(ivec2 q, ivec3 b) {
    int kind = b.r / 16; if (kind == 0) return 0.0;
    ivec3 a = bytes(city, q); float level = float(b.r % 8), own = float(a.g) * 2.4;
    if (kind == MAST) { float w = cos(t * TURN / (3.2 + float(a.g) * 0.009)); return w > 0.1 ? level : w > -0.25 ? 5.0 : w > -0.6 ? 4.0 : 0.0; }
    if (kind == CANDLE) return level - (t > 8.0 && sin(t * 0.31 + own) + 0.7 * sin(t * 0.83 + own * 1.7) > 1.05 ? 1.0 : 0.0);
    if (kind == WINDOW) {                         // somebody comes home or goes to bed, once in half an hour or an hour
        ivec3 me = ivec3(a.g + 256 * a.b, b.b, 11);
        float every = 1500.0 + 2500.0 * hash(me), n = t / every + hash(me + 1), chance = float(b.g) / 255.0;
        int turn = int(floor(n)); bool began = (b.r & 8) != 0;
        bool on = turn == 0 ? began : hash(me + ivec3(0, 0, 100 + turn)) < chance;
        bool was = turn <= 1 ? began : hash(me + ivec3(0, 0, 99 + turn)) < chance;
        if (on != was && fract(n) * every < 0.25) level -= 2.0; else if (!on) return 0.0;
    }
    float gone = lost(a.r / 16, a.b, float(b.b) / 255.0);
    return gone > 8.0 ? 0.0 : max(level - gone, 2.0);
}

// The night: the lit air with clouds before it, the haze of the galaxy, the stars.
float night(ivec2 q, ivec3 a, ivec3 b) {
    vec2 at = vec2(q) + 0.5; vec4 still = texelFetch(air, q, 0);
    float lit = clamp(1.15 - float(q.x) / 960.0 * 1.45, 0.0, 1.0) * clamp((float(q.y) - 140.0) / 200.0, 0.0, 1.0), v = fine(still.rg) * 8.0;
    // a cloud before the brightest air may not reach the next color, a red that belongs to the windows
    if (lit > 0.0) v = max(v, min(3.22, v + 1.25 * lit * textureLod(clouds, vec2((mod(float(q.x) - wind, 2880.0) * 0.5 + 0.5) / 1442.0, (at.y - 140.0) / 252.0), 0.0).r));
    vec2 phase = vec2(at.y / 41.0 + at.x / 97.0, at.x / 53.0 - at.y / 71.0);
    v += 4.0 * textureLod(air, (at + 5.0 * (sin(breath + phase) - sin(phase))) / vec2(960.0, 392.0), 0.0).b;
    // a star starts as the still picture has it, and each takes up its twinkling at its own moment
    float spark = t < 2.0 + float(a.g) / 32.0 ? float(b.b / 32) : star(vec3(float(b.b), float(a.g), 0.0) / 255.0);
    return max(dithered(v, q), spark);
}

float above(ivec2 q) {
    ivec3 a = bytes(city, q), b = bytes(lights, q); int off = a.r % 16;
    return max(off == OPEN ? night(q, a, b) : float(off), light(q, b));
}

// How far the river moves what it shows sideways: the noise the still picture has, and waves that come nearer, longer in front.
float sway(float x, float y, float still) {
    float deep = y - 452.0;
    return still * (1.0 - 0.35 * rise) + rise * (1.1 + 1.5 * deep / 88.0) * sin(50.0 * log(deep + 56.0) + x * 0.022 + 5.0 * grained(x / 70.0, y / 40.0, 9.0) - roll);
}

float river() {
    float x = float(p.x), y = float(p.y), depth = (y - 452.0) / 88.0;
    float plain = dither(1.0 + 0.85 * depth + 0.7 * clamp(1.15 - x / 960.0 * 1.45, 0.0, 1.0) * exp(-depth * 3.0));
    int across = clamp(p.x + int(sway(x, y, (grained(x / 9.0, y / 2.2, 1.0 + swell) - 0.5) * 7.0)), 0, 959);
    float mirror = above(ivec2(across, 2 * WATER - p.y - 1)), ripple = grained((x - slide) / 17.0, y / 1.6, 4.0 + swell);
    float level = ripple < 0.25 ? max(plain - 1.0, 1.0) : ripple > 0.46 && mirror > 1.0 ? clamp(mirror - 2.0, 1.0, 5.0) : plain;
    // lights drawn out below themselves: each stroke is about three squares wide and sways round its column
    for (int k = -6; k <= 6; k++) {
        ivec2 q = ivec2(p.x + k, p.y); if (q.x < 0 || q.x > 959) continue;
        ivec3 b = bytes(lights, q); if (b.r < 16 || float(b.r % 8) <= level) continue;
        float at = float(q.x), off = floor(sway(at, y, (grained(at / 7.0, y / 2.0, 2.0 + swell) - 0.5) * 6.0) + 0.5);
        float wide = 1.5 + rise * 3.4 * (grained(at / 5.0, y / 1.7, 6.0 + swell) - 0.5);
        if (abs(float(k) + off) < wide) level = max(level, light(q, b));
    }
    return level;
}

// Two things that are there once in some minutes: a shooting star of a second, and an airplane that needs two minutes to cross.
float visitor() {
    vec2 q = vec2(p); float n = floor(t / 210.0), s = t - n * 210.0 - 30.0 - 150.0 * hash(ivec3(int(n), 1, 9)), level = 0.0;
    if (s > 0.0 && s < 1.5) {
        float x = 300.0 + 600.0 * hash(ivec3(int(n), 2, 9)), way = x > 640.0 || (x > 460.0 && hash(ivec3(int(n), 3, 9)) < 0.5) ? -1.0 : 1.0;
        float along = (q.x - x) * way, behind = 210.0 * (s - 0.23 * s * s) - along;
        if (along >= 0.0 && behind >= 0.0 && q.y == floor(14.0 + 90.0 * hash(ivec3(int(n), 4, 9)) + along * (0.22 + 0.4 * hash(ivec3(int(n), 5, 9)))))
            level = 7.4 - behind / 9.0 - max(0.0, s - 0.7) * 8.0;
    }
    n = floor(t / 380.0); s = t - n * 380.0 - 45.0 - 200.0 * hash(ivec3(int(n), 6, 9));
    if (s > 0.0 && s < 122.0) {
        float way = hash(ivec3(int(n), 7, 9)) < 0.5 ? -1.0 : 1.0, beat = fract(s / 1.7);
        vec2 d = q - floor(vec2(way > 0.0 ? s * 8.0 : 960.0 - s * 8.0, 60.0 + 130.0 * hash(ivec3(int(n), 8, 9)) - s * 0.15)); d.x *= way;
        if (beat < 0.08 && abs(d.x) + abs(d.y) < 1.5) level = max(level, d == vec2(0.0) ? 7.0 : 5.0);
        else if (d == vec2(0.0)) level = max(level, 4.0);
        else if (d == vec2(-3.0, 0.0) && beat > 0.4 && beat < 0.75) level = max(level, 5.0);
    }
    return level;
}

void main() {
    if (p.y >= WATER) { show(river()); return; }
    show(max(above(p), p.y < 392 && bytes(city, p).r % 16 == OPEN ? visitor() : 0.0));
}
