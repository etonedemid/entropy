import QtQuick
import qs.Hud

// Caps Lock and the keyboard layout, beside the field. Loaded by itself, so that nothing in here can keep the dialog from asking.
Row {
  property string capsLock: "caps lock"
  function look() { Keyboard.read() }
  spacing: Hud.cw
  TitleBox { visible: Keyboard.caps; text: parent.capsLock }
  Line { visible: Keyboard.layouts > 1 && Keyboard.first; text: Keyboard.layout; color: Hud.dim }
  TitleBox { visible: Keyboard.layouts > 1 && !Keyboard.first; text: Keyboard.layout }
}
