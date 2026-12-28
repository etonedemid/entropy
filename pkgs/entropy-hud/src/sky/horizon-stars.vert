#version 440
// Stars behind the hole, each of them twice: light comes round both sides. The lens draws a star out along its circle: a
// few squares of its own number while it is short, an arc one or two squares thick when it is long. Where the lens makes it
// smaller than a square, it shows as rarely as that says. One that passes right behind the hole would be half a ring and
// very quick: it stays 64 squares long and grows faint instead.
layout(location = 0) in vec4 qt_Vertex;
layout(location = 1) in vec2 qt_MultiTexCoord0;
layout(location = 0) flat out vec4 mine;
layout(location = 1) out vec2 at;
layout(location = 2) flat out vec4 arc;              // its radius, where it is on the circle, half its length there, thickness; 0 no arc
layout(std140, binding = 0) uniform buf { mat4 qt_Matrix; float qt_Opacity; float t; float wake; float spare;
    vec4 c0; vec4 c1; vec4 c2; vec4 c3; vec4 c4; vec4 c5; vec4 c6; vec4 c7;
    float first; float count; float total; float turn; vec4 ageA; vec4 ageB; vec4 placeA; vec4 placeB; vec4 strongA; vec4 young; };
layout(binding = 8) uniform sampler2D list;
layout(binding = 9) uniform sampler2D lens;
const vec2 hole = vec2(372.0, 262.0);
const float size = 0.00209579, from = 2.25232, to = 6.33318531;       // of a star in the sky; the swings `lens` goes over
float fine(vec2 b) { return (b.x * 65280.0 + b.y * 255.0) / 65535.0; }
void main() {
    int column = int(qt_MultiTexCoord0.x * (4.0 * count - 1.0) + 0.5), corner = column % 4, n = column / 4 + (corner == 3 ? 1 : 0) + int(first), s = n / 2;
    vec2 way = vec2(corner == 1 || corner == 2 ? 1.0 : 0.0, qt_MultiTexCoord0.y > 0.5 && corner < 2 ? 1.0 : 0.0);
    ivec2 row = ivec2((s % 128) * 3, s / 128);
    vec3 a = texelFetch(list, row, 0).rgb, b = texelFetch(list, row + ivec2(1, 0), 0).rgb, c = texelFetch(list, row + ivec2(2, 0), 0).rgb;
    float lon = fine(a.rg) * 6.2831853 + turn, lat = (fine(b.rg) - 0.5) * 3.14159265, seldom = n % 2 == 0 ? c.r : c.g;
    vec3 d = vec3(cos(lat) * sin(lon), sin(lat), -cos(lat) * cos(lon));
    float side = max(length(d.xy), 1e-5), swung = atan(side, d.z); vec2 e = d.xy / side;
    if (n % 2 == 1) { swung = 6.2831853 - swung; e = -e; }
    float k = (swung - from) / (to - from) * 2047.0; int i = clamp(int(k), 0, 2046);
    float r0 = fine(texelFetch(lens, ivec2(i, 0), 0).rg) * 1200.0, r1 = fine(texelFetch(lens, ivec2(i + 1, 0), 0).rg) * 1200.0;
    float rho = mix(r0, r1, k - float(i)), thick = (r0 - r1) * 2047.0 / (to - from) * size, drawn = rho / side * size, long_ = min(drawn, 64.0);
    vec2 centre = hole + rho * vec2(e.x, -e.y), low, squares;
    arc = vec4(0.0);
    if (long_ < 3.0) {
        int dice = int(b.b * 255.0 + 0.5);
        squares = clamp(floor(vec2(length(vec2(long_ * e.y, thick * e.x)), length(vec2(long_ * e.x, thick * e.y))) + (vec2(dice >> 4, dice & 15) + 0.5) / 16.0), 1.0, 3.0);
        low = ceil(centre - 0.25 - squares * 0.5);
    } else {
        arc = vec4(rho, atan(e.y, e.x), 0.5 * long_ / rho, thick + (float(int(b.b * 255.0 + 0.5) & 15) + 0.5) / 16.0 >= 2.0 ? 2.0 : 1.0);
        vec2 reach = abs(e.yx) * long_ * 0.5 + long_ * long_ / (8.0 * rho) + 2.0;
        low = floor(centre - reach); squares = ceil(centre + reach) - low;
    }
    bool there = k >= 0.0 && n < int(total) && seldom < min(thick, 1.0) * min(long_, 1.0);
    at = low + way * squares; // Right beside the shadow the images are small and quick, and a white one would blink: they are faint there.
    float bright = min(floor(a.b * 255.0 / 16.0 + 0.5) - clamp(floor(log2(drawn / 32.0)), 0.0, 3.0), floor(3.0 + max(rho - 82.0, 0.0) / 9.0));
    mine = vec4(low, bright, 0.0);
    gl_Position = qt_Matrix * vec4(there ? at : vec2(0.0), 0.0, 1.0);
}
