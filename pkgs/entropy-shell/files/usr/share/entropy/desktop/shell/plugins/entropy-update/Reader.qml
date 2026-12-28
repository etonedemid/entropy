import QtQuick
import Quickshell
import Quickshell.Io
import qs.Commons
import "Model.js" as Model

// The updater's file, watched, and the program that changes it. Nothing here polls.
Item {
  id: root
  visible: false
  property var update: Model.empty()
  property bool known: false               // the file was read
  readonly property real share: Model.share(update)
  property string said: ""                 // why the program could not, in its own words; "?" when it has none
  readonly property bool telling: program.running
  readonly property string folder: (Quickshell.env("XDG_RUNTIME_DIR") || "/nowhere") + "/entropy"

  function tell(word, more) {
    if (program.running) return
    said = ""
    program.command = ["timeout", "30", "/usr/lib/entropy/entropy-updater", word].concat(more === undefined ? [] : [String(more)])
    program.running = true
  }
  function read(text) {
    var next = Model.parse(text, update)
    if (!next) return
    if (next.state !== update.state) said = ""
    known = true; update = next
  }

  // The folder is made first: a watch on a file in a folder that is not there would never fire.
  Process {
    running: true
    command: ["mkdir", "-p", "--", root.folder]
    onExited: {
      file.path = root.folder + "/update.json"
      // What is there already does not count as a change.
      Qt.callLater(function() { root.read(file.reader.text()) })
    }
  }
  WatchedFile { id: file; onTextChanged: root.read(text) }

  Process {
    id: program
    stderr: StdioCollector { id: words; waitForEnd: true }
    // "start" pressed twice: the first one did it.
    onExited: function(code) { root.said = code === 0 || program.command[3] === "start" && Model.busy(root.update) ? "" : code === 3 && Model.clean(words.text) || "?" }
  }
}
