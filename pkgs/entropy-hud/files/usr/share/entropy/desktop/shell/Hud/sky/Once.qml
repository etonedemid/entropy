import QtQuick
import Entropy.Pictures

// How a wallpaper's numbers come to the graphics card without a copy that stays behind, and whether there is such a card. Without
// the module this part does not load, and they come as any picture does.
QtObject {
  readonly property string way: "image://once"
  readonly property bool software: Card.software
}
