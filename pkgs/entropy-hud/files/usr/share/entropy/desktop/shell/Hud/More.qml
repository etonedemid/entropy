import QtQuick
import qs.Commons as Commons

// "+3": how many rows of a list are still below, in place of a scrollbar.
Line {
  property Flickable list: null
  property int rowHeight: Hud.row     // of one row, where rows are two lines
  readonly property int below: list ? Math.ceil((list.originY + list.contentHeight - list.height - list.contentY) / rowHeight - 0.25) : 0
  text: below > 0 ? "+" + below : ""
  color: Hud.dim
}
