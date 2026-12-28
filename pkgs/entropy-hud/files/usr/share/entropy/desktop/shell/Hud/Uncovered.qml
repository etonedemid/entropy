import QtQuick
import Quickshell.Hyprland

// How much of a screen no window covers, 0 to 1. Hyprland tells when windows come and go, and our title bars tell when one
// has another place (entropymoved). Until that is heard once, this also asks every two seconds while `asking`: the answer
// makes whatever looks at the list of windows think anew, which was nearly all that the shell did on a quiet desktop.
Item {
  id: root
  property var screen: null
  property bool asking: true
  property real open: 1
  property bool told: false                // our title bars run
  readonly property int above: 30          // a window's title bar and frame, which its box leaves out

  function look() {
    var monitor = screen ? Hyprland.monitorFor(screen) : null
    if (!monitor || !monitor.activeWorkspace) { open = 1; return }
    var special = monitor.lastIpcObject && monitor.lastIpcObject.specialWorkspace ? String(monitor.lastIpcObject.specialWorkspace.name || "") : ""
    var list = Hyprland.toplevels.values, boxes = []
    for (var i = 0; i < list.length; i++) {
      var ipc = list[i].lastIpcObject, workspace = list[i].workspace
      if (!ipc || !ipc.at || !ipc.size || ipc.hidden || !workspace) continue
      if (workspace.id !== monitor.activeWorkspace.id && !(special && workspace.name === special) && !ipc.pinned) continue
      if (Number(ipc.fullscreen) & 2) { open = 0; return }
      boxes.push([ipc.at[0] - screen.x, ipc.at[1] - screen.y - above, ipc.size[0], ipc.size[1] + above])
    }
    var across = 48, down = 27, free = 0
    for (var n = 0; n < across * down; n++) {
      var x = (n % across + 0.5) / across * screen.width, y = (Math.floor(n / across) + 0.5) / down * screen.height
      if (!boxes.some(function(b) { return x >= b[0] && x < b[0] + b[2] && y >= b[1] && y < b[1] + b[3] })) free++
    }
    open = free / (across * down)
  }

  function ask() { Hyprland.refreshToplevels(); settle.restart() }
  onAskingChanged: if (asking) ask()
  onScreenChanged: look()
  Component.onCompleted: ask()
  Timer { interval: 2000; repeat: true; running: root.asking && !root.told; onTriggered: root.ask() }
  Timer { id: soon; interval: 120; onTriggered: root.ask() }
  Timer { id: settle; interval: 60; onTriggered: root.look() }
  // Hyprland is busy when a game ends and can answer later than that: what it says is looked at when it is here.
  Instantiator {
    active: root.asking
    model: Hyprland.toplevels
    delegate: Connections {
      required property var modelData
      target: modelData
      function onLastIpcObjectChanged() { settle.restart() }
    }
    onObjectAdded: settle.restart()
    onObjectRemoved: settle.restart()
  }
  // The title bars come and go with the settings, also while nobody asks here: what was heard before counts no longer.
  Connections {
    target: Hyprland
    function onRawEvent(event) { if (event.name === "configreloaded") root.told = false }
  }
  Connections {
    target: Hyprland
    enabled: root.asking
    function onRawEvent(event) {
      if (event.name === "entropymoved") root.told = true
      if (["entropymoved", "openwindow", "closewindow", "movewindowv2", "fullscreen", "workspacev2", "focusedmonv2", "activespecialv2", "changefloatingmode", "pin"].indexOf(event.name) >= 0) soon.restart()
    }
  }
}
