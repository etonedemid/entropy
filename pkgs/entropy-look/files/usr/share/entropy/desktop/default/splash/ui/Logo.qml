import QtQuick
import QtQuick.Shapes

// The Entropy wordmark, drawn by art/logo.py on the 81x19 grid of the one it replaces: 810x190, a 10px square each.
// The letters take `color`; the squares that have come loose are darker. The start-up cover, the login screen and the
// boot splash draw it at any width with height = width * 19 / 81.
Item {
  id: logo

  property color color

  width: 810
  height: 190

  readonly property string wordmarkPath: "M0 3H6V5H2V8H5V10H2V14H6V16H0ZM8 3H10V4H11V6H12V9H13V3H15V16H13V13H12V11H11V8H10V16H8ZM17 3H23V5H21V16H19V5H17ZM25 3H32V10H30V12H31V14H32V16H30V14H29V12H28V10H27V16H25ZM35 3H40V4H41V15H40V16H35V15H34V4H35ZM43 3H50V10H45V16H43ZM52 3H54V6H55V7H57V6H58V3H60V7H59V8H58V9H57V13H56V14H57V16H56V15H55V9H54V8H53V7H52ZM63 3H68V4H69V11H68V12H69V15H67V9H68V8H67V5H64V14H66V15H67V16H63V15H62V4H63ZM71 3H76V4H75V5H73V8H74V9H75V10H71ZM77 3H78V5H76V4H77ZM27 5V8H30V5ZM36 5V14H39V5ZM45 5V8H48V5ZM75 8H77V9H78V13H77V12H76V11H77V10H76V9H75ZM75 10H76V11H75ZM76 13H77V14H76ZM71 14H73V15H72V16H71ZM74 14H76V15H77V16H73V15H74ZM77 14H78V15H77Z"
  readonly property string loosePath: "M78 0H79V1H78ZM68 1H69V2H68ZM74 1H75V2H74ZM70 2H71V3H70ZM78 3H79V4H78ZM80 4H81V5H80ZM77 5H78V6H77ZM79 7H80V8H79ZM70 8H71V9H70ZM80 9H81V10H80ZM79 11H80V12H79ZM70 13H71V14H70ZM80 13H81V14H80ZM79 15H80V16H79ZM62 16H63V17H62ZM75 16H76V17H75ZM58 17H59V18H58ZM66 17H67V18H66ZM72 17H73V18H72ZM79 17H80V18H79Z"

  Repeater {
    model: [
      { path: logo.wordmarkPath, color: logo.color },
      { path: logo.loosePath, color: Qt.tint(logo.color, "#73000000") }
    ]

    Shape {
      required property var modelData

      width: logo.width
      height: logo.height

      ShapePath {
        fillColor: modelData.color
        strokeColor: "transparent"
        fillRule: ShapePath.OddEvenFill
        scale: Qt.size(logo.width / 81, logo.height / 19)

        PathSvg {
          path: modelData.path
        }
      }
    }
  }
}
