pragma Singleton
import QtQuick
import Quickshell
import Quickshell.Hyprland
import Quickshell.Io
import "../plugins/bar/widgets/KeyboardLayoutModel.js" as Model

// The keyboard's layout, by the short name the bar shows for it, and Caps Lock. It asks Hyprland when a layout changes and
// when it is told to; nothing runs in between.
Singleton {
  id: root
  property int layouts: 0
  property bool first: true             // it is the one the keyboard starts with
  readonly property string layout: Model.shortLabel(_full, _names).toLowerCase()
  property bool caps: false
  signal switched()

  property string _full: ""
  property var _names: ({})
  property string _typed: ""
  property bool _again: false

  function read() { if (devices.running) _again = true; else devices.running = true }

  Connections {
    target: Hyprland
    function onRawEvent(event) {
      var name = String(event && event.name || "")
      if (name === "activelayout") root._typed = Model.eventKeyboardName(event) || root._typed
      if (name === "activelayout" || name === "configreloaded") root.read()
    }
  }
  Process {
    running: true
    command: ["xkbcli", "list", "--load-exotic"]
    stdout: StdioCollector { onStreamFinished: { root._names = Model.layoutBriefs(text); root.read() } }
  }
  Process {
    id: devices
    command: ["hyprctl", "-j", "devices"]
    onRunningChanged: if (!running && root._again) { root._again = false; running = true }
    stdout: StdioCollector {
      onStreamFinished: {
        var typed = []
        try { typed = JSON.parse(text).keyboards.filter(function(k) { return Model.isTypedKeyboard(k.name) }) } catch (e) {}
        var now = Model.selectKeyboard(typed, root._typed)
        if (!now) return
        var known = root._full !== "" && root._full !== now.active_keymap
        root.layouts = String(now.layout || "").split(",").length
        root.first = !now.active_layout_index
        root.caps = typed.some(function(k) { return k.capsLock === true })
        root._full = String(now.active_keymap || "")
        if (known) root.switched()
      }
    }
  }
}
