import QtQuick
import qs.Commons
import qs.Commons as Commons
import qs.Ui
import qs.Hud

// Entropy's updater in the bar: there when something is new, while an update runs, with its meter, until what it left is done,
// and red when one failed.
BarWidget {
  id: root
  moduleName: "entropy.system-update"

  readonly property var updateService: bar && bar.shell ? bar.shell.firstPartyServiceFor("entropy.system-update") : null
  readonly property bool running: !!updateService && updateService.busy === true
  readonly property bool failed: !!updateService && updateService.failed === true
  readonly property string due: updateService && updateService.due || ""
  readonly property bool shownInBar: running || failed || due !== "" || !!(updateService && updateService.updateAvailable)
  readonly property real share: running ? updateService.share : 0

  Commons.Translations { id: strings; directory: Qt.resolvedUrl("../../entropy-update/i18n") }

  function summon() { if (root.bar) root.bar.run("entropy-shell shell summon entropy.update '{}'") }

  visible: shownInBar
  implicitWidth: shownInBar ? button.implicitWidth : 0
  implicitHeight: shownInBar ? button.implicitHeight : 0

  WidgetButton {
    id: button
    anchors.fill: parent
    bar: root.bar
    labelVisible: false
    hasVisualContent: true
    alarm: root.failed
    readonly property bool wide: root.running && !root.vertical
    fixedWidth: root.vertical ? -1 : wide ? face.width + Hud.cw * 2 : Style.bar.statusSlot
    fixedHeight: root.vertical ? Style.bar.statusSlot : -1
    tooltipText: root.running ? strings.t("bar.running").replace("%1", Commons.I18n.formatNumber(Math.floor(root.share * 100)))
      : root.failed || root.due === "trouble" ? strings.t("bar.failed")
      : root.due !== "" ? strings.t("after." + root.due)
      : root.updateService && root.updateService.count ? strings.tn("bar.new", root.updateService.count).replace("%1", Commons.I18n.formatNumber(root.updateService.count)) : strings.t("title")
    onPressed: root.summon()
    Accessible.role: Accessible.Button
    Accessible.name: tooltipText
    Accessible.onPressAction: root.summon()

    Row {
      id: face
      x: Math.round((parent.width - width) / 2)
      y: Math.round((parent.height - height) / 2)
      spacing: Hud.cw / 2
      OpticalGlyph {
        width: Style.bar.iconCanvas
        height: Style.bar.iconCanvas
        text: "\uf021"
        fontFamily: root.bar ? root.bar.fontFamily : Hud.family
        fontSize: Style.bar.iconFont
        paintedSize: Style.bar.iconSize
        color: button.ink
      }
      Meter {
        visible: button.wide
        anchors.verticalCenter: parent.verticalCenter
        value: root.share
        cells: 5
        fill: button.ink
        frame: button.ink
        empty: button.reversed ? button.ink : Hud.faint
      }
    }
  }
}
