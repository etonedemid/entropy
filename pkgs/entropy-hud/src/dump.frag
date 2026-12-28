#version 440
// Bytes appear cell by cell from a point outwards, each one pale for an instant, and darken the picture under them.
layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;
layout(std140, binding = 0) uniform buf { mat4 qt_Matrix; float qt_Opacity; vec2 size; vec2 sheet; vec2 cell; vec2 origin; float reach; float shade; float light; vec4 band; vec4 back; vec4 ink; vec4 pale; };
layout(binding = 1) uniform sampler2D bytes;
float h(vec2 p) { return fract(sin(dot(p, vec2(12.9898, 78.233)) + 4.1) * 43758.5453); }
void main() {
    vec2 p = floor(qt_TexCoord0 * size) + 0.5;
    float row = floor(p.y / cell.y);
    if (row >= band.x && row < band.x + band.y) p.x = mod(p.x + band.z, size.x);   // the rows that slip
    vec2 c = floor(p / cell);
    float far = length(max(origin, size - origin));
    float when = 0.78 * length((c + 0.5) * cell - origin) / far + 0.22 * h(c);
    if (when >= reach) { fragColor = vec4(0.0); return; }
    float on = step(0.5, texture(bytes, fract(p / sheet)).a);
    vec3 col = reach - when < 0.07 && reach < 1.0 ? pale.rgb : mix(back.rgb, h(c.yx + 7.0) < 0.043 ? pale.rgb * 0.62 : ink.rgb, light);
    float a = mix(shade, 1.0, on) * qt_Opacity;
    fragColor = vec4(mix(back.rgb, col, on) * a, a);
}
