import QtQuick
import Quickshell

// What the screen shows while the computer turns off. Entropy's own program does it: the galaxy whirls in over the
// desktop, says goodbye, and falls into the dark once the system is really going (docs/boot.md).
Item {
  id: root

  readonly property string program: "/usr/lib/entropy/boot/entropy-cover"
  property bool active: false

  // How long the caller has to wait before it turns the system off: not at all.
  function show(restart) {
    if (!active) Quickshell.execDetached([program, "goodbye"].concat(restart ? ["--restart"] : []))
    active = true
    forget.restart()
    return "0"
  }

  // The system stays on after all: the galaxy opens again.
  function hide() {
    if (active) Quickshell.execDetached([program, "goodbye", "back"])
    active = false
  }

  Timer { id: forget; interval: 16000; onTriggered: root.active = false }
}
