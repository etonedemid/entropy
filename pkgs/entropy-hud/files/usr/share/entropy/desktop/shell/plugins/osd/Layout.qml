import QtQuick
import Quickshell.Hyprland
import qs.Hud

// Tells when the keyboard layout changes. Loaded by itself, so that nothing in here can take the display with it.
Connections {
  id: root
  signal switched(string name)
  target: Keyboard
  function onSwitched() { settle.restart() }

  // Alt + Shift + Tab is Alt + Shift too: the layout goes there and back (entropy/hypr/32-switcher.lua), and nobody meant it.
  property string told: ""
  property Timer _first: Timer { interval: 3000; running: true; onTriggered: if (root.told === "") root.told = Keyboard.layout }
  property bool passing: false
  property Timer _settle: Timer {
    id: settle
    interval: 150
    onTriggered: if (!root.passing && Keyboard.layout !== root.told) { root.told = Keyboard.layout; root.switched(root.told) }
  }
  property Connections _hypr: Connections {
    target: Hyprland
    function onRawEvent(event) {
      if (event.name !== "submap") return
      root.passing = String(event.data) === "entropy-switch"
      if (!root.passing) settle.restart()
    }
  }
}
