import QtQuick
import qs.Ui
import qs.Commons
import qs.Commons as Commons
import qs.Hud

BarWidget {
  id: root
  moduleName: "entropy.media"

  readonly property var mediaService: bar?.shell?.firstPartyServiceFor("entropy.media")
  readonly property var activePlayer: mediaService ? mediaService.activePlayer : null
  readonly property var sourcePlayers: mediaService ? mediaService.sourcePlayers : []

  readonly property bool hasMedia: activePlayer !== null && (activePlayer.trackTitle || activePlayer.trackArtist)
  readonly property bool isPlaying: !!activePlayer && !!activePlayer.isPlaying
  readonly property string playIcon: activePlayer && activePlayer.isPlaying ? "󰏤" : "󰐊"
  readonly property string title: activePlayer ? (activePlayer.trackTitle || "") : ""
  readonly property string artist: activePlayer ? (activePlayer.trackArtist || "") : ""

  property bool popupOpen: false
  readonly property bool acceptsUnderFullscreen: true
  readonly property bool scrolling: false     // long titles are cut, nothing moves

  function close() { popupOpen = false }
  property real maxLabelWidth: Hud.cw * 20

  // What the bar draws in: black on the red box while the popup is open.
  readonly property color ink: popupOpen ? Hud.hotText : area.containsMouse ? Hud.pale : isPlaying ? (bar ? bar.barForeground : Hud.text) : Hud.dim

  function clock(seconds) {
    var s = Math.max(0, Math.floor(seconds || 0))
    var h = Math.floor(s / 3600), m = Math.floor(s / 60) % 60
    return (h ? h + ":" + (m < 10 ? "0" : "") : "") + m + ":" + (s % 60 < 10 ? "0" : "") + (s % 60)
  }

  visible: hasMedia
  implicitWidth: hasMedia ? (vertical ? barSize : row.implicitWidth + Hud.cw * 2) : 0
  implicitHeight: barSize

  Rectangle {
    visible: root.popupOpen || area.containsMouse
    anchors.centerIn: parent
    width: parent.width
    height: Math.min(parent.height, Hud.ch + 8)
    color: root.popupOpen ? Hud.hot : "transparent"
    border.width: root.popupOpen ? 0 : Hud.px
    border.color: Hud.dim
  }

  Row {
    id: row
    x: Math.round((parent.width - width) / 2)
    y: Math.round((parent.height - height) / 2)
    spacing: Hud.cw

    Line {
      text: root.playIcon
      color: root.ink
    }

    // The title and artist as the player spells them.
    Line {
      visible: !root.vertical && root.title !== ""
      width: Math.min(root.maxLabelWidth, Math.ceil(implicitWidth))
      text: root.title + (root.artist ? "  \u00b7  " + root.artist : "")
      color: root.ink
    }
  }

  MouseArea {
    id: area
    anchors.fill: parent
    hoverEnabled: true
    cursorShape: root.activePlayer ? Qt.PointingHandCursor : Qt.ArrowCursor
    acceptedButtons: Qt.LeftButton | Qt.RightButton | Qt.MiddleButton

    onClicked: function(mouse) {
      if (!root.activePlayer) return
      if (mouse.button === Qt.MiddleButton) {
        if (root.mediaService) root.mediaService.runAction("next", false)
      } else if (mouse.button === Qt.RightButton) {
        root.popupOpen = !root.popupOpen
      } else {
        if (root.mediaService) root.mediaService.runAction("playPause", false)
      }
    }
    onWheel: function(wheel) {
      if (!root.activePlayer) return
      if (wheel.angleDelta.y > 0 && root.mediaService) root.mediaService.runAction("previous", false)
      else if (wheel.angleDelta.y < 0 && root.mediaService) root.mediaService.runAction("next", false)
    }
    onEntered: if (root.bar) root.bar.showTooltip(root, root.hasMedia ? (root.title + (root.artist ? " — " + root.artist : "")) : "")
    onExited: if (root.bar) root.bar.hideTooltip(root)
  }

  // The position is only asked for while it is on screen.
  Timer {
    interval: 1000
    repeat: true
    running: popup.visible && root.isPlaying
    onTriggered: if (root.activePlayer) root.activePlayer.positionChanged()
  }

  PopupCard {
    id: popup
    anchorItem: root
    bar: root.bar
    owner: root
    open: root.popupOpen
    contentWidth: popup.fittedContentWidth(Hud.cw * 46 + popup.padding * 2)
    contentHeight: popup.fittedContentHeight(column.implicitHeight)

    component Transport: Button {
      bordered: true
      foreground: enabled ? Hud.text : Hud.dim
      horizontalPadding: Hud.cw * 2
      verticalPadding: 2
    }

    Column {
      id: column
      anchors.fill: parent
      spacing: Hud.cw

      Row {
        spacing: Hud.cw * 2
        width: parent.width

        // The cover as it is, square, in a one-line frame.
        Rectangle {
          id: cover
          width: Hud.cw * 12
          height: width
          color: "transparent"
          border.width: Hud.px
          border.color: Hud.faint

          // Decode the art at the size it is drawn, and only while the popup
          // is visible. The popup is built on every monitor at startup, so
          // loading art eagerly would fetch, decode, and cache every track
          // even when the popup is never opened.
          SizedImage {
            id: albumArt
            anchors.fill: parent
            anchors.margins: Hud.px
            crop: true
            cache: false
            url: popup.visible && root.activePlayer && root.activePlayer.trackArtUrl ? root.activePlayer.trackArtUrl : ""
            visible: String(url) !== ""
          }

          Line {
            anchors.centerIn: parent
            visible: albumArt.status !== Image.Ready
            text: "\u{f075a}"
            color: Hud.dim
            font.pixelSize: Hud.ch * 2
          }
        }

        Column {
          width: parent.width - cover.width - Hud.cw * 2
          anchors.verticalCenter: cover.verticalCenter

          Line {
            text: root.title || I18n.t("media.nothingPlaying")
            label: !root.title
            color: Hud.pale
            width: parent.width
            wrapMode: Text.WrapAtWordBoundaryOrAnywhere
            maximumLineCount: 2
          }

          Line {
            text: root.artist
            width: parent.width
            visible: text !== ""
          }

          Line {
            text: root.activePlayer && root.activePlayer.trackAlbum ? root.activePlayer.trackAlbum : ""
            color: Hud.dim
            width: parent.width
            visible: text !== ""
          }
        }
      }

      // Where in the song: a click on the meter goes there, if the player can.
      Item {
        id: track
        readonly property real length: root.activePlayer && root.activePlayer.lengthSupported ? root.activePlayer.length : 0
        readonly property real position: root.activePlayer && root.activePlayer.positionSupported ? root.activePlayer.position : 0
        visible: length > 0
        width: parent.width
        height: Hud.ch

        Line { id: elapsed; text: root.clock(track.position) }
        Meter {
          id: meter
          x: Hud.cw * 8
          cells: Math.floor((track.width - Hud.cw * 16) / Hud.cw) - 2
          value: track.length > 0 ? track.position / track.length : 0
          MouseArea {
            parent: meter.parent
            x: meter.x + Hud.cw
            width: meter.width - Hud.cw * 2
            height: parent.height
            enabled: !!root.activePlayer && root.activePlayer.canSeek
            cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
            onClicked: function(mouse) { root.activePlayer.position = track.length * mouse.x / width }
          }
        }
        Line { anchors.right: parent.right; text: root.clock(track.length) }
      }

      Row {
        anchors.horizontalCenter: parent.horizontalCenter
        spacing: Hud.cw
        // Transport controls keep previous, play, next in every language,
        // matching their glyphs; media controls are not mirrored.
        LayoutMirroring.enabled: false
        LayoutMirroring.childrenInherit: true

        Transport {
          iconText: "\u{f04ae}"
          enabled: !!root.activePlayer && root.activePlayer.canGoPrevious
          onClicked: if (root.mediaService) root.mediaService.runAction("previous", false, root.mediaService.playerKey(root.activePlayer))
        }

        Transport {
          iconText: root.playIcon
          enabled: !!root.activePlayer && (root.activePlayer.canTogglePlaying || root.activePlayer.canPlay || root.activePlayer.canPause)
          onClicked: if (root.mediaService) root.mediaService.runAction("playPause", false, root.mediaService.playerKey(root.activePlayer))
        }

        Transport {
          iconText: "\u{f04ad}"
          enabled: !!root.activePlayer && root.activePlayer.canGoNext
          onClicked: if (root.mediaService) root.mediaService.runAction("next", false, root.mediaService.playerKey(root.activePlayer))
        }
      }

      PanelSeparator { visible: root.sourcePlayers.length > 1 }

      Column {
        id: sourceList
        visible: root.sourcePlayers.length > 1
        width: parent.width

        Repeater {
          model: root.sourcePlayers

          Choice {
            required property var modelData

            readonly property var player: modelData
            readonly property string sourceTitle: player ? (player.trackTitle || player.identity || player.desktopEntry || I18n.t("media.mediaSource")) : I18n.t("media.mediaSource")

            mark: !!root.activePlayer && !!player
              && root.mediaService.playerKey(root.activePlayer) === root.mediaService.playerKey(player)
            label: false
            text: sourceTitle
            value: (player && player.identity ? String(player.identity).slice(0, 14) : "") + " " + (player && player.isPlaying ? "\u{f040a}" : "\u{f03e4}")
            onClicked: if (root.mediaService) root.mediaService.selectPlayer(root.mediaService.playerKey(player))
          }
        }
      }
    }
  }
}
