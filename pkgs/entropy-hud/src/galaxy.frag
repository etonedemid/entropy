#version 440
// The mark, turning: one frame of the strip in /usr/share/entropy/logo, its levels of gray as the shell's colors.
// No uniform may have the name of a GLSL function: qsb writes `step` as `_step` for OpenGL, and Qt then never finds it.
layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;
layout(std140, binding = 0) uniform buf { mat4 qt_Matrix; float qt_Opacity; float turn; float frames; float flat_; vec4 c1; vec4 c2; vec4 c3; vec4 c4; vec4 c5; vec4 c6; };
layout(binding = 1) uniform sampler2D source;
void main() {
    vec4 t = texture(source, vec2((turn + qt_TexCoord0.x) / frames, qt_TexCoord0.y));
    int l = t.a < 0.5 ? 0 : int(t.r / t.a * 255.0 / 40.0 + 0.5);
    vec4 c = l == 0 ? vec4(0.0) : flat_ > 0.5 ? (l > 2 ? c4 : vec4(0.0)) : l == 1 ? c1 : l == 2 ? c2 : l == 3 ? c3 : l == 4 ? c4 : l == 5 ? c5 : c6;
    fragColor = c * qt_Opacity;
}
