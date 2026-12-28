// A black hole. Light keeps its bent way for ever, so where every ray meets the disk and where it leaves for the sky are
// baked (art/sky/horizon.py); what moves is the gas on the disk and the sky behind. Two rays a square each way, as in the
// picture. picture(): what is there without the stars.
// The gas streams faster the nearer it is, so it would wind itself up for ever. That is why there are two lots of it: each
// lives for `period` seconds, winds up a little, and has faded out before it starts anew while the other is at its
// brightest. Far out the gas winds up slowly and may live longer: three rings, x y z, each with its own period.
#define MORE float turn; vec4 ageA; vec4 ageB; vec4 placeA; vec4 placeB; vec4 strongA; vec4 young;
#include "sky.glsl"
layout(binding = 2) uniform sampler2D front;
layout(binding = 3) uniform sampler2D round_;
layout(binding = 4) uniform sampler2D gas;
layout(binding = 5) uniform sampler2D ray;
layout(binding = 6) uniform sampler2D ground;
layout(binding = 7) uniform sampler2D band;
const vec2 hole = vec2(372.0, 262.0);
const float whole = 6.2831853;
float level = 0.0, clear = 1.0;            // of the last picture(): its brightness, and how much of the sky comes through
float grain = 0.0;                         // the gas each ray meets first, for the white heart

// Red the gas of the still picture, green the clouds of all the time after, blue the rings under them, which hold still.
vec3 lot(float a, float r) { return textureLod(gas, vec2((fract(a / whole) * 1024.0 + 1.0) / 1026.0, (r - 2.6) / 10.9), 0.0).rgb * 2.5 - 1.25; }
// How bright the gas is, .05 to 1.35. Both lots together are as rough as one alone, or it would grow dull at every change.
float glow(float a, float r) {
    float speed = 0.2094 * 4.1923 / (r * sqrt(r)), wound = 9.0 / sqrt(r);       // once round in 30 s at the inner edge
    int ring = r < 5.0 ? 0 : 1;
    float next = ring == 0 ? smoothstep(3.6, 4.4, r) : smoothstep(5.6, 6.6, r), sum = 0.0, square = 0.0, last = 0.0, old = 0.0, still = 0.0;
    for (int i = 0; i < 2; i++) {
        float share = i == 0 ? 1.0 - next : next; int n = ring + i;
        if (share <= 0.0) continue;
        float A = share * strongA[n], B = share - A;
        vec3 one = lot(a + placeA[n] + wound * young[n] - speed * ageA[n], r), two = lot(a + placeB[n] - speed * ageB[n], r);
        sum += A * mix(one.g, one.r, young[n]) + B * two.g; still = two.b;
        square += A * A + B * B + 2.0 * A * last * young[n]; last = A * young[n]; old += last;     // at first both rings hold the same gas
    }
    return clamp(0.607 + sum / sqrt(square) + still * (1.0 - old), 0.05, 1.35);
}
void cross_(vec3 b, inout float light, inout float through) {
    ivec3 v = ivec3(b * 255.0 + 0.5); int d = (v.y & 15) << 8 | v.z;
    if (d == 0) return;
    float a = float(v.x << 4 | v.y >> 4) / 4096.0 * whole, r = 2.6 + float(d - 1) / 4094.0 * 10.9;
    float edge = clamp((r - 2.6) / 0.7, 0.0, 1.0) * clamp((13.5 - r) / 5.5, 0.0, 1.0), g = glow(a, r);
    float s = 1.0 - 0.8219 * cos(a) * sqrt(1.6 / r), shine = clamp(s * s, 0.28, 2.1), k = 3.2 / max(r, 3.2);   // the side coming at us shines more
    if (through == 1.0) grain += g * 0.25;
    light += through * 1.75 * k * sqrt(sqrt(k)) * g * edge * shine;
    through *= 1.0 - min(edge * (0.35 + g * 0.8), 0.93);
}
float picture() {
    vec3 way = texelFetch(ray, p, 0).rgb, under = texelFetch(ground, p, 0).rgb;
    int met = int(way.b * 255.0 + 0.5); float light = 0.0, swung = fine(way.rg) * 10.5, behind = fine(under.rg) * 2.0;
    clear = 1.0; grain = 0.0;
    if (met > 0) {
        clear = 0.0;
        for (int i = 0; i < 4; i++) {
            ivec2 at = p * 2 + ivec2(i & 1, i >> 1), in_ = at - ivec2(536, 368); float through = 1.0;
            if ((met & 1) != 0) cross_(texelFetch(front, at - ivec2(0, 192), 0).rgb, light, through);
            if ((met & 2) != 0) cross_(texelFetch(round_, in_, 0).rgb, light, through);
            if ((met & 4) != 0) cross_(texelFetch(round_, in_ + ivec2(448, 0), 0).rgb, light, through);
            clear += through * 0.25;
        }
        light *= 0.25;
    }
    if (swung > 0.0) {
        vec2 e = normalize(vec2(p) + 0.5 - hole); vec3 d = vec3(sin(swung) * vec2(e.x, -e.y), cos(swung));
        behind += textureLod(band, vec2((fract((atan(d.x, -d.z) - turn) / whole + 0.5) * 1500.0 + 1.0) / 1502.0, asin(clamp(d.y, -1.0, 1.0)) / 3.14159265 + 0.5), 0.0).r * 4.0;
    }
    if (behind > 2.4) behind = 3.4 - exp(2.4 - behind);       // the band passes the bright corner too, which must not glow then
    float disk = 7.4 * (1.0 - exp(-1.15 * light));
    // Left of the hole the light is far past white, and the streams in it would not show: there, thin gas lets it down a
    // step. Not at the start, which is the still picture.
    disk -= smoothstep(2.0, 20.0, t) * smoothstep(6.0, 7.0, disk) * clamp((1.0 - grain) * 1.7, 0.0, 1.0);
    level = max(disk + behind * clear, 3.0 * under.b * clamp(clear * 1.6 - 0.6, 0.0, 1.0));
    return dither(level);
}
