import QtQuick

// One moving wallpaper: a shader over squares of 960 x 540, enlarged without blur. `sky` is the Sky it lies in.
Paint {
  id: root
  property string look                     // its shader, without the ending
  property bool loaded: true               // its pictures are there
  readonly property bool ready: loaded && grain.ready && status !== ShaderEffect.Error
  function picture(name) {
    if (once.status === Loader.Error) return sky.shelf + "/" + name + ".png"
    return once.item ? once.item.way + sky.shelf.replace(/^file:\/\//, "") + "/" + name + ".png" : ""
  }
  readonly property bool software: once.item !== null && once.item.software
  Loader { id: once; source: "Once.qml" }

  visible: ready
  vertexShader: Qt.resolvedUrl("../shaders/sky-plain.vert.qsb")
  fragmentShader: Qt.resolvedUrl("../shaders/sky-" + look + ".frag.qsb")
  dots: grain
  Data { id: grain; source: root.picture("../noise") }

  // A square is a whole number of dots on most screens. Where it is not, the picture is made larger first and then smaller, as
  // the still one is. That layer draws every frame twice.
  readonly property real dotsWide: width * Screen.devicePixelRatio / 960
  readonly property bool whole: Math.abs(dotsWide - Math.round(dotsWide)) < 0.01
  layer.enabled: !whole
  layer.textureSize: Qt.size(960 * Math.ceil(dotsWide), 540 * Math.ceil(dotsWide))
  layer.smooth: true
}
