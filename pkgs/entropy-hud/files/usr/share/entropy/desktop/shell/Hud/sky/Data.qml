import QtQuick

// A picture that holds numbers for a shader.
Image {
  readonly property bool ready: status === Image.Ready
  visible: false
  smooth: false
  asynchronous: true
}
