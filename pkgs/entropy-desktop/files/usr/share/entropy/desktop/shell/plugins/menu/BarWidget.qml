import QtQuick
import qs.Ui

BarWidget {
  id: root
  moduleName: "entropy.menu"

  implicitWidth: button.implicitWidth
  implicitHeight: button.implicitHeight

  BarIconButton {
    id: button
    anchors.fill: parent
    bar: root.bar
    text: "\ue900"
    fontFamily: "entropy"
    onPressed: function(button) {
      if (!root.bar) return
      if (button === Qt.RightButton) root.bar.run("xdg-terminal-exec")
      else if (!root.bar.shell || typeof root.bar.shell.toggle !== "function" || !root.bar.shell.toggle("entropy.menu", JSON.stringify({ menu: "root" })))
        root.bar.run("entropy-shell shell toggle entropy.menu '{\"menu\":\"root\"}'")
    }
  }
}
