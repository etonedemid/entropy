import QtQuick
import qs.Commons as Commons

// Any program's icon in one color, cut to whole pixels: solid where it is bright, dithered where it is not. The system's own
// icons (/usr/share/entropy/icons) are drawn that way already: with `drawn` only their shape counts.
Item {
  id: root
  property url source
  property color color: Hud.pale
  property int size: Hud.ch + 4
  property bool drawn: String(source).indexOf("/usr/share/entropy/icons/") !== -1
  implicitWidth: size
  implicitHeight: size
  readonly property int status: image.status
  Image {
    id: image
    anchors.fill: parent
    sourceSize: Qt.size(root.size, root.size)
    fillMode: Image.PreserveAspectFit
    // KDE's icon loader crashes when two threads ask it at once, and the shell asks it for names all the time: an icon by
    // name is loaded here and now, a file in the background.
    source: {
      image.asynchronous = String(root.source).indexOf("image:") !== 0
      return root.source
    }
    smooth: false
    layer.enabled: true
    layer.effect: ShaderEffect {
      property vector2d size: Qt.vector2d(width, height)
      property color ink: root.color
      property real drawn: root.drawn ? 1 : 0
      fragmentShader: Qt.resolvedUrl("shaders/mono.frag.qsb")
    }
  }
}
