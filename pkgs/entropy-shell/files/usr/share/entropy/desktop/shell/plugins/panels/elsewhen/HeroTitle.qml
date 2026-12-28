import QtQuick
import qs.Commons
import qs.Hud
import qs.Commons as Commons
import "GlobeModel.js" as Solar

// The head of the panel: the little globe, the title, and where "here" is. The globe is the door into globe mode and,
// once the big globe has left it, the cross back out.
Item {
  id: hero

  property string caption: ""
  property color captionColor: dim
  property bool captionClickable: false
  property color foreground: Commons.Color.foreground
  property color dim: Qt.darker(foreground, 1.55)
  property string fontFamily: Style.font.family

  // 0 is the list, 1 is the globe filling the panel.
  property real zoom: 0
  property bool globeEnabled: true
  property real bigGlobeOpacity: 0

  // Where the little globe rests, and the city it marks.
  property real restLon: 0
  property bool markerShown: false
  property real markerLat: 0
  property real markerLon: 0

  readonly property Item icon: heroIcon
  readonly property bool iconHovered: heroMouse.containsMouse
  readonly property real spin: heroIcon.spin

  signal captionClicked()
  signal globeClicked(bool slow)

  // Three turns that land on `lon`; null replays the last endpoints.
  function spinOpening(lon) {
    globeSpin.stop()
    if (lon !== null) {
      globeSpin.from = lon - 1080
      globeSpin.to = lon
    }
    globeSpin.restart()
  }

  // `from` is passed in: once the focus changes, the rest binding has already moved spin.
  function turn(from, lon) {
    globeSpin.stop()
    focusSpin.from = from
    focusSpin.to = from + Solar.shortestTurn(from, lon)
    focusSpin.restart()
  }

  implicitHeight: Hud.row * 2

  Item {
    id: heroIcon
    anchors.verticalCenter: parent.verticalCenter
    implicitWidth: Hud.ch * 2
    implicitHeight: Hud.ch * 2
    width: implicitWidth
    height: implicitHeight

    // Degrees of longitude facing the viewer; the globe draws the spin itself.
    property real spin: 0

    Binding {
      target: heroIcon
      property: "spin"
      value: hero.restLon
      when: !globeSpin.running && !focusSpin.running
      restoreMode: Binding.RestoreNone
    }

    Line {
      anchors.centerIn: parent
      text: "x"
      font.pixelSize: Hud.ch * 2
      color: heroMouse.containsMouse ? Hud.pale : Hud.text
      visible: hero.zoom > 0.5
    }

    // Drawn at half size and shown two pixels to one, like everything else.
    MiniGlobe {
      anchors.fill: parent
      layer.enabled: true
      layer.textureSize: Qt.size(Hud.ch, Hud.ch)
      layer.smooth: false
      visible: hero.bigGlobeOpacity < 0.5
      spin: heroIcon.spin
      color: hero.foreground
      bold: true
      showMarker: hero.markerShown
      markerLat: hero.markerLat
      markerLon: hero.markerLon
    }

    // A MouseArea rather than a TapHandler: only mouse events carry the
    // Shift modifier that asks for slow motion.
    MouseArea {
      id: heroMouse
      anchors.fill: parent
      enabled: hero.globeEnabled
      hoverEnabled: true
      acceptedButtons: Qt.LeftButton
      cursorShape: Qt.PointingHandCursor
      onClicked: function(mouse) {
        hero.globeClicked((mouse.modifiers & Qt.ShiftModifier) !== 0)
      }
    }

      NumberAnimation {
        id: globeSpin
        target: heroIcon
        property: "spin"
        duration: 0
      }

      NumberAnimation {
        id: focusSpin
        target: heroIcon
        property: "spin"
        duration: 0
      }
  }

  TitleBox {
    x: Hud.cw * 6
    y: 4
    text: Commons.I18n.t("elsewhen.world") + " " + Commons.I18n.t("elsewhen.clock")
  }

  Line {
    x: Hud.cw * 6
    y: Hud.row + 2
    width: parent.width - x
    elide: Text.ElideRight
    text: hero.caption
    color: hero.captionColor

    MouseArea {
      anchors.fill: parent
      enabled: hero.captionClickable
      cursorShape: Qt.PointingHandCursor
      onClicked: hero.captionClicked()
    }
  }
}
