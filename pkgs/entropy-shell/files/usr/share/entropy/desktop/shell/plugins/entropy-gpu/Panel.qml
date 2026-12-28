import QtQuick
import Quickshell
import Quickshell.Io
import qs.Ui
import qs.Commons
import qs.Commons as Commons
import qs.Hud
import "kit"
import "Model.js" as Model

// GPU memory: in the bar a five-cell meter while something heavy is on the card;
// in the popup who holds it and the way to get it back. State comes from the
// warden's gpu.json, watched.
Panel {
  id: root
  moduleName: "entropy.gpu"
  ipcTarget: "entropy.gpu"

  Commons.Translations { id: strings; directory: Qt.resolvedUrl("i18n") }

  readonly property string runtimeDir: Quickshell.env("XDG_RUNTIME_DIR") || ""
  readonly property bool vertical: bar ? bar.vertical : false

  property var gpu: Model.empty()
  readonly property string level: Model.level(gpu)
  readonly property bool hot: level === "hot"
  readonly property int parkedMib: Model.parkedMib(parkedFile.text, gpu.parked)
  readonly property bool numberReadout: setting("readout", "meter") === "number"

  function num(value, decimals) { return Commons.I18n.formatNumber(value, decimals || 0) }
  function gib(mib) { return num(mib / 1024, 1) }

  function read(text) {
    var next = Model.parse(text)
    if (next) gpu = next
  }

  // The folder is made first: a watch on a file in a folder that is not there
  // yet would never fire.
  Process {
    running: root.runtimeDir !== ""
    command: ["mkdir", "-p", "--", root.runtimeDir + "/entropy"]
    onExited: {
      stateFile.path = root.runtimeDir + "/entropy/gpu.json"
      parkedFile.path = root.runtimeDir + "/entropy/parked.json"
    }
  }
  WatchedFile {
    id: stateFile
    onTextChanged: root.read(text)
  }
  WatchedFile { id: parkedFile }

  // The warden reads the card more often while someone looks.
  Timer {
    interval: 20000
    repeat: true
    triggeredOnStart: true
    running: root.opened && root.runtimeDir !== ""
    onTriggered: Quickshell.execDetached(["touch", "--", root.runtimeDir + "/entropy/gpu.want"])
  }

  function toggleReadout() {
    var entry = { id: root.moduleName }
    for (var key in root.settings) if (key !== "id") entry[key] = root.settings[key]
    entry.readout = numberReadout ? "meter" : "number"
    root.settings = entry
    if (bar && bar.shell && typeof bar.shell.updateEntryInline === "function")
      bar.shell.updateEntryInline(root.moduleName, entry)
  }

  // ---- Actions, and the keyboard cursor over them.

  readonly property int freeableMib: gpu.holders.reduce(function(sum, h) { return sum + (h.freeable ? h.mib : 0) }, 0)
  readonly property bool anyFreeable: gpu.holders.some(function(h) { return h.freeable })
  readonly property var actions: {
    var list = []
    for (var i = 0; i < gpu.holders.length; i++)
      if (gpu.holders[i].freeable) list.push("h:" + gpu.holders[i].id)
    if (anyFreeable) list.push("all")
    if (gpu.parked.length) list.push("restore")
    return list
  }
  property string cursor: ""
  property int cursorAt: 0
  onCursorChanged: if (actions.indexOf(cursor) >= 0) cursorAt = actions.indexOf(cursor)
  // A row that went away hands the cursor to whatever took its place.
  onActionsChanged: if (cursor !== "" && actions.indexOf(cursor) < 0)
    cursor = actions.length ? actions[Math.min(cursorAt, actions.length - 1)] : ""

  function move(step) {
    if (!actions.length) return
    var at = actions.indexOf(cursor)
    cursor = actions[at < 0 ? 0 : Math.max(0, Math.min(actions.length - 1, at + step))]
  }

  function activate(key) {
    if (actions.indexOf(key) < 0 || command.running) return
    said = []
    if (key === "all") command.run(key, ["gpu", "free", "--json"])
    else if (key === "restore") command.run(key, ["gpu", "restore", "--json"], 300)
    else command.run(key, ["gpu", "free", key.slice(2), "--json"])
  }

  readonly property string parkedNames: {
    var names = gpu.parked.map(Model.parkedName)
    if (names.length === 2) return strings.t("two").arg(names[0]).arg(names[1])
    return names.length === 1 ? names[0] : ""
  }

  // How the last action went: [{ok, text}].
  property var said: []

  function lines(key, ok) {
    var out = Model.outcome(command.output)
    if (!out) return command.message === "" ? [] : [{ ok: ok, text: command.message.split("\n").slice(-2).join(" ") }]
    var list = []
    for (var i = 0; i < out.results.length; i++) {
      var r = out.results[i]
      var named = r.label === r.id ? Model.parkedName(Model.clean(r.id)) : Model.clean(r.label)
      var words = strings.t("failed").arg(named).arg(Model.clean(r.message, 160))
      if (!r.ok) list.push({ ok: false, text: words })
      else if (key === "restore") list.push({ ok: true, text: words })
    }
    if (key !== "restore" && out.results.some(function(r) { return r.ok }))
      list.unshift({ ok: true, ours: true, text: strings.t("freed").arg(gib(out.freed_mib || 0)) })
    if (!out.results.length) list.push({ ok: true, ours: true, text: strings.t(key === "restore" ? "nothingParked" : "nothingFree") })
    return list.slice(0, 3)
  }

  Command {
    id: command
    strings: strings
    onFinished: function(key, ok) {
      root.said = root.lines(key, ok)
      if (!ok && !root.opened && root.said.length)
        Quickshell.execDetached(["entropy-notification-send", "-u", "critical", strings.t("failedTitle"),
                                 root.said.map(function(l) { return l.text }).join("\n").replace(/[<>&]/g, " ")])
    }
  }

  onOpenedChanged: {
    cursor = ""
    if (!opened) said = []
  }

  // ---- The bar.

  readonly property bool shownInBar: gpu.present && (Model.heavy(gpu) || opened)
  visible: shownInBar
  implicitWidth: shownInBar ? button.implicitWidth : 0
  implicitHeight: shownInBar ? button.implicitHeight : 0

  readonly property string summary: gpu.present
    ? strings.t("tooltip").arg(gpu.name).arg(gib(gpu.used)).arg(gib(gpu.total)) : strings.t("absent")

  WidgetButton {
    id: button
    anchors.fill: parent
    bar: root.bar
    labelVisible: false
    hasVisualContent: true
    alarm: root.hot
    fixedWidth: root.vertical ? -1 : face.width + Hud.cw * 2
    fixedHeight: root.vertical ? face.height + Hud.cw : -1
    tooltipText: root.summary
    onPressed: function(b) {
      if (b === Qt.RightButton) root.toggleReadout()
      else root.toggle()
    }
    Accessible.role: Accessible.Button
    Accessible.name: root.summary
    Accessible.onPressAction: root.toggle()

    Row {
      id: face
      x: Math.round((parent.width - width) / 2)
      y: Math.round((parent.height - height) / 2)
      spacing: Hud.cw / 2

      OpticalGlyph {
        width: Style.bar.iconCanvas
        height: Style.bar.iconCanvas
        text: "󰘚"
        fontFamily: root.bar ? root.bar.fontFamily : Hud.family
        fontSize: Style.bar.iconFont
        paintedSize: Style.bar.iconSize
        color: button.ink
      }

      Meter {
        visible: !root.vertical && !root.numberReadout
        value: root.gpu.total ? root.gpu.used / root.gpu.total : 0
        cells: 5
        fill: button.ink
        frame: button.ink
        empty: button.reversed ? button.ink : Hud.faint
      }

      Line {
        visible: !root.vertical && root.numberReadout
        text: root.gib(root.gpu.used)
        color: button.ink
      }
    }
  }

  // ---- The popup.

  // "load  [######----]        62%"
  component Stat: Item {
    property alias label: name.text
    property alias share: meter.value
    property alias value: amount.text
    width: parent ? parent.width : 0
    implicitHeight: Hud.row
    Line { id: name; label: true; x: Hud.cw * 2; anchors.verticalCenter: parent.verticalCenter }
    Meter { id: meter; x: Hud.cw * 8; anchors.verticalCenter: parent.verticalCenter; cells: 10 }
    Line {
      id: amount
      color: Hud.pale
      anchors.right: parent.right
      anchors.rightMargin: Hud.cw
      anchors.verticalCenter: parent.verticalCenter
    }
    Accessible.role: Accessible.StaticText
    Accessible.name: label + " " + value
  }

  KeyboardPanel {
    id: panel
    anchorItem: button
    owner: root
    bar: root.bar
    open: root.opened
    focusTarget: panel.loadedContent
    contentWidth: panel.fittedContentWidth(Hud.cw * 50 + panel.padding * 2)
    contentHeight: panel.fittedContentHeight(panel.loadedContentHeight)

    content: PanelKeyCatcher {
      implicitHeight: column.implicitHeight
      onMoveRequested: function(dx, dy) { root.move(dy !== 0 ? dy : dx) }
      onActivateRequested: root.activate(root.cursor)
      onCloseRequested: root.close()
      onTabRequested: function(direction) { root.switchPanel(direction) }

      Column {
        id: column
        width: parent.width
        spacing: Hud.cw

        PanelHero {
          title: strings.t("name")
          detail: root.gpu.present ? root.gpu.name : ""
          meta: !root.gpu.present ? strings.t("absent")
            : strings.t(root.hot ? "hot" : root.gpu.gameRunning ? "inGame" : root.level)
          iconComponent: Component {
            Line { text: "󰘚"; font.pixelSize: Hud.ch * 2; color: root.hot ? Hud.hot : Hud.text }
          }
        }

        PanelSeparator { visible: root.gpu.present }

        Column {
          visible: root.gpu.present
          width: parent.width

          Item {
            width: parent.width
            implicitHeight: Hud.row
            PanelSectionHeader { anchors.verticalCenter: parent.verticalCenter; text: strings.t("vram") }
            Meter {
              x: Hud.cw * 8
              anchors.verticalCenter: parent.verticalCenter
              cells: 22
              value: root.gpu.total ? root.gpu.used / root.gpu.total : 0
              owed: root.gpu.total ? root.parkedMib / root.gpu.total : 0
              fill: root.hot ? Hud.hot : Hud.pale
            }
            Line {
              color: root.hot ? Hud.hot : Hud.pale
              anchors.right: parent.right
              anchors.rightMargin: Hud.cw
              anchors.verticalCenter: parent.verticalCenter
              text: strings.t("used").arg(root.gib(root.gpu.used)).arg(root.gib(root.gpu.total))
            }
          }

          Stat {
            label: strings.t("load")
            share: root.gpu.util / 100
            value: strings.t("loadValue").arg(root.num(root.gpu.util))
          }
          Stat {
            label: strings.t("temp")
            share: root.gpu.temp / 100
            value: strings.t("tempValue").arg(root.num(root.gpu.temp))
          }
          Stat {
            label: strings.t("power")
            share: root.gpu.limit ? root.gpu.watts / root.gpu.limit : 0
            value: root.gpu.limit
              ? strings.t("powerOf").arg(root.num(root.gpu.watts)).arg(root.num(root.gpu.limit))
              : strings.t("powerValue").arg(root.num(root.gpu.watts))
          }
          Item {
            visible: root.gpu.gameRunning && root.gpu.gameLabel !== ""
            width: parent.width
            implicitHeight: Hud.row
            Line { x: Hud.cw * 2; anchors.verticalCenter: parent.verticalCenter; label: true; text: strings.t("playing") }
            Line {
              x: Hud.cw * 10
              width: parent.width - x - Hud.cw
              anchors.verticalCenter: parent.verticalCenter
              text: root.gpu.gameLabel
              color: Hud.pale
            }
          }
        }

        PanelSeparator { visible: root.gpu.present }

        Column {
          visible: root.gpu.present
          width: parent.width

          Item {
            width: parent.width
            implicitHeight: Hud.row
            PanelSectionHeader { anchors.verticalCenter: parent.verticalCenter; text: strings.t("holders") }
            More { anchors.right: parent.right; anchors.rightMargin: Hud.cw; anchors.verticalCenter: parent.verticalCenter; list: holders }
          }

          Line {
            visible: root.gpu.holders.length === 0
            x: Hud.cw * 2
            height: Hud.row
            verticalAlignment: Text.AlignVCenter
            label: true
            color: Hud.dim
            text: strings.t("nobody")
          }

          ListView {
            id: holders
            width: parent.width
            height: Math.min(count, 8) * Hud.row
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            snapMode: ListView.SnapToItem
            pixelAligned: true
            interactive: count > 8
            model: root.gpu.holders

            Connections {
              target: root
              function onCursorChanged() {
                for (var i = 0; i < root.gpu.holders.length; i++)
                  if ("h:" + root.gpu.holders[i].id === root.cursor) holders.positionViewAtIndex(i, ListView.Contain)
              }
            }

            delegate: Entry {
              required property var modelData
              readonly property string key: "h:" + modelData.id
              width: holders.width
              icon: Model.icon(modelData)
              name: modelData.label
              pickable: modelData.freeable
              lit: root.cursor === key
              // Under the cursor the kind makes way for what Enter does.
              note: lit ? strings.t("free") : strings.t("kind." + modelData.kind)
              noteCells: 8
              valueCells: 9
              value: strings.t("gib").arg(root.gib(modelData.mib))
              valueLabel: false
              busy: command.key === key
              awake: root.opened
              onPointed: root.cursor = key
              onClicked: root.activate(key)
              Accessible.role: modelData.freeable ? Accessible.Button : Accessible.ListItem
              Accessible.name: modelData.freeable ? strings.t("freeName").arg(modelData.label)
                : modelData.label + ", " + strings.t("kind." + modelData.kind) + ", " + value
              Accessible.focused: lit
              Accessible.onPressAction: root.activate(key)
            }
          }
        }

        PanelSeparator { visible: root.anyFreeable || root.gpu.parked.length > 0 }

        Column {
          visible: root.anyFreeable || root.gpu.parked.length > 0
          width: parent.width

          Entry {
            visible: root.anyFreeable
            width: parent.width
            name: strings.t("freeAll")
            label: true
            danger: true
            value: strings.t("gib").arg(root.gib(root.freeableMib))
            valueLabel: false
            valueColor: Hud.dim
            lit: root.cursor === "all"
            busy: command.key === "all"
            awake: root.opened
            onPointed: root.cursor = "all"
            onClicked: root.activate("all")
            Accessible.role: Accessible.Button
            Accessible.name: name
            Accessible.focused: lit
            Accessible.onPressAction: root.activate("all")
          }
          Entry {
            visible: root.gpu.parked.length > 0
            width: parent.width
            name: strings.t(root.gpu.parked.length > 2 ? "restoreMany" : "restore")
            tail: root.parkedNames
            label: true
            value: root.parkedMib ? strings.t("gib").arg(root.gib(root.parkedMib)) : ""
            valueLabel: false
            valueColor: Hud.dim
            lit: root.cursor === "restore"
            busy: command.key === "restore"
            awake: root.opened
            onPointed: root.cursor = "restore"
            onClicked: root.activate("restore")
            Accessible.role: Accessible.Button
            Accessible.name: tail ? name + " " + tail : name
            Accessible.focused: lit
            Accessible.onPressAction: root.activate("restore")
          }
        }

        Column {
          visible: root.said.length > 0
          width: parent.width
          Repeater {
            model: root.said
            Item {
              required property var modelData
              width: parent ? parent.width : 0
              implicitHeight: Math.max(Hud.row, words.implicitHeight + Hud.cw)
              Status { id: state; y: Hud.cw / 2; is: modelData.ok ? "ok" : "failed" }
              Line {
                id: words
                x: Hud.cw * 9
                y: Hud.cw / 2
                width: parent.width - x - Hud.cw
                wrapMode: Text.WrapAtWordBoundaryOrAnywhere
                color: Hud.pale
                label: modelData.ours === true
                text: modelData.text
                Accessible.role: modelData.ok ? Accessible.StaticText : Accessible.AlertMessage
                Accessible.name: text
              }
            }
          }
        }

        Row {
          spacing: Hud.cw * 2
          topPadding: Hud.cw / 2
          KeyCap {
            visible: root.actions.length > 0 && root.cursor === ""
            key: strings.t("keyArrows")
            does: strings.t("choose")
            onClicked: root.move(1)
          }
          KeyCap {
            visible: root.cursor !== ""
            key: strings.t("keyEnter")
            does: strings.t(root.cursor === "restore" ? "doRestore" : "doFree")
            onClicked: root.activate(root.cursor)
          }
          KeyCap { key: strings.t("keyEsc"); does: strings.t("close"); onClicked: root.close() }
        }
      }
    }
  }
}
