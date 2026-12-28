// One notification: a scrap with its program's name over the top edge. Layout.js
// decides where it goes; the card owns only what happens inside its own edges.

import QtQuick
import Quickshell
import qs.Commons
import qs.Commons as Commons
import qs.Hud
import qs.Ui

import "Security.js" as Security
import "Delivery.js" as Delivery
import "Store.js" as Store
import "Icons.js" as Icons

Item {
  id: card

  property var row: ({})
  property var place: ({ y: 0, scale: 1, opacity: 1, z: 1, front: true, hidden: false })
  property var scene: null                   // owns the clock; without it the card stands still
  property bool expanded: false
  property bool sole: false                  // the only card on screen
  property bool paused: false
  property bool hovered: false
  property bool showActions: place.front
  property bool selected: false              // the keyboard's card
  property int choice: 0                     // which of its buttons is lit then
  property string own: ""                    // what Enter does by itself: "open", "dismiss" or nothing
  property double now: Date.now()
  property real baseWidth: Hud.cw * 54
  property var actions: []                   // what the sender put on the wire

  // The pointer in the deck's coordinates: the deck owns hover, so cards and
  // their buttons work out what is under it themselves.
  property real hoverX: -1
  property real hoverY: -1
  readonly property real localHoverX: hoverX - x
  readonly property real localHoverY: hoverY - y

  function pointerOver(item) {
    if (!hovered) return false
    var origin = item.mapToItem(card, 0, 0)
    return localHoverX >= origin.x && localHoverX <= origin.x + item.width
        && localHoverY >= origin.y && localHoverY <= origin.y + item.height
  }

  // Nothing while it is fresh, then minutes, then the clock time, then
  // "yesterday", then the day.
  function ago() {
    var t = Number(row.ts || 0) * 1000
    if (!t) return ""
    var s = Math.max(0, (now - t) / 1000)
    if (s < 300) return ""
    if (s < 3600) return I18n.t("notifications.minutesAgo").arg(I18n.formatNumber(Math.round(s / 60)))
    var then = new Date(t)
    var locale = Qt.locale(I18n.formatLocale)
    var sameDay = new Date(now).toDateString() === then.toDateString()
    if (sameDay) return locale.toString(then, "HH:mm")
    var yest = new Date(now - 86400000).toDateString() === then.toDateString()
    if (yest) return I18n.t("notifications.yesterday")
    return locale.toString(then, "ddd")
  }

  signal expired()
  signal activated()
  signal dismissed()
  signal codeCopied(string code)
  signal actionInvoked(string identifier)
  signal execInvoked(int index)
  signal ownInvoked()
  signal linkOpened()

  readonly property bool critical: row.urgency === 2
  readonly property bool hasBody: String(row.body || "").length > 0
  readonly property bool hasValue: row.value !== undefined && row.value >= 0
  readonly property string ageText: ago()
  readonly property bool redacted: Store.redacted(row)
  // The desktop's own toasts and bare notify-send calls name no program, and a
  // summary that opens with its own glyph already has its mark.
  readonly property bool anonymous: row.app === "entropy-action" || row.app === "notify-send"
  readonly property bool glyphLed: Delivery.summaryStartsWithGlyph(row.summary)

  // Whose it is. A name like org.telegram.desktop gives way to the one its desktop entry has.
  function word(key) { return scene && scene.words ? scene.words.t(key) : key }
  readonly property string source: {
    var name = String(row.source || row.app || "")
    if (row.app === "entropy-action") return "Entropy"
    if (name === "" || row.app === "notify-send") return word("notice")
    var entry = /^[a-z0-9_-]+(\.[A-Za-z0-9_-]+){2,}$/.test(row.app) && name === row.app ? DesktopEntries.heuristicLookup(name) : null
    return entry && entry.name ? entry.name : name
  }

  // A card behind the front of a collapsed deck is a blank scrap under a scrap.
  readonly property bool blank: !expanded && !place.front

  // The body opens in an open deck, or on hover when nothing else is on
  // screen. Never in a collapsed stack: every card there is drawn at the front
  // one's height, so a tall one would hang out of it.
  readonly property bool bodyOpen: expanded || (hovered && sole)
  readonly property int bodyLines: bodyOpen ? 8 : 2

  // Every code the body carried; two or more have to say which they copy.
  readonly property var foundCodes: {
    var all = String(row.codes || row.code || "").split(" ")
    var out = []
    for (var i = 0; i < all.length; i++) if (all[i]) out.push(all[i])
    return out
  }

  // Buttons an Entropy sender asked for (--action), as commands the shell runs.
  readonly property var execActions: Security.parseExecActions(row.execActions) || []

  // Every button, in Delivery.deeds' order, with the code labels translated.
  readonly property var allDeeds: {
    var out = Delivery.deeds(row, actions)
    for (var i = 0; i < out.length; i++)
      if (out[i].kind === "code")
        out[i].label = foundCodes.length > 1 ? I18n.t("notifications.copyThisCode").arg(out[i].value)
                                             : I18n.t("notifications.copyCode")
    return out
  }
  // With the keyboard on it, a card says first what Enter does, and each button its number.
  readonly property var buttons: {
    var out = selected && own !== "" ? [{ kind: "own", value: own, label: word(own) }] : []
    for (var i = 0; i < allDeeds.length; i++)
      out.push({ kind: allDeeds[i].kind, value: allDeeds[i].value,
                 label: (selected && i < 9 ? (i + 1) + " " : "") + allDeeds[i].label })
    return out
  }

  // Marks on the headline. Buttons say for themselves that a card can be
  // acted on; a verification code is marked even where they are hidden.
  readonly property var marks: {
    var out = []
    if (String(row.code || "")) out.push("\u{f0306}")
    return out
  }

  function doDeed(deed) {
    var kind = String(deed.kind || "")
    if (kind === "own") { ownInvoked(); return }
    if (kind === "action") { actionInvoked(String(deed.value)); return }
    if (kind === "exec") { execInvoked(Number(deed.value)); return }
    codeCopied(String(deed.value))
    copiedCode = String(deed.value)
    tick.restart()
  }

  // The code last copied, said for a moment: copying is silent.
  property string copiedCode: ""
  Timer { id: tick; interval: 1400; onTriggered: card.copiedCode = "" }

  // Pausing holds the remaining time rather than restarting it.
  // An update (replaces_id) rewrites the row in place with a new arrival
  // time, and gets a fresh display period of its own duration. Its picture
  // may be new at the same path, so the image is read again too.
  property real remaining: Number(row.duration || 0)
  readonly property bool ticking: Number(row.duration || 0) > 0 && !paused
  readonly property string arrival: String(row.ts) + ":" + String(row.duration)
  property bool reloading: false
  onArrivalChanged: {
    remaining = Number(row.duration || 0)
    thumb.failed = 0
    if (!thumb.photo) return
    reloading = true
    Qt.callLater(function() { card.reloading = false })
  }

  // Coarse: nothing draws the time left, only the expiry needs it.
  Timer {
    interval: 500
    repeat: true
    running: card.ticking && card.remaining > 0
    onTriggered: {
      card.remaining -= interval
      if (card.remaining <= 0) card.expired()
    }
  }

  // Every notice is as wide as the others.
  readonly property real targetWidth: baseWidth
  property real drawnWidth: targetWidth

  width: drawnWidth > 0 ? drawnWidth : targetWidth
  height: drawnHeight

  LayoutMirroring.enabled: Commons.I18n.rightToLeft
  LayoutMirroring.childrenInherit: true

  // ---------------------------------------------------- what the scene reads
  //
  // On the letter grid: text rows are one letter high, everything stands two
  // letters in from the sides, and the name hangs over the edge by half a row.
  readonly property int inset: Hud.cw * 2
  readonly property int padding: Math.round((Hud.row + Hud.cw * 2 - Hud.ch) / 2)
  readonly property int above: padding + (tagged ? Hud.px : 0)
  readonly property bool tagged: place.front || !expanded
  readonly property int over: tagged ? Math.round((Hud.ch + 2) / 2) : 0
  readonly property int textLeft: inset + (thumb.visible ? thumb.width + (thumb.compact ? Hud.cw * 3 - thumb.width : Hud.cw * 2) : 0)

  // Summed explicitly rather than taken from the laid-out height minus the
  // action area: that area's height derives from the card's, so subtracting it
  // back out is a binding loop. hasBody, not bodyBox.visible: Item.visible
  // includes ancestors, and an inactive output must not shrink the measurement.
  readonly property real textBlock: title.implicitHeight + (hasBody ? bodyBox.implicitHeight : 0) + (hasValue ? Hud.row : 0)

  // The same block at its two-line height: the icon is centred on this so a
  // body opening on hover does not walk it down the card.
  readonly property real restingBlock: title.implicitHeight + (hasBody ? bodyBox.restHeight : 0) + (hasValue ? Hud.row : 0)

  // A block shorter than the mark is centred against it, measured at rest.
  readonly property real textOffset: Math.max(0, Math.round((thumb.height - restingBlock) / 2))

  readonly property real fixedHeight: over + padding * 2 + Math.max(thumb.height, textOffset + textBlock)

  // The height this card's *state* implies, a step function the deck lays out
  // from. Feeding a mid-animation height back into the layout stalls the stack.
  readonly property real targetHeight: fixedHeight + deedArea.wanted

  // The height the scene says it is right now, on the way there.
  property real drawnHeight: targetHeight

  y: scene ? scene.at(row.key, "y") : 0
  z: place.z
  opacity: place.hidden ? 0 : (scene ? scene.at(row.key, "opacity") : 1)

  // `visible` is deliberately unbound: anything derived from layout output
  // (opacity, place.hidden) closes a binding loop through `heights`. A hidden
  // card is at opacity 0 and costs no drawing; `enabled` refuses the pointer.
  enabled: !place.hidden && !place.leaving

  // Under the content so buttons get their clicks first; anything that does
  // not accept a click falls through to here.
  MouseArea {
    anchors.fill: parent
    // Not hoverEnabled: a card taking hover would starve the deck's region.
    hoverEnabled: false
    acceptedButtons: Qt.LeftButton | Qt.MiddleButton | Qt.RightButton
    cursorShape: Qt.PointingHandCursor

    onClicked: function(mouse) {
      if (mouse.button === Qt.LeftButton) card.activated()
      else card.dismissed()
    }
  }

  Scrap {
    id: plate
    x: card.place.inset || 0
    y: card.over
    width: card.width - 2 * x
    height: Math.max(0, card.height - card.over)
    floating: true
    restless: card.critical
    restMin: 4
    restMax: 11
    tick: card.selected ? Hud.pale : card.critical ? Hud.hot : Hud.faint
    // Its own broken edge, the same for as long as it stands.
    seed: String(card.row.key || "").split("").reduce(function(sum, letter) { return (sum * 31 + letter.charCodeAt(0)) % 997 }, 1)

    Item {
      id: body
      anchors.fill: parent
      visible: !card.blank
      clip: true

      // The sender's image, else the icon resolved for its source, else the
      // glyph the sender asked for. The name is on the tag.
      Item {
        id: thumb
        readonly property bool pictured: best !== "" && failed < sources.length
        readonly property bool glyphed: !pictured && String(card.row.glyph || "").length > 0
        // A one-line toast keeps its mark at text size beside the line.
        readonly property bool compact: !photo && !card.hasBody && !card.hasValue
        width: pictured || glyphed ? (compact ? Hud.ch + 4 : Hud.cw * 6) : 0
        height: width === 0 ? 0 : compact ? Hud.ch : photo ? Hud.ch * 3 : (Hud.ch + 4) * 2
        visible: width > 0
        anchors.left: parent.left
        anchors.leftMargin: card.inset
        y: card.above + Math.max(0, Math.round((card.restingBlock - height) / 2))

        function entryIcon(icon) {
          var value = String(icon || "")
          if (value.charAt(0) === "/") return Util.fileUrl(value)
          if (!value) return ""
          var library = card.scene && card.scene.shell ? card.scene.shell.appLibrary : null
          var indexed = library && library.iconIndex && Object.prototype.hasOwnProperty.call(library.iconIndex, value)
            ? library.iconIndex[value] : ""
          // The icon theme before the launcher's art: its icons are line drawings, the art is shaded and turns to a blot.
          var themed = Quickshell.iconPath(value, true)
          if (themed) return themed
          // Qt can keep missing an installed icon; the app library's index
          // refreshes on app changes and keeps these icons available live.
          return indexed ? library.iconSource(value) : ""
        }

        // The system's own drawing for a program it knows, as the taskbar shows it: themed launcher art is filled and shaded.
        function drawnIcon(name) {
          var table = card.scene && card.scene.iconTable || ({}), key = String(name).toLowerCase()
          return Object.prototype.hasOwnProperty.call(table, key) ? AppIcons.file(table[key]) : ""
        }

        // Only what the sender handed over and what is installed for its source:
        // Quickshell.iconPath answers "" for a missing icon when asked to check,
        // where a bare image://icon/ URL would draw a checkerboard.
        readonly property string sent: /^image:\/\/qsimage\/[0-9]+\/[0-9]+$/.test(String(card.row.image || ""))
                                       ? String(card.row.image) : Security.localImageUrl(card.row.image)

        // Best first: the sender's picture, our drawing, the icon theme, then a
        // desktop entry's icon (Icons.candidates has the names). A file that will not load gives way to the next.
        function firstOf(names, look) {
          for (var i = 0; i < names.length; i++) {
            var found = look(names[i])
            if (found) return found
          }
          return ""
        }
        readonly property var sources: {
          var appsRevision = DesktopEntries.applications.values.length
          var want = Icons.candidates(card.row)
          var found = [sent,
            firstOf(want.themed.concat(want.entries), drawnIcon),
            firstOf(want.themed, function(name) { return thumb.entryIcon(name) }),
            firstOf(want.entries, function(name) {
              var entry = DesktopEntries.heuristicLookup(name)
              return entry ? thumb.entryIcon(entry.icon) : ""
            })]
          return found.filter(function(url, i) { return url && found.indexOf(url) === i })
        }
        readonly property string sourcesKey: sources.join("\n")
        property int failed: 0
        onSourcesKeyChanged: failed = 0
        readonly property string best: sources[failed] || ""
        readonly property bool photo: best !== "" && best === sent

        Text {
          textFormat: Text.PlainText
          anchors.centerIn: parent
          visible: thumb.glyphed
          text: String(card.row.glyph || "")
          color: Hud.pale
          font.family: Delivery.entropyGlyph(card.row.glyph) ? "entropy" : Hud.family
          font.pixelSize: thumb.compact ? Hud.ch : Hud.ch * 2
        }

        // What the sender sent, as it is.
        Image {
          anchors.fill: parent
          visible: thumb.photo
          source: thumb.photo && !card.reloading ? thumb.best : ""
          onStatusChanged: if (status === Image.Error && thumb.failed < thumb.sources.length) thumb.failed += 1
          fillMode: Image.PreserveAspectCrop
          sourceSize.width: thumb.width * Screen.devicePixelRatio
          sourceSize.height: thumb.height * Screen.devicePixelRatio
          asynchronous: true
          // A sender may write each picture to the same path (cover art, say).
          cache: thumb.best.indexOf("file:") !== 0
        }

        // A program's icon in one color, like the icons of the bar.
        MonoIcon {
          anchors.centerIn: parent
          visible: thumb.pictured && !thumb.photo
          source: visible ? thumb.best : ""
          size: thumb.compact ? Hud.ch + 4 : (Hud.ch + 4) * 2
          onStatusChanged: if (status === Image.Error && thumb.failed < thumb.sources.length) thumb.failed += 1
        }
      }

      Item {
        id: column
        anchors.left: parent.left
        anchors.leftMargin: card.textLeft
        anchors.right: parent.right
        anchors.rightMargin: card.inset
        y: card.above + card.textOffset
        height: card.textBlock

        // Title, marks, and when it arrived.
        Line {
          id: title
          anchors.left: parent.left
          width: Math.max(1, card.targetWidth - card.textLeft - card.inset
                 - (stamp.visible ? stamp.width + Hud.cw * 2 : 0)
                 - (titleMarks.visible ? titleMarks.width + Hud.cw : 0))
          text: card.redacted ? I18n.t("notifications.redactedSummary") : String(card.row.summary || "")
          color: Hud.pale
          wrapMode: Text.Wrap
          maximumLineCount: card.bodyOpen ? 8 : 3
        }

        Row {
          id: titleMarks
          visible: card.marks.length > 0
          // Placed by arithmetic, so it follows a right-to-left card itself.
          readonly property real titleInk: Math.min(title.implicitWidth, title.width)
          x: card.LayoutMirroring.enabled
             ? title.x + title.width - titleInk - Hud.cw - width
             : title.x + titleInk + Hud.cw
          spacing: Hud.cw
          Repeater {
            model: card.marks
            Line { required property var modelData; text: modelData; color: Hud.pale }
          }
        }

        Line {
          id: stamp
          visible: card.ageText !== ""
          anchors.right: parent.right
          label: true
          text: card.ageText
          color: Hud.dim
        }

        // StyledText, not RichText: it covers the tags Markup lets through,
        // keeps links clickable, and can still end a long body in an ellipsis.
        // Letters this size are neither bold nor slanted, so both are pale.
        Text {
          id: bodyBox
          y: title.implicitHeight
          width: Math.max(1, card.targetWidth - card.textLeft - card.inset)
          // The closed height, read only by the icon so it does not move.
          readonly property real restHeight: Hud.ch * Math.min(2, lineCount)
          visible: card.hasBody

          textFormat: Text.StyledText
          text: card.redacted ? I18n.t("notifications.redactedBody")
                              : String(card.row.bodyRich || "").replace(/<(b|i|strong)>/gi, "<font color=\"" + Hud.pale + "\">").replace(/<\/(b|i|strong)>/gi, "</font>")
          color: Hud.text
          linkColor: Hud.pale
          font.family: Hud.family
          font.pixelSize: Hud.ch
          wrapMode: Text.Wrap
          maximumLineCount: card.bodyLines
          elide: Text.ElideRight
          // Second gate: Markup already drops anchors it will not vouch for.
          onLinkActivated: function(url) { card.linkOpened(); Security.openExternalUrl(url) }
        }

        // How far along it is, when the sender says so.
        Meter {
          visible: card.hasValue
          anchors.bottom: parent.bottom
          cells: Math.max(4, Math.floor(bodyBox.width / Hud.cw) - 6)
          value: card.hasValue ? card.row.value / 100 : 0
        }
        Line {
          visible: card.hasValue
          anchors.right: parent.right
          anchors.bottom: parent.bottom
          text: card.hasValue ? I18n.formatNumber(Math.round(card.row.value)) : ""
          color: Hud.pale
        }
      }

      // The buttons, side by side under the text, in as many lines as they
      // need. In a long open deck only the card under the pointer, or the
      // keyboard, has them; otherwise every card, or the front one.
      Item {
        id: deedArea
        anchors.left: parent.left
        anchors.leftMargin: card.textLeft
        y: card.fixedHeight - card.over - card.padding * 2 + card.above + Hud.cw
        width: card.targetWidth - card.textLeft - card.inset

        readonly property bool shown: card.buttons.length > 0 && (card.showActions || card.selected)
        readonly property int pitch: Hud.row + Hud.cw / 2
        readonly property var spots: {
          var out = [], x = 0, y = 0
          for (var i = 0; i < card.buttons.length; i++) {
            var w = Math.min(width, Math.ceil(metrics.advanceWidth(card.buttons[i].label) / Hud.cw + 4) * Hud.cw)
            if (x > 0 && x + w > width) { x = 0; y += pitch }
            out.push({ x: x, y: y, width: w })
            x += w + Hud.cw
          }
          return out
        }
        readonly property real wanted: shown && spots.length ? spots[spots.length - 1].y + pitch + Hud.cw / 2 : 0
        visible: shown

        FontMetrics { id: metrics; font.family: Hud.family; font.pixelSize: Hud.ch }

        Repeater {
          model: deedArea.shown ? card.buttons : []
          Button {
            id: deed
            required property var modelData
            required property int index
            readonly property var spot: deedArea.spots[index] || ({ x: 0, y: 0, width: 0 })
            readonly property bool taken: modelData.kind === "code" && card.copiedCode === String(modelData.value)
            x: card.LayoutMirroring.enabled ? deedArea.width - spot.x - spot.width : spot.x
            y: spot.y
            width: spot.width
            height: Hud.row
            bordered: true
            text: taken ? card.word("copied") : String(modelData.label || "")
            foreground: Hud.pale
            hasCursor: card.selected ? index === card.choice : card.pointerOver(deed)
            onClicked: card.doDeed(modelData)
            onRightClicked: card.dismissed()
          }
        }
      }
    }
  }

  // The name of its program, beside the scrap and not in it: it stays whole while the scrap tears.
  TitleBox {
    id: tag
    visible: card.tagged && !card.blank
    anchors.left: parent.left
    anchors.leftMargin: card.inset
    plain: !card.critical
    lower: false
    text: card.source
    width: Math.min(implicitWidth, card.width - card.inset * 2 - (rest.visible ? rest.width : 0))
  }
  // How many more there are under it.
  Rectangle {
    id: rest
    visible: tag.visible && (card.place.behind || 0) > 0
    anchors.left: tag.right
    y: tag.y
    width: restCount.implicitWidth + Hud.cw
    height: tag.height
    color: Hud.box
    Line { id: restCount; anchors.centerIn: parent; text: "+" + (card.place.behind || 0); color: Hud.text }
  }

  // Closes it: in the corner, in the margin nothing else uses.
  Rectangle {
    id: shut
    readonly property bool hot: card.pointerOver(shut)
    visible: card.hovered && !card.selected && !card.blank
    anchors.right: parent.right
    y: card.over + Hud.px
    width: Hud.cw * 2
    height: Hud.ch
    color: hot ? Hud.focus : Hud.box
    Line { anchors.centerIn: parent; text: "x"; color: shut.hot ? Hud.focusText : Hud.dim }
    MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: card.dismissed() }
  }
}
