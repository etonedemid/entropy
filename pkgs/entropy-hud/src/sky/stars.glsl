// Stars of the disk, a square each. Corners of one lie on each other between two stars, so nothing is drawn there.
#include "disk.glsl"
layout(location = 0) in vec4 qt_Vertex;
layout(location = 1) in vec2 qt_MultiTexCoord0;
layout(location = 0) flat out vec4 mine;
layout(std140, binding = 0) uniform buf { mat4 qt_Matrix; float qt_Opacity; float t; float wake; float spare;
    vec4 c0; vec4 c1; vec4 c2; vec4 c3; vec4 c4; vec4 c5; vec4 c6; vec4 c7;
    float first; float count; float total; MORE };
layout(binding = 4) uniform sampler2D list;
float fine(vec2 b) { return (b.x * 65280.0 + b.y * 255.0) / 65535.0; }
void main() {
    int column = int(qt_MultiTexCoord0.x * (4.0 * count - 1.0) + 0.5), corner = column % 4, n = column / 4 + (corner == 3 ? 1 : 0) + int(first);
    float down = qt_MultiTexCoord0.y > 0.5 && corner < 2 ? 1.0 : 0.0, right = corner == 1 || corner == 2 ? 1.0 : 0.0;
    ivec2 at = ivec2((n % 128) * 2, n / 128);
    vec3 a = texelFetch(list, at, 0).rgb, b = texelFetch(list, at + ivec2(1, 0), 0).rgb;
    float R = fine(a.rg) * 512.0, th = fine(b.rg) * 6.2831853 + turn, level = floor(a.b * 255.0 / 16.0 + 0.5);
    vec2 u = R * vec2(cos(th), FLAT * sin(th));
    float c = cos(LEAN), s = sin(LEAN);
    vec2 p = floor(AT + vec2(u.x * c - u.y * s, u.x * s + u.y * c));
    mine = vec4(p, level, b.b);
    gl_Position = qt_Matrix * vec4(n >= int(total) ? vec2(0.0) : p + vec2(right, down), 0.0, 1.0);
}
