import QtQuick
import qs.Commons as Commons

// Reverse video, for `layer.effect`: a pale box with whatever was bright in black on it.
ShaderEffect {
  property color box: Hud.focus
  property color ink: Hud.focusText
  fragmentShader: Qt.resolvedUrl("shaders/reverse.frag.qsb")
}
