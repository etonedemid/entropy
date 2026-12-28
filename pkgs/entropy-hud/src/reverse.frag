#version 440
// Bright becomes ink, dark becomes the box. The source is premultiplied, so what is not there counts as dark.
layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;
layout(std140, binding = 0) uniform buf { mat4 qt_Matrix; float qt_Opacity; vec4 box; vec4 ink; };
layout(binding = 1) uniform sampler2D source;
void main() {
    vec4 c = texture(source, qt_TexCoord0);
    fragColor = mix(box, ink, clamp((max(c.r, max(c.g, c.b)) - 0.12) * 2.6, 0.0, 1.0)) * qt_Opacity;
}
