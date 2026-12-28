import QtQuick

// `count` small things out of one ShaderEffect, from number `first` on, drawn over the painting: the vertex shader puts
// each in its place, in squares. A mesh holds 8191. Four columns belong to one, and between two the corners lie on each other.
Paint {
  property var painting
  total: first + count
  sky: painting.sky
  dots: painting.dots
  width: 960
  height: 540
  transform: Scale { xScale: painting.width / 960; yScale: painting.height / 540 }
  mesh: GridMesh { resolution: Qt.size(4 * count - 1, 1) }
}
