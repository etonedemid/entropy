import QtQuick
import QtQuick.Controls
import Quickshell
import Quickshell.Io
import qs.Ui
import qs.Commons
import qs.Commons as Commons
import qs.Hud
import "../entropy-gpu/kit"
import "Model.js" as Model

// Running AI agents: their count in the bar, red when one needs you. The popup
// is a row each, jumps to their windows, and starts another. State comes from
// the warden's agents.json, watched.
Panel {
  id: root
  moduleName: "entropy.agents"
  ipcTarget: "entropy.agents"

  Commons.Translations { id: strings; directory: Qt.resolvedUrl("i18n") }

  readonly property string runtimeDir: Quickshell.env("XDG_RUNTIME_DIR") || ""
  readonly property string home: Quickshell.env("HOME") || ""
  readonly property bool vertical: bar ? bar.vertical : false

  property var sessions: []
  readonly property int waitingCount: Model.waiting(sessions)
  property real now: Date.now() / 1000

  function read(text) {
    var next = Model.parse(text)
    if (!next) return
    now = Date.now() / 1000
    sessions = next
  }

  // The folder is made first: a watch on a file in a folder that is not there
  // yet would never fire.
  Process {
    running: root.runtimeDir !== ""
    command: ["mkdir", "-p", "--", root.runtimeDir + "/entropy"]
    onExited: stateFile.path = root.runtimeDir + "/entropy/agents.json"
  }
  WatchedFile {
    id: stateFile
    onTextChanged: root.read(text)
  }

  // Only the words for "how long" need a clock, and only while they show.
  Timer {
    interval: 15000
    repeat: true
    running: root.opened
    onTriggered: root.now = Date.now() / 1000
  }

  readonly property string summary: {
    if (!sessions.length) return strings.t("none")
    var running = strings.tn("running", sessions.length).arg(Commons.I18n.formatNumber(sessions.length))
    if (!waitingCount) return running
    return strings.t("both").arg(running)
      .arg(strings.tn("waitingCount", waitingCount).arg(Commons.I18n.formatNumber(waitingCount)))
  }

  function tilde(path) {
    return home && (path === home || path.indexOf(home + "/") === 0) ? "~" + path.slice(home.length) : path
  }

  // ---- Jumping to a session's window.

  property string problem: ""
  // entropy-files finds the window (docs/files.md). Where it does not start, the script that it came from.
  property var finder: ["/usr/bin/entropy-files", "focus"]
  readonly property var older: ["python3", "/usr/lib/entropy/files/focus.py"]

  function focusSession(session) {
    if (focuser.running) return
    problem = ""
    if (!session.pid) { problem = strings.t("noWindow"); return }
    focuser.words = [String(session.pid), session.project]
    focuser.running = true
  }

  Process {
    id: focuser
    property var words: []
    property bool began: false
    function again() {
      if (root.finder === root.older) root.problem = strings.t("noAnswer")
      else { root.finder = root.older; running = true }
    }
    command: root.finder.concat(words)
    onStarted: began = true
    // One that could not start says nothing but that it does not run, and may say it twice.
    onRunningChanged: if (!running) { if (!began) Qt.callLater(again); began = false }
    onExited: function(code) {
      if (code === 0) root.close()
      else if (code > 5) Qt.callLater(again)
      else root.problem = strings.t(code === 3 ? "ended" : code === 4 ? "noWindow" : "noAnswer")
    }
  }

  // ---- Starting one, where the focused terminal is.

  property string hereDir: ""
  property string hereAgent: ""    // passed to entropy-agent; empty leaves it to the default
  property string hereName: ""     // the agent that will start; empty when there is a choice to make

  // The default agent if one is chosen, else the first one installed.
  Process {
    id: here
    command: ["bash", "-c",
      'chosen=$(entropy-default-agent 2>/dev/null); pass=; name=$chosen\n'
      + '[[ $chosen != server:* ]] || name=$(jq -r --arg id "${chosen#server:}" ".[\\$id].name // empty" ~/.config/entropy/providers.json)\n'
      + 'if [[ -z $chosen ]]; then for a in claude opencode pi hermes codex; do command -v $a >/dev/null && { pass=$a; name=$a; break; }; done; fi\n'
      + 'dir=$(entropy-cmd-terminal-cwd 2>/dev/null); dir=${dir:-$HOME}\n'
      + '[[ $dir == "$HOME" && -d $HOME/Work ]] && dir=$HOME/Work\n'
      + 'printf "%s\\n%s\\n%s\\n" "$pass" "$name" "$dir"']
    stdout: StdioCollector {
      waitForEnd: true
      onStreamFinished: {
        var lines = text.split("\n")
        root.hereAgent = lines[0] || ""
        root.hereName = lines[1] || ""
        root.hereDir = lines[2] || root.home
      }
    }
  }

  function startHere() {
    // Asked first with --check, so a failure has words; the launch itself is
    // not captured, or a shell would sit holding its pipe while the agent runs.
    var script = 'cd -- "$1" 2>/dev/null; flags=(${2:+--agent "$2"}); '
      + 'if [[ -n $4 ]] && ! out=$(entropy-agent --check "${flags[@]}" 2>&1); then '
      + 'exec entropy-notification-send -u critical "$3" "$out"; fi; '
      + 'exec entropy-agent --pick "${flags[@]}" >/dev/null 2>&1'
    Quickshell.execDetached(["bash", "-c", script, "_", hereDir || home, hereAgent, strings.t("startFailed"), hereName])
    close()
  }

  readonly property string hereText: {
    if (!hereDir) return ""
    if (!hereName) return strings.t("startPick").arg(tilde(hereDir))
    var names = { claude: "Claude Code", codex: "Codex", local: "Local model" }
    return strings.t("startIn").arg(names[hereName] || hereName).arg(tilde(hereDir))
  }

  function ageText(since) {
    var age = Model.age(since, now)
    return strings.t("age." + age.unit).arg(Commons.I18n.formatNumber(age.count))
  }

  // ---- Keyboard cursor: a session id, or "start".

  property string cursor: ""
  readonly property var keys: sessions.map(function(s) { return "s:" + s.id }).concat(["start"])
  onKeysChanged: if (cursor !== "" && keys.indexOf(cursor) < 0) cursor = keys[0]

  function move(step) {
    var at = keys.indexOf(cursor)
    cursor = keys[at < 0 ? 0 : Math.max(0, Math.min(keys.length - 1, at + step))]
  }

  function activate() {
    if (cursor === "start") { startHere(); return }
    for (var i = 0; i < sessions.length; i++)
      if ("s:" + sessions[i].id === cursor) { focusSession(sessions[i]); return }
  }

  onOpenedChanged: {
    cursor = ""
    problem = ""
    if (opened) {
      now = Date.now() / 1000
      here.running = true
    }
  }

  // ---- The bar: how many, in a red box when one needs you.

  readonly property bool shownInBar: sessions.length > 0 || opened
  visible: shownInBar
  implicitWidth: shownInBar ? button.implicitWidth : 0
  implicitHeight: shownInBar ? button.implicitHeight : 0

  WidgetButton {
    id: button
    anchors.fill: parent
    bar: root.bar
    labelVisible: false
    hasVisualContent: true
    alarm: root.waitingCount > 0
    fixedWidth: root.vertical ? -1 : face.width + Hud.cw * 2
    fixedHeight: root.vertical ? face.height + Hud.cw : -1
    tooltipText: root.summary
    onPressed: root.toggle()
    Accessible.role: Accessible.Button
    Accessible.name: root.summary
    Accessible.onPressAction: root.toggle()

    Grid {
      id: face
      x: Math.round((parent.width - width) / 2)
      y: Math.round((parent.height - height) / 2)
      columns: root.vertical ? 1 : 2
      spacing: root.vertical ? 0 : Hud.cw / 2
      horizontalItemAlignment: Grid.AlignHCenter
      verticalItemAlignment: Grid.AlignVCenter

      OpticalGlyph {
        width: Style.bar.iconCanvas
        height: Style.bar.iconCanvas
        text: "󰆍"
        fontFamily: root.bar ? root.bar.fontFamily : Hud.family
        fontSize: Style.bar.iconFont
        paintedSize: Style.bar.iconSize
        color: button.ink
      }
      Line {
        text: Commons.I18n.formatNumber(root.sessions.length)
        color: button.ink
      }
    }
  }

  // ---- The popup.

  KeyboardPanel {
    id: panel
    anchorItem: button
    owner: root
    bar: root.bar
    open: root.opened
    focusTarget: panel.loadedContent
    contentWidth: panel.fittedContentWidth(Hud.cw * 60 + panel.padding * 2)
    contentHeight: panel.fittedContentHeight(panel.loadedContentHeight)

    content: PanelKeyCatcher {
      implicitHeight: column.implicitHeight
      onMoveRequested: function(dx, dy) { root.move(dy !== 0 ? dy : dx) }
      onActivateRequested: root.activate()
      onCloseRequested: root.close()
      onTabRequested: function(direction) { root.switchPanel(direction) }

      Column {
        id: column
        width: parent.width
        spacing: Hud.cw

        PanelHero {
          title: strings.t("title")
          meta: root.summary
          iconComponent: Component {
            Line { text: "󰆍"; font.pixelSize: Hud.ch * 2; color: root.waitingCount ? Hud.hot : Hud.text }
          }
        }

        PanelSeparator {}

        Column {
          visible: root.sessions.length > 0
          width: parent.width

          Item {
            width: parent.width
            implicitHeight: Hud.row
            PanelSectionHeader { anchors.verticalCenter: parent.verticalCenter; text: strings.t("sessions") }
            More { anchors.right: parent.right; anchors.rightMargin: Hud.cw; anchors.verticalCenter: parent.verticalCenter; list: list }
          }

          ListView {
            id: list
            width: parent.width
            height: Math.min(count, 10) * Hud.row
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            snapMode: ListView.SnapToItem
            pixelAligned: true
            interactive: count > 10
            model: root.sessions

            Connections {
              target: root
              function onCursorChanged() {
                var at = root.keys.indexOf(root.cursor)
                if (at >= 0 && at < root.sessions.length) list.positionViewAtIndex(at, ListView.Contain)
              }
            }

            delegate: Entry {
              id: row
              required property var modelData
              readonly property string key: "s:" + modelData.id
              width: list.width
              nameX: Hud.cw * 13
              name: modelData.project
              note: modelData.tool
              noteLabel: false
              noteCells: 12
              value: root.ageText(modelData.since)
              valueCells: 8
              lit: root.cursor === key
              onPointed: root.cursor = key
              onClicked: root.focusSession(modelData)
              Accessible.role: Accessible.Button
              Accessible.name: [modelData.project, modelData.tool, strings.t(modelData.state), value].join(", ")
              Accessible.focused: lit
              Accessible.onPressAction: root.focusSession(modelData)

              Status {
                visible: row.modelData.state === "working" && root.opened
                color: row.lit ? Hud.focusText : Hud.hot
              }
              TitleBox {
                visible: row.modelData.state === "waiting"
                anchors.verticalCenter: parent.verticalCenter
                text: strings.t("needsYou")
              }
              Line {
                visible: row.modelData.state === "idle"
                label: true
                text: strings.t("idleTag")
                color: row.lit ? Hud.focusText : Hud.dim
              }
            }
          }
        }

        PanelSeparator { visible: root.sessions.length > 0 }

        Entry {
          width: parent.width
          name: strings.t("start")
          label: true
          tail: root.hereText
          tailColor: Hud.dim
          lit: root.cursor === "start"
          onPointed: root.cursor = "start"
          onClicked: root.startHere()
          Accessible.role: Accessible.Button
          Accessible.name: name + ", " + tail
          Accessible.focused: lit
          Accessible.onPressAction: root.startHere()
        }

        Item {
          visible: root.problem !== ""
          width: parent.width
          implicitHeight: Math.max(Hud.row, problemText.implicitHeight + Hud.cw)
          Status { y: Hud.cw / 2; is: "failed" }
          Line {
            id: problemText
            x: Hud.cw * 9
            y: Hud.cw / 2
            width: parent.width - x - Hud.cw
            wrapMode: Text.WrapAtWordBoundaryOrAnywhere
            color: Hud.pale
            text: root.problem
            Accessible.role: Accessible.AlertMessage
            Accessible.name: text
          }
        }

        Row {
          spacing: Hud.cw * 2
          topPadding: Hud.cw / 2
          KeyCap { visible: root.cursor === ""; key: strings.t("keyArrows"); does: strings.t("choose"); onClicked: root.move(1) }
          KeyCap {
            visible: root.cursor !== ""
            key: strings.t("keyEnter")
            does: strings.t(root.cursor === "start" ? "doStart" : "doFocus")
            onClicked: root.activate()
          }
          KeyCap { key: strings.t("keyEsc"); does: strings.t("close"); onClicked: root.close() }
        }
      }
    }
  }
}
