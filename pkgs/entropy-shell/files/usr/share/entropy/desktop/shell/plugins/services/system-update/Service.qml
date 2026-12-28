import QtQuick
import Quickshell
import Quickshell.Io
import qs.Commons
import qs.Commons as Commons
import "../../entropy-update" as Updater
import "../../entropy-update/Model.js" as Model

// Entropy: nothing is asked for here. The updater writes its file when it looks and while it works; this reads it for the mark
// in the bar and for the window, brings the window back after the shell started anew, and says when an update has ended.
Item {
  id: root

  property var shell: null
  readonly property alias reader: reader
  readonly property var update: reader.update
  readonly property real share: reader.share
  readonly property bool busy: Model.busy(update)
  readonly property bool failed: update.state === "failed" || Model.owed(update)
  readonly property int count: busy ? 0 : Model.count(update)
  readonly property bool updateAvailable: count > 0
  readonly property string due: Model.due(update)

  // Its own signal, not the reader's: inside that one `update` is still the one before.
  onUpdateChanged: follow()
  Updater.Reader { id: reader }
  Commons.Translations { id: strings; directory: Qt.resolvedUrl("../../entropy-update/i18n") }

  function refresh() { reader.tell("look") }
  function clear() { if (!busy) reader.tell(Model.over(update) ? "forget" : "look") }

  ShellIpc {
    target: "entropy.system-update"
    function refresh(): void { root.refresh() }
    function clear(): void { root.clear() }
  }

  // ---- Whether the window is open, and the last end that somebody was told of. Kept for the next shell.

  property bool open: false
  property real told: 0
  property bool awake: false
  property string notice: ""               // the title of the one that was sent
  // Those of a shell before this one stay, too: a failure is critical and waits for somebody.
  function dismiss() {
    var service = shell ? shell.firstPartyServiceFor("entropy.notifications") : null
    if (service) [notice, strings.t("bar.failed")].forEach(function(title) { service.dismissBySummary(title) })
    notice = ""
  }
  FileView { id: memory; path: reader.folder + "/update-window.json"; blockLoading: true; blockWrites: true; printErrors: false }
  function keep() { memory.setText(JSON.stringify({ open: open, told: told })) }

  // The window says so itself.
  function shown(yes) {
    if (Model.over(update)) told = update.ended
    // It would lie over the window and say the same.
    if (yes) dismiss()
    open = yes
    keep()
  }

  function summon() { if (!shell || !shell.summon("entropy.update", "{}")) again.start() }
  Timer { id: again; interval: 500; property int left: 20; onTriggered: if (left-- > 0) root.summon() }

  function follow() {
    if (!reader.known) return
    if (!awake) {
      awake = true
      var was = {}
      try { was = JSON.parse(memory.text()) || {} } catch (e) {}
      // At a login the updater brings back an end from before: no news.
      told = was.told === undefined && Model.over(update) ? update.ended : Number(was.told) || 0
      if (was.open === true && (Model.busy(update) || Model.over(update))) { open = true; Qt.callLater(summon) }
    }
    if (!Model.over(update) || update.ended === told) return
    told = update.ended
    keep()
    if (open || update.state === "stopped") return
    dismiss()
    // Not `due`: it follows after this.
    var done = update.state === "done", left = Model.due(update), trouble = update.after ? update.after.trouble : [], words = update.error ? update.error.text : ""
    if (done) words = (left === "trouble" ? [] : [strings.t("after." + (left || "none"))])
      .concat(trouble.length ? [strings.t("part.trouble") + ": " + trouble.map(function(t) { return Model.named(t, strings) }).join(", ")] : []).join("\n")
    notice = strings.t(!done ? "bar.failed" : trouble.length ? "title.partly" : "title.done")
    Quickshell.execDetached(["entropy-notification-send", "--app-name", "Entropy", "-g", "\uf021", "-u", done ? "normal" : "critical", notice,
                             words.replace(/[<>&]/g, " "), "--exec", "entropy-shell", "shell", "summon", "entropy.update", "{}"])
  }
}
