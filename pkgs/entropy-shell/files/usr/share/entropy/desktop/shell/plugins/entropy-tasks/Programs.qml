import QtQuick
import Quickshell
import qs.Commons
import "Model.js" as Model

// Whose window it is: the desktop entry behind an app id, its name and its icon. The taskbar and Alt + Tab share it.
QtObject {
  id: root

  readonly property var index: Model.indexEntries(DesktopEntries.applications.values)

  function entryOf(appId) { return Model.matchEntry(appId, index) }

  function nameOf(entry, appId, title) { return entry ? String(entry.name) : Model.plainName(appId, title) }

  // The line icon for an app, or its own icon to be turned to one color.
  function iconOf(entry, appId) {
    var name = Model.tableIcon(AppIcons.table, [entry ? entry.id : "", appId, entry ? entry.startupClass : ""])
    if (name) return AppIcons.file(name)
    var icon = entry && entry.icon ? String(entry.icon) : String(appId)
    var path = icon.charAt(0) === "/" ? Util.fileUrl(icon)
      : Quickshell.iconPath(icon, true) || Quickshell.iconPath(icon.toLowerCase(), true)
    return path || AppIcons.file("window")
  }
}
