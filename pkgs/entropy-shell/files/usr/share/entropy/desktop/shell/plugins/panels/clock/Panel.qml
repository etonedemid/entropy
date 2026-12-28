import QtQuick
import qs.Commons
import qs.Commons as Commons
import qs.Hud
import qs.Ui
import "Model.js" as Model

// The clock's calendar popup: a month grid with ISO week numbers, built to
// sit beside the weather panel — same hero-over-detail composition, same
// spacing scale, same small-caps labels.
//
// The grid is a read-out rather than a picker: today is the only marked
// day, and the only thing that moves is which month is on screen —
// chevrons, the scroll wheel, and the arrow keys all step it.
//
// BarWidget.qml owns the bar label and hands this panel the button to
// anchor against.
Panel {
  id: root
  moduleName: "entropy.clock"
  ipcTarget: "entropy.clock"
  manageIpc: false

  property var anchorItem: null

  // The bar tracks the widget mounted in its slot — BarWidget.qml — not this
  // nested panel. Everything the bar identifies a panel by has to be that
  // widget: the popout coordinator (and with it the open-panel dot under the
  // pill) compares against `slot.activeItem`, and switchPanelFrom looks the
  // slot up the same way.
  property var hostWidget: null
  readonly property var barIdentity: hostWidget || root

  // ---- Today. The wall clock keeps this honest across midnight so the
  //      highlight rolls over without the panel being reopened.
  property date today: new Date()
  readonly property string todayKey: Model.keyForDate(today)

  // The month on screen. Stepping moves this and nothing else: the grid is
  // a read-out, not a picker, so there is no per-day cursor to keep in sync.
  property int viewYear: today.getFullYear()
  property int viewMonth: today.getMonth()
  // A wheel notch steps one month, and a touchpad adds up its smaller deltas
  // until they make a notch's worth.
  property real wheelAccumulator: 0

  // Local noon, so a first of the month with no midnight (Havana, April 2012)
  // still names its own month; UTC would name the previous one west of Greenwich.
  readonly property date viewDate: new Date(viewYear, viewMonth, 1, 12)
  readonly property bool viewingCurrentMonth: viewYear === today.getFullYear() && viewMonth === today.getMonth()

  // Pinned to today, not to the month being browsed — stepping through the
  // calendar does not change how much of the year is gone.
  readonly property real yearDone: Model.yearProgress(today.getFullYear(), today.getMonth(), today.getDate())
  readonly property int yearDonePercent: Model.yearProgressPercent(today.getFullYear(), today.getMonth(), today.getDate())

  // Memento mori, for anyone who goes looking: double-tapping the year bar
  // asks for a birth year and a life expectancy, and a second bar tracks one
  // against the other. A birth year rather than an age, so it keeps counting
  // on its own. Without one the bar stays hidden.
  readonly property int birthYear: Model.parseBirthYear(setting("birthYear", 0), today.getFullYear())
  readonly property int age: Model.ageFromBirthYear(birthYear, today.getFullYear())
  readonly property int lifeExpectancy: Model.parseLifeExpectancy(setting("lifeExpectancy", 0))
  readonly property real lifeDone: Model.lifeProgress(age, lifeExpectancy)
  readonly property int lifeDonePercent: Model.lifeProgressPercent(age, lifeExpectancy)
  property bool editingLife: false

  // Unset falls through to the locale's own first day, so a fresh install
  // starts out matching the rest of the desktop rather than a hardcoded
  // convention. Clicking the grid's "W" heading writes the choice back to
  // shell.json.
  readonly property int weekStart: Model.normalizedWeekStart(setting("weekStartDay", null), labelLocale.firstDayOfWeek)
  // Names and the default week start follow the Entropy language rather than
  // the system locale, which only catches up at the next login.
  readonly property var labelLocale: Qt.locale(Commons.I18n.formatLocale)
  // Qt's MMMM is the genitive form ("октября"), right beside a day but not
  // in a month heading, so the title takes the standalone name ("октябрь")
  // and lets each language order it against the year.
  readonly property string monthYearLabel: Commons.I18n.t("clock.monthYear")
    .arg(labelLocale.standaloneMonthName(viewMonth, Locale.LongFormat))
    .arg(viewDate.toLocaleDateString(labelLocale, "yyyy"))
  readonly property string nextWeekStartLabel: labelLocale.dayName(Model.toggledWeekStart(weekStart), Locale.LongFormat)
  readonly property var weekdays: Model.weekdayOrder(weekStart)
  readonly property var weeks: Model.monthGrid(viewYear, viewMonth, weekStart, todayKey)


  // Guarded so the widget renders before the bar is injected (the bar-widget
  // contract instantiates it bare).
  readonly property color contentForeground: bar ? bar.foreground : Commons.Color.foreground
  readonly property string contentFontFamily: bar ? bar.fontFamily : Style.font.family

  readonly property int cellWidth: Style.space(52)
  readonly property int cellHeight: Style.space(34)
  readonly property int cellSpacing: Style.space(2)
  readonly property int weekColumnWidth: Style.space(32)
  readonly property int gutterWidth: Style.space(14)

  function open() {
    refresh()
    root.controller.show()
  }

  function close() {
    // Dismissing the panel mid-edit would otherwise leave the inputs up,
    // waiting behind a closed popup for the next time it opens.
    if (root.editingLife) root.cancelEditingLife()
    root.controller.hide()
  }

  function toggle() {
    if (root.opened) root.close()
    else root.open()
  }

  function switchPanel(direction) {
    if (root.bar && typeof root.bar.switchPanelFrom === "function")
      return root.bar.switchPanelFrom(root.barIdentity, direction)
    return false
  }

  function refresh() {
    root.today = new Date()
    root.goToToday()
  }

  // The same catch-up for the calendar's own clock, which is how today moves
  // after a sleep that crossed midnight. Its onDateChanged keeps a browsed
  // month, where refresh() would send it back to today.
  function resync() {
    clock.resync()
  }

  function goToToday() {
    root.viewYear = today.getFullYear()
    root.viewMonth = today.getMonth()
  }

  function moveMonth(delta) {
    var next = Model.stepMonth(viewYear, viewMonth, delta)
    root.viewYear = next.year
    root.viewMonth = next.month
  }

  function moveYear(delta) {
    moveMonth(delta * 12)
  }

  // Applied locally first so the panel redraws on the click itself; the
  // shell.json write comes back through the bar as the same value. With no
  // writable entry (the widget is not in the layout) it stays a session-only
  // preference rather than doing nothing. The host widget builds its own
  // entry when the label format is cycled, so it has to be kept in step or
  // it would write this key straight back out from a stale copy.
  function persistSettings(values) {
    var entry = { id: root.moduleName }
    for (var existing in root.settings) if (existing !== "id") entry[existing] = root.settings[existing]
    for (var key in values) entry[key] = values[key]

    root.settings = entry
    if (root.hostWidget && "settings" in root.hostWidget) root.hostWidget.settings = entry
    if (root.bar && root.bar.shell && typeof root.bar.shell.updateEntryInline === "function")
      root.bar.shell.updateEntryInline(root.moduleName, entry)
  }

  function setWeekStart(day) {
    var next = Model.normalizedWeekStart(day, root.weekStart)
    if (next === root.weekStart) return
    persistSettings({ weekStartDay: Model.weekStartSettingName(next) })
  }

  function startEditingLife() {
    root.editingLife = true
    Qt.callLater(function() {
      var content = panel.loadedContent
      if (!content) return
      var bornField = content.bornField
      var expectancyField = content.expectancyField
      bornField.text = root.birthYear > 0 ? String(root.birthYear) : ""
      expectancyField.text = String(root.lifeExpectancy)
      bornField.selectAll()
      bornField.forceActiveFocus()
    })
  }

  function cancelEditingLife() {
    root.editingLife = false
    Qt.callLater(function() { if (panel.loadedContent) panel.loadedContent.forceActiveFocus() })
  }

  // Shared by both fields: Tab hops to the other one, Enter commits the pair,
  // Escape drops the lot.
  function handleLifeKey(event, other) {
    if (event.key === Qt.Key_Escape) {
      root.cancelEditingLife()
      event.accepted = true
    } else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
      root.commitLife()
      event.accepted = true
    } else if (event.key === Qt.Key_Tab || event.key === Qt.Key_Backtab) {
      other.selectAll()
      other.forceActiveFocus()
      event.accepted = true
    }
  }

  // Double-tapping the life bar puts it away again. The expectancy stays in
  // the config so setting a birth year again brings your own number back
  // rather than the default.
  function clearLife() {
    if (root.birthYear <= 0) return
    persistSettings({ birthYear: 0 })
  }

  function commitLife() {
    var content = panel.loadedContent
    if (!content) return
    var bornField = content.bornField
    var expectancyField = content.expectancyField
    var born = Model.parseBirthYear(bornField.text, today.getFullYear())
    var span = Model.parseLifeExpectancy(expectancyField.text)
    if (born !== root.birthYear || span !== root.lifeExpectancy)
      persistSettings({ birthYear: born, lifeExpectancy: span })
    cancelEditingLife()
  }

  function toggleWeekStart() {
    setWeekStart(Model.toggledWeekStart(root.weekStart))
  }

  // English short day names, matching the rest of the interface.
  function weekdayLabel(weekday) {
    return String(labelLocale.dayName(weekday, Locale.ShortFormat)).toUpperCase()
  }

  WallClock {
    id: clock
    onDateChanged: {
      if (Model.keyForDate(clock.date) === String(root.todayKey)) return
      var followToday = root.viewingCurrentMonth
      root.today = clock.date
      if (followToday) root.goToToday()
    }
  }

  KeyboardPanel {
    id: panel
    anchorItem: root.anchorItem
    owner: root.barIdentity
    bar: root.bar
    open: root.opened
    // Anchor under the widget rather than the middle of the bar, so the
    // popup follows wherever the widget is placed.
    centerOnBar: false
    focusTarget: panel.loadedContent
    contentWidth: panel.fittedContentWidth(Hud.cw * 41 + panel.padding * 2)
    contentHeight: panel.fittedContentHeight(panel.loadedContentHeight)

    content: PanelKeyCatcher {
      id: keyCatcher
      property alias bornField: bornField
      property alias expectancyField: expectancyField
      implicitHeight: calendarColumn.implicitHeight
      anchors.fill: parent
      blocked: root.editingLife
      onMoveRequested: function(dx, dy) {
        if (dx !== 0) root.moveMonth(dx)
        if (dy !== 0) root.moveYear(dy)
      }
      onActivateRequested: root.goToToday()
      onCloseRequested: root.close()
      onTabRequested: function(direction) { root.switchPanel(direction) }
      onTextKey: function(t) {
        if (t === "[") root.moveMonth(-1)
        else if (t === "]") root.moveMonth(1)
        else if (t === "{") root.moveYear(-1)
        else if (t === "}") root.moveYear(1)
        else if (t === "t" || t === "T") root.goToToday()
        else if (t === "w" || t === "W") root.toggleWeekStart()
      }

      // The letter grid: week numbers, a gap, seven days of four cells.
      readonly property int dayWidth: Hud.cw * 5

      Flickable {
        id: calendarScroll
        anchors.fill: parent
        contentWidth: calendarColumn.width
        contentHeight: calendarColumn.implicitHeight
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        interactive: contentHeight > height || contentWidth > width

        Column {
          id: calendarColumn
          // Never narrower than the grid: a small screen scrolls rather than
          // losing the last days off the edge.
          width: Math.max(calendarScroll.width, gridColumn.width)
          spacing: Hud.cw

          // ---- The month on screen as the title, today under it. Once the view
          //      has stepped away, a click on either line is the way back.
          Item {
            width: parent.width
            height: heading.height

            Column {
              id: heading
              spacing: Hud.cw / 2
              TitleBox { text: root.monthYearLabel }
              Line {
                label: true
                text: root.today.toLocaleDateString(root.labelLocale, "dddd") + ", "
                  + root.today.toLocaleDateString(root.labelLocale, Commons.I18n.t("clock.dayMonthFormat"))
                color: heroMouse.containsMouse ? Hud.text : Hud.pale
              }
            }

            MouseArea {
              id: heroMouse
              anchors.fill: heading
              enabled: !root.viewingCurrentMonth
              hoverEnabled: enabled
              cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
              onClicked: root.goToToday()

              PanelToolTip {
                visible: heroMouse.containsMouse
                text: Commons.I18n.t("clock.backToToday")
              }
            }

            Row {
              anchors.right: parent.right
              spacing: Hud.cw
              // Previous points back along the reading direction.
              PanelActionButton {
                iconText: Commons.I18n.rightToLeft ? ">" : "<"
                tooltipText: Commons.I18n.t("clock.previousMonth")
                onClicked: root.moveMonth(-1)
              }
              PanelActionButton {
                iconText: Commons.I18n.rightToLeft ? "<" : ">"
                tooltipText: Commons.I18n.t("clock.nextMonth")
                onClicked: root.moveMonth(1)
              }
            }
          }

          // ---- Month grid. Always six rows, so the popup is exactly as tall
          //      in February as it is in August.
          Item {
            width: parent.width
            height: gridColumn.height

            WheelHandler {
              onWheel: function(event) {
                var wheel = Util.wheelSteps(root.wheelAccumulator, event.angleDelta.y)
                root.wheelAccumulator = wheel.remainder
                if (wheel.steps !== 0) root.moveMonth(-wheel.steps)
              }
            }

            Column {
              id: gridColumn
              anchors.horizontalCenter: parent.horizontalCenter

              Row {
                // The week-number heading doubles as the week-start switch.
                Line {
                  width: Hud.cw * 4
                  height: Hud.row
                  verticalAlignment: Text.AlignVCenter
                  label: true
                  text: Commons.I18n.t("clock.weekShort")
                  color: weekStartMouse.containsMouse ? Hud.pale : Hud.dim
                  font.underline: weekStartMouse.containsMouse

                  MouseArea {
                    id: weekStartMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: root.toggleWeekStart()
                  }

                  PanelToolTip {
                    visible: weekStartMouse.containsMouse
                    text: Commons.I18n.t("clock.startWeeksOn").arg(root.nextWeekStartLabel)
                  }
                }

                Repeater {
                  model: root.weekdays

                  Line {
                    required property var modelData
                    width: keyCatcher.dayWidth
                    height: Hud.row
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                    label: true
                    text: root.weekdayLabel(modelData)
                  }
                }
              }

              Repeater {
                model: root.weeks

                Row {
                  required property var modelData

                  Line {
                    width: Hud.cw * 4
                    height: Hud.row
                    verticalAlignment: Text.AlignVCenter
                    text: Commons.I18n.formatNumber(modelData.week)
                    color: Hud.dim
                  }

                  Repeater {
                    model: modelData.days

                    Item {
                      required property var modelData
                      width: keyCatcher.dayWidth
                      height: Hud.row

                      // Today is the one pale box.
                      Rectangle {
                        visible: parent.modelData.today
                        anchors.centerIn: parent
                        width: Hud.cw * 4
                        height: Hud.ch + 4
                        color: Hud.focus
                      }
                      Line {
                        anchors.centerIn: parent
                        text: Commons.I18n.formatNumber(parent.modelData.day)
                        color: parent.modelData.today ? Hud.focusText
                          : !parent.modelData.inMonth ? Hud.faint
                          : parent.modelData.weekend ? Hud.text : Hud.pale
                      }
                    }
                  }
                }
              }
            }
          }

          PanelSeparator {}

          // ---- The year gone, and for whoever double-clicks it, a life.
          Item {
            width: parent.width
            height: Hud.row

            TapHandler {
              enabled: !root.editingLife
              onDoubleTapped: root.startEditingLife()
            }

            Row {
              visible: root.editingLife
              anchors.verticalCenter: parent.verticalCenter
              spacing: Hud.cw

              Line {
                anchors.verticalCenter: parent.verticalCenter
                label: true
                text: Commons.I18n.t("clock.born")
                color: Hud.dim
              }

              TextField {
                id: bornField
                width: Hud.cw * 10
                anchors.verticalCenter: parent.verticalCenter
                placeholderText: Commons.I18n.t("clock.year")
                inputMethodHints: Qt.ImhDigitsOnly

                Keys.onPressed: function(event) { root.handleLifeKey(event, expectancyField) }
              }

              Line {
                anchors.verticalCenter: parent.verticalCenter
                leftPadding: Hud.cw
                label: true
                text: Commons.I18n.t("clock.liveTo")
                color: Hud.dim
              }

              TextField {
                id: expectancyField
                width: Hud.cw * 8
                anchors.verticalCenter: parent.verticalCenter
                placeholderText: "90"
                inputMethodHints: Qt.ImhDigitsOnly

                Keys.onPressed: function(event) { root.handleLifeKey(event, bornField) }
              }
            }

            Row {
              visible: !root.editingLife
              anchors.horizontalCenter: parent.horizontalCenter
              anchors.verticalCenter: parent.verticalCenter
              spacing: Hud.cw
              Line { text: Commons.I18n.formatNumber(root.today.getFullYear()); color: Hud.dim }
              Meter { value: root.yearDone; cells: 22 }
              Line { width: Hud.cw * 4; horizontalAlignment: Text.AlignRight; text: Commons.I18n.formatNumber(root.yearDonePercent) + "%"; color: Hud.pale }
            }
          }

          Item {
            visible: root.birthYear > 0
            width: parent.width
            height: visible ? Hud.row : 0

            Row {
              anchors.horizontalCenter: parent.horizontalCenter
              anchors.verticalCenter: parent.verticalCenter
              spacing: Hud.cw
              Line { width: Hud.cw * 4; label: true; text: Commons.I18n.t("clock.life"); color: Hud.dim }
              Meter { value: root.lifeDone; cells: 22 }
              Line { width: Hud.cw * 4; horizontalAlignment: Text.AlignRight; text: Commons.I18n.formatNumber(root.lifeDonePercent) + "%"; color: Hud.pale }
            }

            TapHandler {
              onDoubleTapped: root.clearLife()
            }

            MouseArea {
              id: lifeMouse
              anchors.fill: parent
              hoverEnabled: true
              acceptedButtons: Qt.NoButton

              PanelToolTip {
                visible: lifeMouse.containsMouse
                text: "Memento Mori"
              }
            }
          }

          Flow {
            width: parent.width
            spacing: Hud.cw * 2
            KeyCap { key: "t"; visible: !root.viewingCurrentMonth; does: Commons.I18n.t("clock.backToToday"); onClicked: root.goToToday() }
            KeyCap { key: "w"; visible: !root.editingLife; does: Commons.I18n.t("clock.startWeeksOn").arg(root.nextWeekStartLabel); onClicked: root.toggleWeekStart() }
            KeyCap { key: "esc"; does: Commons.I18n.t("common.cancel"); visible: root.editingLife; onClicked: root.cancelEditingLife() }
            KeyCap { key: "esc"; does: Commons.I18n.t("panels.close"); visible: !root.editingLife; onClicked: root.close() }
          }
        }
      }
    }
  }
}
