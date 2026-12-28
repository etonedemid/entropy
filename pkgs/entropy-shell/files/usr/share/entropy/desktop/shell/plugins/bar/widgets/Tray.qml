import Quickshell
import QtQuick
import Quickshell.Services.SystemTray
import qs.Commons
import qs.Commons as Commons
import qs.Hud
import qs.Ui
import "TrayModel.js" as TrayModel

BarWidget {
  id: root
  moduleName: "entropy.tray"

  property bool expanded: false
  property bool managePopupOpen: false
  property bool trayMenuOpen: false
  property var activeTrayItem: null
  property var activeTrayAnchor: null
  readonly property color foreground: bar ? bar.barForeground : Commons.Color.foreground
  readonly property string fontFamily: bar ? bar.fontFamily : Style.font.family
  readonly property var pinnedIds: settings.pinned instanceof Array ? settings.pinned : []
  readonly property var hiddenIds: settings.hidden instanceof Array ? settings.hidden : []
  readonly property var pinnedItems: bucket("pinned")
  readonly property var drawerItems: bucket("drawer")
  readonly property var allItems: bucket("all")
  readonly property int drawerCount: drawerItems.length
  readonly property int trayItemExtent: Style.bar.iconSlot
  readonly property int trayItemGap: 0
  readonly property int trayJoinGap: 0
  // Bar widgets dragged into the tray section sit in the drawer after the
  // app icons. The bar draws them into sectionHost, and outlines it while a
  // widget is dragged, as it does the center box.
  property Item sectionHost: null
  // The part of the tray section the drawer shows, in the tray ({ x, y,
  // width, height }), or null while it shows none of it. It moves with the
  // drawer's contents as they slide in and out, and is cut to the drawer as
  // they are, so the bar's outline of it never reaches past the tray.
  readonly property var sectionShown: trayContent.item ? trayContent.item.sectionShown : null
  readonly property int sectionCount: bar && bar.layoutConfig && Array.isArray(bar.layoutConfig.tray) ? bar.layoutConfig.tray.length : 0
  readonly property real sectionExtent: sectionHost ? (vertical ? sectionHost.implicitHeight : sectionHost.implicitWidth) : 0
  readonly property bool hasDrawer: allItems.length > 0 || sectionCount > 0 || barDragging
  readonly property int drawerExtent: drawerCount * trayItemExtent + Math.max(0, drawerCount - 1) * trayItemGap + sectionExtent
  // A widget being dragged along the bar opens the drawer, to show where it
  // can go, and so does any panel open from the tray or the tray section.
  readonly property bool barDragging: !!bar && bar.traySectionDragActive === true
  readonly property bool holdOpen: trayMenuOpen || managePopupOpen || barDragging || (!!bar && bar.traySectionPopoutOpen === true)
  // The red box is the icon whose menu is open, or the arrow for the list of icons.
  property Item chevron: null
  readonly property Item openPanelIndicatorItem: trayMenuOpen ? activeTrayAnchor : managePopupOpen ? chevron : null
  // Expand briskly on hover and collapse slightly faster so the drawer stays crisp.
  // The drawer opens and shuts at once.
  readonly property int expandDuration: 0
  readonly property int collapseDuration: 0
  readonly property bool drawerOpen: expanded || holdOpen
  property real revealProgress: 0
  readonly property real revealExtent: drawerExtent * revealProgress
  // The pinned icons sit against the tray's fixed edge with the chevron past
  // them. Opening, the drawer grows the tray between the two and pushes the
  // chevron out of the way, while the pointer that opened it stays over the
  // drawer. A centered tray keeps the end-fixed arrangement.
  readonly property bool fixedAtStart: fixedEdge === "start"
  // The edge the tray section's widgets grow from: the one the pinned icons
  // keep to, beside which the section opens.
  readonly property string sectionEdge: fixedAtStart ? "start" : "end"

  // Submenu drill-down state. QsMenuEntry.display() renders a *platform* menu,
  // which Quickshell refuses unless the shell root sets `//@ pragma
  // UseQApplication` - entropy's shell.qml does not, so every submenu click was
  // a silent no-op ("Cannot display PlatformMenuEntry as quickshell was not
  // started in QApplication mode" in the shell log) and apps whose whole UI is
  // submenus, e.g. radiotray-ng's station list, were unusable. QsMenuEntry
  // inherits QsMenuHandle, so a child entry can feed a nested QsMenuOpener and
  // render inside this popup instead of going through the platform. Each level
  // keeps its own live opener: a child entry is owned by its parent opener's
  // model, so collapsing the stack to a single opener would destroy the very
  // entry being displayed (submenu turns up empty).
  property var submenuStack: []
  readonly property int submenuDepth: submenuStack.length
  readonly property string currentTitle: submenuDepth > 0 ? submenuStack[submenuDepth - 1].title : ""
  readonly property var currentChildren: submenuDepth > 0
    ? submenuStack[submenuDepth - 1].opener.children
    : trayMenuOpener.children

  // Changing level rebuilds the row delegates synchronously, so the next
  // row lands under a cursor that hasn't moved. Submenu clicks used to be
  // silent no-ops, which trained users to click them twice, and that second
  // click would now fire whatever entry took the spot. Ignore row clicks for
  // a beat after each level change; a deliberate follow-up click is slower.
  property bool menuLevelSettling: false

  Component {
    id: submenuOpenerComponent
    QsMenuOpener {}
  }

  Timer {
    id: menuLevelSettleTimer
    interval: 250
    onTriggered: root.menuLevelSettling = false
  }

  function settleMenuLevel() {
    menuLevelSettling = true
    menuLevelSettleTimer.restart()
  }

  function resetTrayMenu() {
    menuLevelSettling = false
    menuLevelSettleTimer.stop()
    // Flickable keeps its offset across a model swap whenever the new content
    // is still tall enough to hold it, so a menu dismissed while scrolled
    // would otherwise reopen part-way down with its first entries off screen.
    trayMenuFlick.contentY = 0
    // Clear the reactive stack before tearing anything down, so no binding can
    // read a partially-destroyed opener while this runs. Then destroy deepest
    // first: an inner opener's menu entry is owned by its parent's children
    // model, so destroying a parent first would invalidate an entry a still-
    // live child opener references.
    var openers = submenuStack
    submenuStack = []
    for (var i = openers.length - 1; i >= 0; i--) openers[i].opener.destroy()
  }

  function enterSubmenu(entry, title) {
    var opener = submenuOpenerComponent.createObject(root, { menu: entry })
    if (!opener) return
    var stack = submenuStack.slice()
    stack.push({ opener: opener, title: title })
    submenuStack = stack
    settleMenuLevel()
  }

  function leaveSubmenu() {
    if (submenuStack.length === 0) return
    var stack = submenuStack.slice()
    var top = stack.pop()
    submenuStack = stack
    top.opener.destroy()
    settleMenuLevel()
  }

  function close() {
    managePopupOpen = false
    trayMenuOpen = false
  }

  function openTrayMenu(item, anchorItem, mouse) {
    if (!item) return

    // Apps that draw their own context menu (Windows apps under Wine) publish
    // no D-Bus menu, and Quickshell can only show D-Bus menus. Ask the app
    // for its menu instead.
    if (!item.hasMenu) {
      Util.execArgv(["entropy-tray-context-menu", item.id])
      return
    }

    if (!item.menu) {
      var point = anchorItem.QsWindow.contentItem.mapFromItem(anchorItem, mouse.x, mouse.y)
      item.display(anchorItem.QsWindow.window, point.x, point.y)
      return
    }

    // Reset before switching items: trayMenuOpener.menu binds to
    // activeTrayItem.menu, so assigning a new item invalidates the old root's
    // children immediately, before any nested opener referencing them would
    // otherwise get torn down.
    resetTrayMenu()
    activeTrayItem = item
    activeTrayAnchor = anchorItem
    trayMenuOpen = true
  }

  function trayIconSource(icon) {
    // Quickshell already resolves the tray icon into a ready-to-use image://
    // URL, including a "?path=" fallback search dir for apps that ship their
    // tray icon outside a standard theme (e.g. Steam's flat public/ dir). Hand
    // it straight to IconImage; guessing a theme sub-directory here only broke
    // apps whose layout didn't match the guess.
    return String(icon || "")
  }

  // Symbolic icons ship a fixed fill (light or dark) that the host is meant
  // to recolor to its foreground; detect them by the freedesktop "-symbolic"
  // name suffix so they can be tinted instead of rendered as-is.
  function iconIsSymbolic(icon) {
    var name = String(icon || "").split("?")[0]
    return name.slice(-9) === "-symbolic"
  }

  function trayTooltip(item) {
    return item.tooltipTitle || item.title || item.id || ""
  }

  function classifyItem(item) {
    var iid = String(item.id || "")
    if (hiddenIds.indexOf(iid) !== -1) return "hidden"
    if (pinnedIds.indexOf(iid) !== -1) return "pinned"
    return "drawer"
  }

  function ownedByEntropy(item) {
    var layout = root.bar && root.bar.layoutConfig ? root.bar.layoutConfig : null
    return TrayModel.ownedByEntropy(item, layout)
  }

  function bucket(category) {
    var values = SystemTray.items.values
    var result = []
    for (var i = 0; i < values.length; i++) {
      var item = values[i]
      if (item.status === Status.Passive) continue
      if (ownedByEntropy(item)) continue
      if (category === "all") {
        result.push(item)
        continue
      }
      if (classifyItem(item) === category) result.push(item)
    }
    return result
  }

  function persistTrayState(pinned, hidden) {
    if (!root.bar || !root.bar.shell || typeof root.bar.shell.updateEntryInline !== "function") return
    var id = root.moduleName || "entropy.tray"
    root.bar.shell.updateEntryInline(id, { id: id, pinned: pinned, hidden: hidden })
  }

  function togglePin(iid) {
    var p = pinnedIds.slice(), h = hiddenIds.slice()
    var idx = p.indexOf(iid)
    if (idx !== -1) p.splice(idx, 1)
    else {
      p.push(iid)
      var hi = h.indexOf(iid)
      if (hi !== -1) h.splice(hi, 1)
    }
    persistTrayState(p, h)
  }

  function toggleHide(iid) {
    var p = pinnedIds.slice(), h = hiddenIds.slice()
    var idx = h.indexOf(iid)
    if (idx !== -1) h.splice(idx, 1)
    else {
      h.push(iid)
      var pi = p.indexOf(iid)
      if (pi !== -1) p.splice(pi, 1)
    }
    persistTrayState(p, h)
  }

  visible: pinnedItems.length > 0 || hasDrawer
  clip: false
  implicitWidth: root.vertical ? root.barSize : trayContent.implicitWidth
  implicitHeight: root.vertical ? trayContent.implicitHeight : root.barSize

  Component.onCompleted: revealProgress = drawerOpen ? 1 : 0

  onDrawerOpenChanged: {
    revealAnimation.stop()
    var target = drawerOpen ? 1 : 0
    var duration = Style.duration(drawerOpen ? expandDuration : collapseDuration)
    if (duration <= 0) {
      revealProgress = target
      return
    }
    revealAnimation.to = target
    revealAnimation.duration = duration
    revealAnimation.start()
  }

  NumberAnimation {
    id: revealAnimation
    target: root
    property: "revealProgress"
    easing.type: Easing.Bezier
    easing.bezierCurve: Style.easeOut
  }

  // The section from `start`, `length` long along the bar, as far as the
  // drawer's clip from `clipStart`, `clipLength` long, shows it
  // (TrayModel.shownSpan).
  function shownSection(clipStart, clipLength, start, length) {
    var span = TrayModel.shownSpan(clipStart, clipLength, start, length)
    if (!span) return null
    return vertical
      ? { x: 0, y: span.start, width: barSize, height: span.length }
      : { x: span.start, y: 0, width: span.length, height: barSize }
  }

  Loader {
    id: trayContent
    anchors.fill: parent
    sourceComponent: root.vertical ? verticalTray : horizontalTray
  }

  Component {
    id: horizontalTray

    Item {
      id: horizontalTrayRoot

      readonly property int chevronWidth: root.hasDrawer ? expandIcon.implicitWidth : 0
      readonly property var sectionShown: root.shownSection(drawerArea.x + trayClip.x, trayClip.width, drawerArea.x + trayClip.x + drawerContent.x + section.x, section.width)

      implicitWidth: pinnedRow.implicitWidth + chevronWidth + root.revealExtent
      implicitHeight: root.barSize

      Item {
        id: drawerArea
        x: root.fixedAtStart ? pinnedRow.implicitWidth : 0
        width: horizontalTrayRoot.chevronWidth + root.revealExtent
        height: root.barSize
        visible: root.hasDrawer

        HoverHandler {
          onHoveredChanged: root.expanded = hovered
        }

        BarIconButton {
          id: expandIcon
          Component.onCompleted: root.chevron = expandIcon
          bar: root.bar
          width: implicitWidth
          height: implicitHeight
          x: root.fixedAtStart ? root.revealExtent : 0
          text: root.fixedAtStart ? "\uf054" : "\uf053"
          onPressed: function(button) {
            if (button === Qt.LeftButton || button === Qt.RightButton) root.managePopupOpen = !root.managePopupOpen
          }
        }

        // The icons and the tray section travel out with the chevron from
        // beside the pinned icons, the section nearest them.
        Item {
          id: trayClip
          x: root.fixedAtStart ? 0 : expandIcon.width
          anchors.verticalCenter: parent.verticalCenter
          width: root.revealExtent
          height: root.barSize
          clip: true

          Item {
            id: drawerContent
            x: root.fixedAtStart ? root.revealExtent - root.drawerExtent : 0
            width: root.drawerExtent
            height: root.barSize

            Row {
              id: trayIcons
              x: root.fixedAtStart ? root.sectionExtent : 0
              anchors.verticalCenter: parent.verticalCenter
              spacing: root.trayItemGap
              layer.enabled: true

              Repeater {
                model: root.drawerItems
                TrayItem {}
              }
            }

            // Placed by hand: a Row leaves a child with no width where it
            // was, and an empty section has none.
            SectionArea {
              id: section
              x: root.fixedAtStart ? 0 : trayIcons.width
              anchors.verticalCenter: parent.verticalCenter
            }
          }
        }
      }

      Row {
        id: pinnedRow
        x: root.fixedAtStart ? 0 : drawerArea.width
        anchors.verticalCenter: parent.verticalCenter
        spacing: root.trayItemGap
        leftPadding: !root.fixedAtStart && root.pinnedItems.length > 0 && root.allItems.length > 0 ? root.trayJoinGap : 0
        rightPadding: root.fixedAtStart && root.pinnedItems.length > 0 && root.allItems.length > 0 ? root.trayJoinGap : 0
        Repeater {
          model: root.pinnedItems
          TrayItem {}
        }
      }
    }
  }

  Component {
    id: verticalTray

    Item {
      id: verticalTrayRoot

      readonly property int chevronHeight: root.hasDrawer ? expandIcon.implicitHeight : 0
      readonly property var sectionShown: root.shownSection(drawerArea.y + trayClip.y, trayClip.height, drawerArea.y + trayClip.y + drawerContent.y + section.y, section.height)

      implicitWidth: root.barSize
      implicitHeight: pinnedCol.implicitHeight + chevronHeight + root.revealExtent

      Item {
        id: drawerArea
        y: root.fixedAtStart ? pinnedCol.implicitHeight : 0
        width: root.barSize
        height: verticalTrayRoot.chevronHeight + root.revealExtent
        visible: root.hasDrawer

        HoverHandler {
          onHoveredChanged: root.expanded = hovered
        }

        BarIconButton {
          id: expandIcon
          Component.onCompleted: root.chevron = expandIcon
          bar: root.bar
          width: implicitWidth
          height: implicitHeight
          y: root.fixedAtStart ? root.revealExtent : 0
          text: root.fixedAtStart ? "\uf054" : "\uf053"
          textRotation: 90
          onPressed: function(button) {
            if (button === Qt.LeftButton || button === Qt.RightButton) root.managePopupOpen = !root.managePopupOpen
          }
        }

        // The icons and the tray section travel out with the chevron from
        // beside the pinned icons, the section nearest them.
        Item {
          id: trayClip
          y: root.fixedAtStart ? 0 : expandIcon.height
          anchors.horizontalCenter: parent.horizontalCenter
          width: root.barSize
          height: root.revealExtent
          clip: true

          Item {
            id: drawerContent
            y: root.fixedAtStart ? root.revealExtent - root.drawerExtent : 0
            width: root.barSize
            height: root.drawerExtent

            Column {
              id: trayIcons
              y: root.fixedAtStart ? root.sectionExtent : 0
              anchors.horizontalCenter: parent.horizontalCenter
              spacing: root.trayItemGap
              layer.enabled: true

              Repeater {
                model: root.drawerItems
                TrayItem {}
              }
            }

            // Placed by hand: a Column leaves a child with no height where it
            // was, and an empty section has none.
            SectionArea {
              id: section
              y: root.fixedAtStart ? 0 : trayIcons.height
              anchors.horizontalCenter: parent.horizontalCenter
            }
          }
        }
      }

      Column {
        id: pinnedCol
        y: root.fixedAtStart ? 0 : drawerArea.height
        anchors.horizontalCenter: parent.horizontalCenter
        spacing: root.trayItemGap
        topPadding: !root.fixedAtStart && root.pinnedItems.length > 0 && root.allItems.length > 0 ? root.trayJoinGap : 0
        bottomPadding: root.fixedAtStart && root.pinnedItems.length > 0 && root.allItems.length > 0 ? root.trayJoinGap : 0
        Repeater {
          model: root.pinnedItems
          TrayItem {}
        }
      }
    }
  }

  PopupCard {
    id: managePopup
    anchorItem: root
    owner: root
    bar: root.bar
    open: root.managePopupOpen
    onVisibleChanged: if (!visible) manageFlick.contentY = 0
    contentWidth: managePopup.fittedContentWidth(Hud.cw * 46 + managePopup.padding * 2)
    contentHeight: managePopup.fittedContentHeight(
      manageHeader.implicitHeight + (root.allItems.length > 0 ? manageColumn.spacing + manageListColumn.implicitHeight : 0),
      Hud.row * 16
    )

    Column {
      id: manageColumn
      anchors.fill: parent
      spacing: Hud.cw

      Column {
        id: manageHeader
        width: parent.width
        spacing: Hud.cw

        Item {
          width: parent.width
          implicitHeight: Hud.ch
          TitleBox { text: Commons.I18n.t("tray.title") }
          More { anchors.right: parent.right; list: manageFlick }
        }

        Line {
          label: true
          text: Commons.I18n.t("tray.help")
          color: Hud.dim
          wrapMode: Text.WordWrap
          width: parent.width
        }

        Line {
          visible: root.allItems.length === 0
          label: true
          text: Commons.I18n.t("tray.empty")
          color: Hud.pale
          width: parent.width
          wrapMode: Text.WordWrap
        }
      }

      Flickable {
        id: manageFlick
        visible: root.allItems.length > 0
        width: manageColumn.width
        // Whole rows only.
        height: Math.max(0, Math.floor((manageColumn.height - manageHeader.height - manageColumn.spacing) / Hud.row)) * Hud.row
        contentWidth: width
        contentHeight: manageListColumn.implicitHeight
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        flickableDirection: Flickable.VerticalFlick
        interactive: contentHeight > height

        WheelScroll {
          flickable: manageFlick
          stepHeight: Hud.row
        }

        Column {
          id: manageListColumn
          width: manageFlick.width

          Repeater {
            model: root.allItems
            delegate: Item {
              id: rowRoot
              required property var modelData
              required property int index
              width: manageListColumn.width
              implicitHeight: Hud.row

              readonly property string itemId: String(modelData.id || "")
              readonly property string displayName: {
                var t = String(modelData.title || "").trim()
                if (t) return t
                var tt = String(modelData.tooltipTitle || "").trim()
                if (tt) return tt
                var id = String(modelData.id || "")
                var slash = id.lastIndexOf("/")
                return slash !== -1 ? id.substring(slash + 1) : (id || Commons.I18n.t("tray.unknown"))
              }
              readonly property bool isPinned: root.pinnedIds.indexOf(itemId) !== -1
              readonly property bool isHidden: root.hiddenIds.indexOf(itemId) !== -1

              TrayIcon {
                id: rowIcon
                anchors.verticalCenter: parent.verticalCenter
                size: Hud.ch
                color: rowRoot.isHidden ? Hud.dim : Hud.text
                icon: rowRoot.modelData.icon
              }

              Line {
                anchors.verticalCenter: parent.verticalCenter
                x: Hud.cw * 3
                width: rowHideBtn.x - x - Hud.cw
                text: rowRoot.displayName
                color: rowRoot.isHidden ? Hud.dim : Hud.text
              }

              Button {
                id: rowPinBtn
                width: Hud.cw * 7
                anchors.verticalCenter: parent.verticalCenter
                anchors.right: parent.right
                text: rowRoot.isPinned ? Commons.I18n.t("tray.unpin") : Commons.I18n.t("tray.pin")
                bordered: true
                foreground: Hud.text
                horizontalPadding: Hud.cw / 2
                verticalPadding: 2
                onClicked: root.togglePin(rowRoot.itemId)
              }

              Button {
                id: rowHideBtn
                width: Hud.cw * 6
                anchors.verticalCenter: parent.verticalCenter
                anchors.right: rowPinBtn.left
                anchors.rightMargin: Hud.cw
                text: rowRoot.isHidden ? Commons.I18n.t("tray.show") : Commons.I18n.t("tray.hide")
                bordered: true
                foreground: Hud.text
                horizontalPadding: Hud.cw / 2
                verticalPadding: 2
                onClicked: root.toggleHide(rowRoot.itemId)
              }
            }
          }
        }
      }
    }
  }

  QsMenuOpener {
    id: trayMenuOpener
    menu: root.activeTrayItem ? root.activeTrayItem.menu : null
  }

  PopupCard {
    id: trayMenuPopup
    anchorItem: root.activeTrayAnchor || root
    owner: root
    bar: root.bar
    open: root.trayMenuOpen
    // The card stays up for a moment after closing; resetting when it is gone
    // keeps a submenu from swapping to the root menu in front of the person.
    // Switching to a different tray item resets at once, in openTrayMenu().
    onVisibleChanged: if (!visible) root.resetTrayMenu()
    contentWidth: trayMenuPopup.fittedContentWidth(Hud.cw * 34 + trayMenuPopup.padding * 2)
    contentHeight: trayMenuPopup.fittedContentHeight(menuHeaderHeight + trayMenuColumn.implicitHeight, Hud.row * 16)

    // Column skips invisible children but keeps reporting their height, so
    // read the header's extent through its own visibility.
    readonly property int menuHeaderHeight: menuHeader.visible ? menuHeader.implicitHeight : 0

    // A check box or an icon anywhere in this menu makes room for one in every row.
    readonly property var entries: root.currentChildren ? root.currentChildren.values : []
    readonly property bool hasChecks: entries.some(function(e) { return !e.isSeparator && e.buttonType !== QsMenuButtonType.None })
    readonly property bool hasIcons: entries.some(function(e) { return !e.isSeparator && String(e.icon || "") !== "" })

    Column {
      id: trayMenuLayout
      anchors.fill: parent
      spacing: 0

      // Header for a drilled-into submenu: names where we are and walks back
      // out. Pinned above the Flickable rather than scrolling with the rows,
      // so the way back stays reachable in a submenu taller than the card.
      // Only present below the root level, so the root menu is unchanged.
      Column {
        id: menuHeader
        visible: root.submenuDepth > 0
        width: trayMenuLayout.width
        spacing: 0

        PopupMenuRow {
          id: menuBackRow
          onTriggered: {
            if (root.menuLevelSettling) return
            // Reset before the model swap so the parent level shows from
            // the top (same ordering as the row delegate below).
            trayMenuFlick.contentY = 0
            root.leaveSubmenu()
          }

          Line {
            anchors.verticalCenter: parent.verticalCenter
            x: Hud.cw * 2
            width: parent.width - x - Hud.cw
            // Back points against the reading direction.
            text: (Commons.I18n.rightToLeft ? "\u203a " : "\u2039 ") + root.currentTitle
            color: menuBackRow.hovered ? Hud.focusText : Hud.pale
          }
        }

        Item {
          width: menuHeader.width
          implicitHeight: Hud.cw
          Dashes { width: parent.width; anchors.verticalCenter: parent.verticalCenter }
        }
      }

      Flickable {
        id: trayMenuFlick
        width: trayMenuLayout.width
        height: trayMenuLayout.height - trayMenuPopup.menuHeaderHeight
        contentWidth: width
        contentHeight: trayMenuColumn.implicitHeight
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        flickableDirection: Flickable.VerticalFlick
        interactive: contentHeight > height

        WheelScroll {
          flickable: trayMenuFlick
          stepHeight: Hud.row
        }

        Column {
          id: trayMenuColumn
          width: trayMenuFlick.width
          spacing: 0

          Repeater {
            model: root.currentChildren

            delegate: Item {
              id: menuRow
              required property var modelData
              required property int index

              readonly property string rowText: String(modelData.text || "")
              readonly property string activeTitle: root.activeTrayItem ? String(root.activeTrayItem.title || root.activeTrayItem.id || "") : ""
              // Both only ever describe the root menu; inside a submenu the first
              // rows are real entries and must not be swallowed.
              readonly property bool atRoot: root.submenuDepth === 0
              readonly property bool rootTitleEntry: atRoot && index === 0 && modelData.hasChildren && rowText.toLowerCase() === activeTitle.toLowerCase()
              readonly property bool leadingSeparator: atRoot && modelData.isSeparator && index <= 1
              readonly property bool hiddenRow: rootTitleEntry || leadingSeparator

              visible: !hiddenRow
              width: trayMenuColumn.width
              implicitHeight: hiddenRow ? 0 : (modelData.isSeparator ? Hud.cw : Hud.row)

              Dashes {
                visible: menuRow.modelData.isSeparator
                width: parent.width
                anchors.verticalCenter: parent.verticalCenter
                seed: menuRow.index + 2
              }

              PopupMenuRow {
                id: entryRow
                visible: !menuRow.modelData.isSeparator
                enabled: menuRow.modelData.enabled
                submenu: menuRow.modelData.hasChildren
                readonly property color ink: hovered ? Hud.focusText : menuRow.modelData.enabled ? Hud.text : Hud.dim
                onTriggered: {
                  if (root.menuLevelSettling) return
                  if (menuRow.modelData.hasChildren) {
                    // Reset scroll BEFORE swapping the model: the swap destroys
                    // this delegate synchronously and ids stop resolving after.
                    trayMenuFlick.contentY = 0
                    root.enterSubmenu(menuRow.modelData, menuRow.rowText)
                  } else {
                    menuRow.modelData.triggered()
                    root.close()
                  }
                }

                // The entry in the program's own spelling, with its box and icon.
                Line {
                  visible: menuRow.modelData.buttonType !== QsMenuButtonType.None
                  anchors.verticalCenter: parent.verticalCenter
                  x: Hud.cw * 2
                  text: menuRow.modelData.checkState === Qt.Checked ? "[x]" : "[ ]"
                  color: entryRow.ink
                }

                TrayIcon {
                  visible: String(menuRow.modelData.icon || "") !== ""
                  anchors.verticalCenter: parent.verticalCenter
                  x: Hud.cw * (trayMenuPopup.hasChecks ? 6 : 2)
                  size: Hud.ch
                  color: entryRow.ink
                  icon: menuRow.modelData.icon || ""
                }

                Line {
                  anchors.verticalCenter: parent.verticalCenter
                  x: Hud.cw * (2 + (trayMenuPopup.hasChecks ? 4 : 0) + (trayMenuPopup.hasIcons ? 3 : 0))
                  width: parent.width - x - Hud.cw * 3
                  text: menuRow.rowText
                  color: entryRow.ink
                }
              }
            }
          }
        }
      }
    }
  }

  // Every program's icon in one color, on whole pixels.
  component TrayIcon: MonoIcon {
    required property var icon
    source: root.trayIconSource(icon)
  }

  // The tray section's place in the drawer: the bar parents its widgets here.
  // Empty, it takes no room.
  component SectionArea: Item {
    id: sectionArea
    implicitWidth: childrenRect.width
    implicitHeight: childrenRect.height

    Component.onCompleted: root.sectionHost = sectionArea
    // The bar can tear this area down after the widget itself is gone
    // (a plugin rescan destroys them in its own order), so unregister
    // only while the widget is still there to unregister from.
    Component.onDestruction: if (root && root.sectionHost === sectionArea) root.sectionHost = null
  }

  component TrayItem: Item {
    id: trayItemRoot

    required property var modelData

    visible: modelData.status !== Status.Passive
    implicitWidth: visible ? root.trayItemExtent : 0
    implicitHeight: visible ? root.trayItemExtent : 0

    function displayMenu(mouse) {
      root.openTrayMenu(trayItemRoot.modelData, trayItemRoot, mouse)
    }

    // As the bar's other widgets: a red box while its menu is open, an outline under the pointer.
    readonly property bool menuOpen: root.trayMenuOpen && root.activeTrayAnchor === trayItemRoot

    Rectangle {
      visible: trayItemRoot.menuOpen || mouseArea.containsMouse
      anchors.centerIn: parent
      width: parent.width
      height: Math.min(parent.height, Hud.ch + 8)
      color: trayItemRoot.menuOpen ? Hud.hot : "transparent"
      border.width: trayItemRoot.menuOpen ? 0 : Hud.px
      border.color: Hud.dim
    }

    TrayIcon {
      x: Math.round((parent.width - width) / 2)
      y: Math.round((parent.height - height) / 2)
      size: Hud.ch
      color: trayItemRoot.menuOpen ? Hud.hotText : mouseArea.containsMouse ? Hud.pale : root.foreground
      icon: trayItemRoot.modelData.icon
    }

    MouseArea {
      id: mouseArea
      anchors.fill: parent
      acceptedButtons: Qt.LeftButton | Qt.RightButton | Qt.MiddleButton
      hoverEnabled: true
      cursorShape: Qt.PointingHandCursor
      onEntered: if (root.bar) root.bar.showTooltip(trayItemRoot, root.trayTooltip(modelData))
      onExited: if (root.bar) root.bar.hideTooltip(trayItemRoot)
      onPressed: function(mouse) {
        if (mouse.button === Qt.RightButton) {
          trayItemRoot.displayMenu(mouse)
          mouse.accepted = true
        }
      }
      onClicked: function(mouse) {
        if (mouse.button === Qt.RightButton) {
          mouse.accepted = true
        } else if (mouse.button === Qt.MiddleButton) {
          trayItemRoot.modelData.secondaryActivate()
        } else if (trayItemRoot.modelData.onlyMenu) {
          trayItemRoot.displayMenu(mouse)
        } else {
          trayItemRoot.modelData.activate()
        }
      }
      // A double-click's second click lands here, not in onClicked.
      onDoubleClicked: function(mouse) {
        if (mouse.button === Qt.LeftButton && TrayModel.activatesOnDoubleClick(trayItemRoot.modelData))
          trayItemRoot.modelData.activate()
      }
      onWheel: function(wheel) {
        trayItemRoot.modelData.scroll(wheel.angleDelta.y, false)
      }
    }

    readonly property bool tooltipHovered: visible && opacity > 0 && mouseArea.containsMouse
  }
}
