import QtQuick
import Quickshell.Io

// One `entropy` command at a time: what is running, and what it said when it
// ended. `strings` supplies command.missing, command.timeout, command.denied and
// command.failed. When the password dialog was closed the message is empty: who closed it knows.
Item {
  id: root
  visible: false

  property var strings: null
  property string key: ""       // the caller's name for what is running
  property string message: ""   // the command's own words once it ends
  property string output: ""    // all it printed, for --json answers
  property bool failed: false
  readonly property bool running: key !== ""

  signal finished(string key, bool ok)

  // Zero seconds is no limit, for work that must not be cut off halfway.
  function run(name, args, seconds) {
    if (running) return
    message = ""
    output = ""
    failed = false
    key = name
    process.command = ["timeout", String(seconds === undefined ? 120 : seconds), "entropy"].concat(args)
    process.running = true
  }

  function clear() {
    if (running) return
    message = ""
    failed = false
  }

  // Colors off, control codes out, and only the end of a long answer.
  function said(text) {
    var clean = String(text || "").replace(/\x1b\[[0-9;?]*[A-Za-z]/g, "").replace(/[\x00-\x08\x0b-\x1f\x7f]/g, "")
    return clean.trim().split("\n").slice(-6).join("\n").slice(-500)
  }

  Process {
    id: process
    environment: ({ NO_COLOR: "1" })
    stdout: StdioCollector { id: out; waitForEnd: true }
    stderr: StdioCollector { id: err; waitForEnd: true }
    onExited: function(code) {
      var name = root.key
      var text = root.said(code === 0 ? out.text : (err.text.trim() ? err.text : out.text))
      // 127 is also pkexec's "not authorized", so only timeout's own words count.
      if (code === 127 && err.text.indexOf("timeout:") === 0) text = root.strings.t("command.missing")
      else if (code === 124) text = root.strings.t("command.timeout")
      else if (code !== 0 && /: Request dismissed/.test(text)) text = ""
      else if (code !== 0 && /: Not authorized/.test(text)) text = root.strings.t("command.denied")
      else if (code !== 0 && !text) text = root.strings.t("command.failed").arg(code)
      root.failed = code !== 0
      root.output = out.text
      root.message = text
      root.key = ""
      root.finished(name, code === 0)
    }
  }
}
