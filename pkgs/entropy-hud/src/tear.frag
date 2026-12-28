#version 440
// Bands of the picture slide sideways; what they leave behind shows red.
layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;
layout(std140, binding = 0) uniform buf { mat4 qt_Matrix; float qt_Opacity; vec2 size; float shift; float amount; float reach; float roll; float band; vec4 ghost; };
layout(binding = 1) uniform sampler2D source;
float h(float n) { return fract(sin(n * 12.9898 + 4.1) * 43758.5453); }
void main() {
    vec2 p = qt_TexCoord0 * size;
    float b = floor(p.y / band), s = shift;
    if (h(b + roll) < amount) s += floor((h(b * 3.7 + roll) - 0.5) * 2.0 * reach);
    float x = p.x - s;
    vec4 c = x < 0.0 || x >= size.x ? ghost * 0.55 : texture(source, vec2(x, p.y) / size);
    if (h(b * 9.1 + roll) < amount * 0.12) c = mix(c, ghost, 0.75);
    fragColor = c * qt_Opacity;
}
