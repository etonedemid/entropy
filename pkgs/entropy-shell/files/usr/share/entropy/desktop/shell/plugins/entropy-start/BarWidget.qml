import QtQuick
import qs.Commons
import qs.Commons as Commons
import qs.Ui
import qs.Hud

// The start button, a small galaxy, and the start menu that stands on the bar above it. Left or Super opens the menu,
// right the system menu, middle the main menu.
Panel {
  id: root
  moduleName: "entropy.start"
  ipcTarget: "entropy.start"

  readonly property bool vertical: bar ? bar.vertical : false

  implicitWidth: button.implicitWidth
  implicitHeight: button.implicitHeight

  Commons.Translations { id: strings; directory: Qt.resolvedUrl("i18n") }

  // Built once, shortly after the bar, so the first opening is as quick as the rest.
  Component.onCompleted: Qt.callLater(function() { if (root.bar) panel.ensureContent() })

  WidgetButton {
    id: button
    anchors.fill: parent
    bar: root.bar
    text: "\ue900"
    labelVisible: false
    fixedWidth: root.vertical ? -1 : Hud.cw * 4
    fixedHeight: root.vertical ? Hud.cw * 4 : -1
    tooltipText: strings.t("tooltip")
    Galaxy {
      anchors.centerIn: parent
      anchors.horizontalCenterOffset: parent.width % 2 / 2
      anchors.verticalCenterOffset: parent.height % 2 / 2
      turning: root.opened || button.pointed
      ink: button.reversed ? button.ink : "transparent"
    }
    onPressed: function(mouseButton) {
      if (!root.bar) return
      if (mouseButton === Qt.LeftButton) root.toggle()
      else {
        root.close()
        root.bar.run("entropy-menu toggle " + (mouseButton === Qt.RightButton ? "system" : "root"))
      }
    }
  }

  KeyboardPanel {
    id: panel
    anchorItem: root
    owner: root
    bar: root.bar
    open: root.opened
    padding: Hud.cw
    margin: Hud.cw
    gap: 0
    contentWidth: panel.fittedContentWidth(Hud.cw * 70)
    contentHeight: panel.fittedContentHeight(Hud.cw * 62)
    focusTarget: panel.loadedContent ? panel.loadedContent.prompt : null
    content: Component {
      Menu {
        bar: root.bar
        words: strings
        shown: root.opened
        onDismissed: root.close()
      }
    }
  }
}
