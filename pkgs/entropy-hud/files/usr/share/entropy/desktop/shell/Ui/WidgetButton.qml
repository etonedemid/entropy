import QtQuick
import qs.Commons
import qs.Commons as Commons
import qs.Hud

Item {
  id: root

  property var bar: null
  property string text: ""
  property string fontFamily: bar ? bar.fontFamily : Style.font.family
  property real fontSize: Style.font.body
  property color foreground: bar ? bar.barForeground : Commons.Color.foreground
  property color activeColor: bar ? bar.urgent : Commons.Color.urgent
  property bool active: false
  property real horizontalMargin: 8.5
  property real verticalPadding: 6
  property real fixedWidth: -1
  property real fixedHeight: -1
  property real textRotation: 0
  property bool keepSpace: false
  property bool dimmed: false
  // Black on pale: this has the focus. Black on red: its panel is open. A pale outline: the pointer is on it. A widget that
  // draws its own content uses `ink` for it.
  property bool reverses: pressable
  property bool boxed: false            // has the focus, like the workspace on screen
  property bool alarm: false            // red, as an open panel's: something needs a look
  // So does a widget while its panel is open; of a widget with several buttons, only the one the panel belongs to.
  readonly property bool panelOpen: {
    var owner = bar ? bar.activePopout : null
    if (!owner) return false
    if ("openPanelIndicatorItem" in owner && owner.openPanelIndicatorItem) owner = owner.openPanelIndicatorItem
    for (var p = root; p; p = p.parent) if (p === owner) return true
    return false
  }
  readonly property bool pointed: reverses && tooltipHovered
  readonly property bool reversed: hasVisualContent && (boxed || panelOpen || alarm)
  readonly property bool redBox: panelOpen || alarm
  readonly property color ink: !reversed ? (pointed ? Hud.pale : active && useActiveColor ? activeColor : foreground) : (redBox ? Hud.hotText : Hud.focusText)
  property bool concealed: false
  property bool interactive: true
  property bool pressable: true
  property bool useActiveColor: true
  property bool maintainIndicatorReveal: false
  property bool labelVisible: true
  // Off for icon-font labels, whose figure metrics say nothing about the glyph.
  property bool centerFigures: true
  property bool hasVisualContent: text !== ""
  property var revealHost: bar
  property string tooltipText: ""
  property var registeredBar: null
  // Set by the bar while its own press handler, laid over the widget for
  // dragging, holds this button down; mouseArea never sees that press.
  property int heldButtons: Qt.NoButton
  // The mouse buttons the mark gives under; none for a label that is read
  // rather than pressed, like the clock.
  property int pressFeedbackButtons: Qt.LeftButton | Qt.RightButton | Qt.MiddleButton

  signal pressed(int button)
  signal wheelMoved(int delta)

  function triggerPress(button) {
    if (root.bar) root.bar.hideTooltip(root)
    root.pressed(button)
  }

  function hideOwnTooltip() {
    if (root.bar) root.bar.hideTooltip(root)
  }

  function syncClickRegistration() {
    if (registeredBar && registeredBar.unregisterClickTarget) registeredBar.unregisterClickTarget(root)
    registeredBar = root.bar
    if (registeredBar && registeredBar.registerClickTarget) registeredBar.registerClickTarget(root)
  }

  onBarChanged: syncClickRegistration()
  onVisibleChanged: if (!visible) hideOwnTooltip()
  onInteractiveChanged: if (!interactive) hideOwnTooltip()
  onConcealedChanged: if (concealed) hideOwnTooltip()
  Component.onCompleted: syncClickRegistration()
  Component.onDestruction: {
    if (root.maintainIndicatorReveal && root.revealHost && root.revealHost.setIndicatorItemHovered)
      root.revealHost.setIndicatorItemHovered(false, root)
    if (registeredBar && registeredBar.unregisterClickTarget) registeredBar.unregisterClickTarget(root)
  }

  readonly property bool vertical: bar ? bar.vertical : false
  readonly property int barSize: bar ? bar.barSize : Style.bar.sizeHorizontal
  readonly property real scaledHorizontalMargin: Math.round(Style.spaceReal(horizontalMargin))
  readonly property real scaledVerticalPadding: Math.round(Style.spaceReal(verticalPadding))
  readonly property bool tooltipHovered: visible && interactive && !concealed && mouseArea.containsMouse
  // Width of the painted label, for bar chrome that wants to line up with the
  // text rather than with the slot it sits in. Zero on icon-only buttons.
  readonly property real labelWidth: label.visible ? label.implicitWidth : 0
  readonly property bool iconLabel: labelVisible && isIconGlyph(text)
  readonly property real iconPaintedWidth: iconLabel && iconLoader.item ? iconLoader.item.paintedWidth : 0
  readonly property real iconPaintedHeight: iconLabel && iconLoader.item ? iconLoader.item.paintedHeight : 0
  readonly property real iconCenterErrorX: iconLabel && iconLoader.item
    ? iconLoader.x + iconLoader.item.paintedCenterX - width / 2 : 0
  readonly property real iconCenterErrorY: iconLabel && iconLoader.item
    ? iconLoader.y + iconLoader.item.paintedCenterY - height / 2 : 0

  function isIconGlyph(value) {
    var text = String(value || "")
    if (!text) return false
    var code = text.codePointAt(0)
    if (text.length !== (code > 0xffff ? 2 : 1)) return false
    return (code >= 0xe000 && code <= 0xf8ff)
      || (code >= 0xf0000 && code <= 0xffffd)
      || (code >= 0x100000 && code <= 0x10fffd)
      || (code >= 0x2190 && code <= 0x2bff)
  }

  visible: hasVisualContent || keepSpace
  opacity: !hasVisualContent || concealed ? 0 : (dimmed ? 0.45 : 1)
  implicitWidth: fixedWidth > 0 ? fixedWidth
    : (vertical ? barSize : (iconLabel ? Style.bar.iconSlot : Math.max(12, label.implicitWidth + scaledHorizontalMargin * 2)))
  implicitHeight: fixedHeight > 0 ? fixedHeight
    : (vertical ? (iconLabel ? Style.bar.iconSlot : Math.max(12, label.implicitHeight + scaledVerticalPadding * 2)) : barSize)

  // Held down, the mark gives a little, so a click is felt as well as seen.
  // Only the label and glyph shrink, never the button, so the hit area and
  // the bar's layout hold still. A bar glyph is small, so it gives more than
  // a panel button's 0.97, or nothing would show.
  property real pressScale: 1

  Rectangle {
    visible: root.reversed || root.pointed && root.hasVisualContent
    anchors.centerIn: parent
    width: parent.width
    height: Math.min(parent.height, Hud.ch + 8)
    color: !root.reversed ? "transparent" : root.redBox ? Hud.hot : Hud.focus
    border.width: root.reversed ? 0 : Hud.px
    border.color: Hud.dim
  }

  Text {
    id: label
    textFormat: Text.PlainText
    visible: root.labelVisible && !root.iconLabel
    anchors.centerIn: parent
    // Centering the line box puts the figures above the bar's middle, since
    // the box keeps room for descenders. Center the figure height instead, so
    // labels line up with the icons beside them.
    anchors.verticalCenterOffset: !root.centerFigures || root.vertical || root.text.indexOf("\n") !== -1
      ? 0
      : Math.round((labelMetrics.descent - labelMetrics.ascent + labelMetrics.tightBoundingRect("0").height) / 2)
    text: root.text
    // Only the label's own turn to and from its active color is faded here.
    // The bar fades its foreground itself, and a second fade on top of that
    // one chases it, leaving the clock and workspace numbers trailing behind
    // the icons, which take the bar's color as it comes.
    color: root.ink
    font.family: root.fontFamily
    font.pixelSize: root.fontSize
    renderType: Text.NativeRendering
    rotation: root.textRotation
    scale: root.pressScale
    horizontalAlignment: Text.AlignHCenter
    verticalAlignment: Text.AlignVCenter

  }

  FontMetrics {
    id: labelMetrics
    font: label.font
  }

  Loader {
    id: iconLoader
    active: root.iconLabel
    width: Style.bar.iconCanvas
    height: Style.bar.iconCanvas
    x: Math.round((root.width - width) / 2)
    y: Math.round((root.height - height) / 2)
    scale: root.pressScale
    sourceComponent: Component {
      OpticalGlyph {
        text: root.text
        fontFamily: root.fontFamily
        fontSize: root.fontSize
        paintedSize: Style.bar.iconSize
        color: root.ink
        rotation: root.textRotation
      }
    }
  }

  MouseArea {
    id: mouseArea
    anchors.fill: parent
    acceptedButtons: Qt.LeftButton | Qt.RightButton | Qt.MiddleButton
    enabled: root.interactive
    hoverEnabled: true
    cursorShape: root.pressable ? Qt.PointingHandCursor : Qt.ArrowCursor
    onEntered: {
      if (root.bar) {
        root.bar.showTooltip(root, root.tooltipText)
      }
      if (root.maintainIndicatorReveal && root.revealHost && root.revealHost.setIndicatorItemHovered)
        root.revealHost.setIndicatorItemHovered(true, root)
    }
    onExited: {
      if (root.bar) {
        root.bar.hideTooltip(root)
      }
      if (root.maintainIndicatorReveal && root.revealHost && root.revealHost.setIndicatorItemHovered)
        root.revealHost.setIndicatorItemHovered(false, root)
    }
    onClicked: function(mouse) { if (root.pressable) root.triggerPress(mouse.button) }
    onWheel: function(wheel) { root.wheelMoved(wheel.angleDelta.y) }
  }
}
