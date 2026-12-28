import QtQuick

// What sky.glsl wants to know, in every shader that draws a part of a wallpaper.
ShaderEffect {
  required property var sky                // the Sky it lies in
  property var dots                        // the noise between two colors
  readonly property real t: sky.t
  readonly property real wake: sky.wake
  readonly property color c0: sky.ramp[0]
  readonly property color c1: sky.ramp[1]
  readonly property color c2: sky.ramp[2]
  readonly property color c3: sky.ramp[3]
  readonly property color c4: sky.ramp[4]
  readonly property color c5: sky.ramp[5]
  readonly property color c6: sky.ramp[6]
  readonly property color c7: sky.ramp[7]
  readonly property real spare: 0
  property real first: 0                   // for things out of a list (Sprites)
  property real count: 0
  property real total: 0
}
