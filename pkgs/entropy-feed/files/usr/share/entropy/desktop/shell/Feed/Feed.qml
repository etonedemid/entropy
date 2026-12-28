pragma Singleton
// Author: etonedemid
// What entropy-feed tells the shell (docs/feed.md). One program waits for four places: the input devices, the plugins' files, the sound
// and the clipboard. A place begins its part here and listens to it. When the program cannot do a part, that part is `lost` for as long
// as the shell runs, and its place starts its old helpers; the other parts go on.
import QtQuick
import Quickshell
import Quickshell.Io

Singleton {
  id: root

  component Part: QtObject {
    required property string name
    property string order: ""     // what its place wants, "" while there is none
    property var owner: null      // that place
    property bool up: false
    property bool lost: false
    property var ends: []         // when it failed, within the last minute
    signal ready()                // it waits from here on: whatever came before went unseen
    signal silent()
    signal heard(string word, string rest)
  }
  readonly property Part input: Part { name: "input" }
  readonly property Part plugins: Part { name: "plugins" }
  readonly property Part sound: Part { name: "sound" }
  readonly property Part clip: Part { name: "clip" }
  readonly property var parts: [input, plugins, sound, clip]
  readonly property var words: ({ input: input, plugin: plugins, ports: sound, source: sound, clip: clip })

  property bool greeted: false
  property string guilty: ""      // the part that took the program down, in its last words

  // OWNER listens to PART from here on. False: the part is lost already, and OWNER needs its old helpers at once.
  function begin(part, order, owner) {
    part.owner = owner
    part.order = JSON.stringify(order)
    if (part.lost) return false
    if (greeted) give(part)
    else start()
    return true
  }

  // OWNER goes. The shell builds a panel anew when a plugin changes: its next one may have begun before this one is gone.
  function end(part, owner) {
    if (part.owner !== owner) return
    part.owner = null
    part.order = ""
    part.up = false
    if (greeted && !part.lost) feed.write("stop " + JSON.stringify({ place: part.name }) + "\n")
  }

  // For the clipboard's part, while it is up. False: nobody has heard it.
  function tell(word, what) {
    if (!greeted || !clip.up) return false
    feed.write(word + " " + JSON.stringify(what) + "\n")
    return true
  }

  // TEXT is the clipboard from here on. A secret stays out of the history, and goes after SECONDS.
  function copy(text, seconds) {
    return tell("copy", { type: "text", text: String(text), secret: seconds > 0, seconds: seconds || 0 })
  }

  function start() {
    if (!feed.running && !again.running && parts.some(p => p.order && !p.lost)) feed.running = true
  }

  function give(part) {
    if (part.order && !part.lost) feed.write(part.name + " " + part.order + "\n")
  }

  function down(part) {
    if (!part.up) return
    part.up = false
    part.silent()
  }

  // Three times in a minute, and its place has its old helpers back.
  function failed(part, why, forGood) {
    if (!part.order || part.lost) return
    down(part)
    var now = Date.now()
    part.ends = part.ends.filter(t => now - t < 60000).concat([now])
    if (!forGood && part.ends.length < 3) return
    console.warn("entropy-feed: " + part.name + ": " + why + "; the old helpers do it from here on")
    part.lost = true
  }

  function hear(line) {
    var at = line.indexOf(" ")
    var word = at < 0 ? line : line.slice(0, at)
    var rest = at < 0 ? "" : line.slice(at + 1)
    if (words[word]) return words[word].heard(word, rest)
    if (word === "hello") {
      greeting.stop()
      if (rest !== "1") {         // an update brought another one than this file knows
        parts.forEach(p => failed(p, "it speaks another language", true))
        feed.running = false
        return
      }
      greeted = true
      parts.forEach(give)
      return
    }
    at = rest.indexOf(" ")
    var part = parts.find(p => p.name === (at < 0 ? rest : rest.slice(0, at)))
    if (word === "fault") guilty = rest
    else if (!part) return
    else if (word === "up") {
      if (!part.order) return     // it has ended meanwhile
      part.up = true
      part.ready()
    } else if (word === "down") down(part)
    else if (word === "lost") failed(part, rest.slice(at + 1), true)
    else if (word === "failed") {
      failed(part, rest.slice(at + 1), false)
      if (!part.lost) once.restart()
    }
  }

  function over() {
    greeting.stop()
    greeted = false
    var one = parts.find(p => p.name === guilty)
    parts.forEach(p => {
      if (!one || p === one) failed(p, "the program ends", false)
      down(p)
    })
    guilty = ""
    if (parts.some(p => p.order && !p.lost)) again.restart()
  }

  Process {
    id: feed
    command: ["/usr/bin/entropy-feed", "serve"]
    stdinEnabled: true            // it ends when this pipe closes, so it cannot outlive the shell
    onStarted: greeting.restart()
    onRunningChanged: if (!running) root.over()
    stdout: SplitParser { onRead: line => root.hear(line) }
  }

  Timer { id: greeting; interval: 5000; onTriggered: feed.running = false }
  Timer { id: again; interval: 500; onTriggered: root.start() }
  // Parts that failed alone begin again, the program goes on.
  Timer { id: once; interval: 1000; onTriggered: if (root.greeted) root.parts.forEach(p => { if (!p.up && p.ends.length) root.give(p) }) }
}
