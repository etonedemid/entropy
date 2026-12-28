pragma Singleton
import QtQuick
import Quickshell
import Quickshell.Io

// Which drawing stands for which program: our table and drawings, and the owner's in ~/.config/entropy/icons, which has the same
// shape (apps.json, apps/NAME.png) and comes first.
Singleton {
  id: root

  readonly property string ours: "/usr/share/entropy/icons"
  readonly property string own: (Quickshell.env("XDG_CONFIG_HOME") || Quickshell.env("HOME") + "/.config") + "/entropy/icons"

  // { apps, prefixes }, null when neither is there. A name of the owner's begins with "own/".
  readonly property var table: {
    var all = read(oursFile), mine = read(ownFile)
    if (!mine) return all
    all = all || {}
    return { apps: joined(all.apps, mine.apps), prefixes: joined(all.prefixes, mine.prefixes) }
  }

  function file(name) {
    name = String(name)
    return "file://" + (name.indexOf("own/") === 0 ? own + "/apps/" + name.slice(4) : ours + "/apps/" + name) + ".png"
  }

  function read(from) {
    try { return JSON.parse(from.text()) } catch (e) { return null }
  }

  function joined(all, mine) {
    var out = {}
    for (var id in mine || {}) if (/^[a-z0-9._-]+$/i.test(mine[id])) out[id] = "own/" + mine[id]
    for (id in all || {}) if (!out.hasOwnProperty(id)) out[id] = all[id]
    return out
  }

  FileView { id: oursFile; path: root.ours + "/apps.json"; blockLoading: true; printErrors: false }
  FileView { id: ownFile; path: root.own + "/apps.json"; blockLoading: true; printErrors: false }
}
