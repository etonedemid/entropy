#version 440
// One color, no grays: a pixel is drawn or not, by its brightness against a 4 by 4 pattern.
layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;
layout(std140, binding = 0) uniform buf { mat4 qt_Matrix; float qt_Opacity; vec2 size; vec4 ink; float drawn; };
layout(binding = 1) uniform sampler2D source;
// The pattern worked out and not looked up: NVIDIA's compiler takes neither tables nor bit operations in the old GLSL that Qt asks for.
float four(vec2 p) { return 2.0 * p.x + 3.0 * p.y - 4.0 * p.x * p.y; }
float bayer(vec2 p) { return 4.0 * four(mod(p, 2.0)) + four(floor(mod(p, 4.0) / 2.0)); }
void main() {
    vec2 p = floor(qt_TexCoord0 * size);
    vec4 c = texture(source, qt_TexCoord0);
    float l = dot(c.rgb, vec3(0.3, 0.59, 0.11)) + (max(c.r, max(c.g, c.b)) - min(c.r, min(c.g, c.b))) * 0.35;
    float v = c.a < 0.45 ? 0.0 : drawn > 0.5 ? 1.0 : clamp(l * 1.25 + 0.16, 0.0, 1.0);
    fragColor = v > (bayer(p) + 0.5) / 16.0 ? ink * qt_Opacity : vec4(0.0);
}
