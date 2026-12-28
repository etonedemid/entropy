// What every moving wallpaper shares: squares of 960 x 540, eight colors, and the blue noise between two of them, the same
// way art/wallpapers.py draws the pictures. A shader works out `level` for one square, 0 to 7, and ends with show().
#ifndef MORE
#define MORE
#endif
#ifdef SPRITE
layout(location = 0) flat in vec4 mine;              // the square it is at, then what the vertex shader has to say
#else
layout(location = 0) in vec2 qt_TexCoord0;
#endif
layout(location = 0) out vec4 fragColor;
// t: seconds this picture has been moving. wake: 0 the still picture under this shows, 1 none of it does.
layout(std140, binding = 0) uniform buf { mat4 qt_Matrix; float qt_Opacity; float t; float wake; float spare;
    vec4 c0; vec4 c1; vec4 c2; vec4 c3; vec4 c4; vec4 c5; vec4 c6; vec4 c7;
    float first; float count; float total; MORE };
layout(binding = 1) uniform sampler2D dots;       // not "noise": the compiler renames that, and Qt finds it no more

// The square this dot lies in.
#ifdef SPRITE
ivec2 p = ivec2(mine.xy);
#else
ivec2 p = ivec2(floor(qt_TexCoord0 * vec2(960.0, 540.0)));
#endif
float fine(vec2 b) { return (b.x * 65280.0 + b.y * 255.0) / 65535.0; }       // two bytes of a picture as 0..1
float threshold(ivec2 at) { vec2 b = texelFetch(dots, at & 63, 0).rg; return (b.x * 65280.0 + b.y * 255.0 + 0.5) / 4096.0; }
float dither(float v, float hard) {
    float low = floor(v), f = clamp((v - low - 0.5) / hard + 0.5, 0.0, 1.0);
    return clamp(low + (f > threshold(p) ? 1.0 : 0.0), 0.0, 7.0);
}
float dither(float v) { return dither(v, 0.55); }

// Smooth noise, 0..1, one cell to a unit; the last coordinate is a good one for time.
float hash(ivec3 p) {
    uvec3 q = uvec3(p) * uvec3(1597334673u, 3812015801u, 2798796415u);
    uint h = (q.x ^ q.y ^ q.z) * 1597334673u; h ^= h >> 15; h *= 2246822519u; h ^= h >> 13;
    return float(h >> 8) / 16777215.0;
}
float smoothNoise(vec3 p) {
    ivec3 i = ivec3(floor(p)); vec3 f = fract(p); f = f * f * (3.0 - 2.0 * f);
    return mix(mix(mix(hash(i), hash(i + ivec3(1, 0, 0)), f.x), mix(hash(i + ivec3(0, 1, 0)), hash(i + ivec3(1, 1, 0)), f.x), f.y),
               mix(mix(hash(i + ivec3(0, 0, 1)), hash(i + ivec3(1, 0, 1)), f.x), mix(hash(i + ivec3(0, 1, 1)), hash(i + ivec3(1, 1, 1)), f.x), f.y), f.z);
}
float fbm(vec3 p) { return (0.5 * smoothNoise(p) + 0.25 * smoothNoise(p * 2.0 + 17.3) + 0.125 * smoothNoise(p * 4.0 + 5.1)) / 0.875; }

// A star of the `fixed` picture. Most hold still; one in four flickers, each at its own pace.
float star(vec3 s) {
    float level = floor(s.r * 255.0 / 32.0 + 0.5), beat = s.g * 255.0;
    if (level < 3.0 || mod(beat, 4.0) >= 1.0) return level;
    float w = sin(t * (0.35 + beat * 0.006) + beat * 2.4) + 0.6 * sin(t * (0.9 + beat * 0.004) + beat);
    return max(level + floor(w * 0.9 + 0.5) - (w < -0.9 ? 1.0 : 0.0), 1.0);
}

void show(float level) {
    if (threshold(p + ivec2(29, 13)) >= wake) { fragColor = vec4(0.0); return; }
    int i = int(clamp(level, 0.0, 7.0) + 0.5);
    vec4 c = i < 4 ? (i < 2 ? (i == 0 ? c0 : c1) : (i == 2 ? c2 : c3)) : (i < 6 ? (i == 4 ? c4 : c5) : (i == 6 ? c6 : c7));
    fragColor = vec4(c.rgb, 1.0) * qt_Opacity;
}
