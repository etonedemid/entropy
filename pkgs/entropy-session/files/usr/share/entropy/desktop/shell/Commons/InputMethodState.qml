pragma Singleton
import QtQuick
import Quickshell
import qs.Session

// Entropy: the state of Fcitx comes from entropy-session.service, which asks Fcitx only while there is something to switch. So there is
// nothing to save here by reading Fcitx's settings, and no Python, Bash or dbus-monitor.
Singleton {
  id: root
  property var state: ({})

  function cycle(back) {
    lines.say(back ? "cycle back" : "cycle")
    return true
  }

  // One reader and pending selection for every monitor's keyboard widget.
  SessionLines {
    id: lines
    helper: "input"
    onHeard: line => { try { root.state = JSON.parse(line) } catch (e) {} }
    onSilent: root.state = ({})
  }
}
