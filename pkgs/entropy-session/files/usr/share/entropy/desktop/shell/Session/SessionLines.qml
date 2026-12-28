// Author: etonedemid
// One of the two helpers in entropy-session that the shell reads: "saver" (who holds the screen on) or "input" (the input method). It
// says one line of JSON for every change. While the service starts anew, the last line stays true. When it does not answer, the same
// program does the work as a child of the shell, and so it does where there is no service at all.
import QtQuick
import Quickshell
import Quickshell.Io

Scope {
  id: root

  required property string helper
  signal heard(string line)
  signal silent()                 // whoever did it has ended, and the next has not begun

  property bool own: false        // our child does it
  property int tries: 0
  property string unsaid: ""

  function say(text) {
    unsaid += text + "\n"
    flush()
  }

  function flush() {
    if (unsaid === "") return
    if (own ? !child.running : !socket.told) return
    var text = unsaid
    unsaid = ""
    if (own) child.write(text)
    else { socket.write(text); socket.flush() }
  }

  Socket {
    id: socket
    property bool told: false     // it has said something, so somebody is there
    path: Quickshell.env("XDG_RUNTIME_DIR") + "/entropy/session.sock"
    connected: true
    onConnectionStateChanged: {
      told = false
      if (connected) {
        write(root.helper + "\n")
        flush()
        answer.restart()
      } else {
        answer.stop()
        again.restart()
      }
    }
    onError: if (!connected) again.restart()
    parser: SplitParser {
      onRead: line => {
        answer.stop()
        root.tries = 0
        if (line === "old") {     // a script does this one: our child starts it
          socket.told = false
          root.own = true
          return
        }
        socket.told = true
        root.own = false
        root.heard(line)
        root.flush()
      }
    }
  }

  // While the service starts anew, systemd keeps its socket open: who cannot even knock has no service. We look in now and then.
  Timer {
    id: again
    interval: root.tries < 5 ? 250 << root.tries : Math.min(60000 << (root.tries - 5), 600000)
    onTriggered: {
      root.tries = Math.min(root.tries + 1, 9)
      if (root.tries >= 2) root.own = true
      socket.connected = true
    }
  }

  Timer {
    id: answer
    interval: 3000
    onTriggered: root.own = true
  }

  Process {
    id: child
    command: ["/usr/bin/entropy-session", root.helper]
    running: root.own && !rest.running
    stdinEnabled: true            // it ends when this pipe closes, so it cannot outlive the shell
    onRunningChanged: if (running) root.flush()
    stdout: SplitParser { onRead: line => { if (root.own) root.heard(line) } }
    onExited: code => {
      if (!root.own) return
      root.silent()
      if (code !== 78) rest.restart()       // 78: there is no session bus to be on
    }
  }

  Timer { id: rest; interval: 5000 }
}
