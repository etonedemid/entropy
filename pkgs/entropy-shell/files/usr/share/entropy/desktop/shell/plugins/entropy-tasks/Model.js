.pragma library
// What the taskbar knows that needs no screen: which desktop entry owns a
// window, which icon it gets, what order apps sit in and which window a click
// brings forward.

// Pins when shell.json names none. An app that is not installed is left out.
var DEFAULT_PINS = ["entropy-settings", "org.kde.dolphin", "brave-origin", "foot",
  "com.anthropic.Claude"]

// Window classes that no desktop entry names, and the entry that owns them.
var ALIASES = {
  "code": "com.microsoft.VSCode",
  "claude": "com.anthropic.Claude",
  "claude-desktop": "com.anthropic.Claude",
  "unity-hub": "unityhub",
  "org.entropy.terminal": "foot",
  "org.entropy.bash": "foot",
  "footclient": "foot",
  "tui.float": "foot"
}

var MINIMIZED = "special:minimized"

function lower(value) { return String(value || "").toLowerCase() }

// An app id. A web app's window is named after its browser (brave-<host>__<path>-<profile>), while its entry always says
// chrome-<host>__: here they are all chrome.
function appName(value) { return lower(value).replace(/^(brave|msedge|vivaldi|opera|chromium)-(?=[^_]*\.[^_]*__)/, "chrome-") }

function baseName(path) {
  var s = String(path || "")
  return s.slice(s.lastIndexOf("/") + 1)
}

// entries: [{ id, name, startupClass, noDisplay, execString, command, runInTerminal }]
function indexEntries(entries) {
  var index = { byId: {}, byClass: {}, byExec: {}, bySegment: {}, steam: {}, web: [], terminal: [] }

  function claim(map, key, entry) {
    if (!key) return
    var held = map[key]
    // A visible entry beats a hidden one; otherwise the first one stays.
    if (!held || (held.noDisplay && !entry.noDisplay)) map[key] = entry
  }

  for (var i = 0; i < (entries || []).length; i++) {
    var entry = entries[i]
    var id = lower(entry.id)
    claim(index.byId, id, entry)
    claim(index.byClass, appName(entry.startupClass), entry)

    var exec = String(entry.execString || "")
    var steam = exec.match(/rungameid\/(\d+)/)
    if (steam) claim(index.steam, steam[1], entry)

    if (appName(entry.startupClass).indexOf("chrome-") === 0) index.web.push(entry)
    if (entry.runInTerminal || exec.indexOf("--app-id=") >= 0) index.terminal.push(entry)

    if (entry.noDisplay) continue
    if (id.indexOf(".") >= 0) claim(index.bySegment, id.slice(id.lastIndexOf(".") + 1), entry)
    var program = lower(baseName((entry.command || [])[0]))
    // Launchers that start many different apps say nothing about a window.
    if (program && !/^(env|sh|bash|flatpak|steam|java|uwsm-app|xdg-open|gtk-launch|python3?|electron\d*|wine|entropy-.*)$/.test(program)
        && !entry.runInTerminal)
      claim(index.byExec, program, entry)
  }
  return index
}

// What FIND says of KEY, found once for as long as HOLDER lives: the bar asks again for every window at every change of the focus.
function once(holder, key, find) {
  if (!holder.known) holder.known = new Map()
  var answer = holder.known.get(key)
  if (answer === undefined) holder.known.set(key, answer = find())
  return answer
}

// The desktop entry that owns windows of this app id, or null.
function matchEntry(appId, index) { return once(index, String(appId || ""), function() { return findEntry(appId, index) }) }

function findEntry(appId, index) {
  var id = appName(appId)
  if (!id) return null
  if (index.byId[id]) return index.byId[id]
  if (index.byClass[id]) return index.byClass[id]

  var alias = ALIASES[id]
  if (alias && index.byId[lower(alias)]) return index.byId[lower(alias)]

  var steam = id.match(/^steam_app_(\d+)$/)
  if (steam) return index.steam[steam[1]] || null

  // Web apps: chrome-<host>__<path>-<profile>, claimed by the entry on that host.
  var end = id.indexOf("__")
  if (id.indexOf("chrome-") === 0 && end > 7) {
    var host = id.slice(0, end + 2)
    for (var i = 0; i < index.web.length; i++)
      if (appName(index.web[i].startupClass).indexOf(host) === 0) return index.web[i]
    return null
  }

  // Terminal apps carry the app id their launcher gave the terminal.
  var flag = "--app-id=" + appId
  for (var j = 0; j < index.terminal.length; j++)
    if (String(index.terminal[j].execString || "").split(/\s+/).indexOf(flag) >= 0) return index.terminal[j]
  if (id.indexOf("org.entropy.") === 0) {
    var command = id.slice("org.entropy.".length)
    for (var k = 0; k < index.terminal.length; k++)
      if (index.terminal[k].runInTerminal && lower(baseName((index.terminal[k].command || [])[0])) === command)
        return index.terminal[k]
    return null
  }

  return index.byExec[id] || index.bySegment[id]
    || (id.indexOf(".") >= 0 ? index.byId[id.slice(id.lastIndexOf(".") + 1)] || null : null)
}

// A name for an app no desktop entry claims.
function plainName(appId, title) {
  var id = String(appId || "")
  // The system's own file chooser says what it is for in its title.
  if (/^steam_app_/.test(id) || /^(java|sun-awt)/i.test(id) || /desktop[.-]portal|\.portal\.desktop\./.test(id)) return String(title || id)
  if (id.indexOf("org.entropy.") === 0) return id.slice("org.entropy.".length)
  if (/^[a-z0-9_-]+(\.[a-z0-9_-]+){2,}$/i.test(id)) return id.slice(id.lastIndexOf(".") + 1)
  return id || String(title || "")
}

// The icon name from the table for any of these ids, or "" for none.
function tableIcon(table, ids) {
  if (!table || !table.apps) return ""
  return once(table, ids.join("\n"), function() { return findIcon(table, ids) })
}

function findIcon(table, ids) {
  for (var i = 0; i < ids.length; i++) {
    var id = appName(ids[i])
    if (id && table.apps.hasOwnProperty(id)) return table.apps[id]
  }
  var prefixes = table.prefixes || {}
  for (var j = 0; j < ids.length; j++) {
    var value = appName(ids[j])
    for (var prefix in prefixes)
      if (value && value.indexOf(prefix) === 0) return prefixes[prefix]
  }
  return ""
}

// windows: [{ key, appId, title, workspace, ... }] in the compositor's order.
// pins: desktop ids. installed(id) says whether a pin has something to start.
// order: the keys as last shown, so a running app keeps its place.
function buildItems(pins, windows, index, order) {
  var items = []
  var byKey = {}

  function add(key, entry, appId, pinned) {
    var item = { key: key, entry: entry, appId: appId, pinned: pinned, windows: [] }
    byKey[key] = item
    items.push(item)
    return item
  }

  for (var i = 0; i < (pins || []).length; i++) {
    var entry = index.byId[lower(pins[i])]
    if (entry && !byKey[entry.id]) add(entry.id, entry, entry.id, true)
  }
  var pinnedCount = items.length

  var running = []
  for (var j = 0; j < (windows || []).length; j++) {
    var w = windows[j]
    var owner = matchEntry(w.appId, index)
    var key = owner ? owner.id : "app:" + lower(w.appId)
    var item = byKey[key]
    if (!item) {
      item = add(key, owner, w.appId, false)
      running.push(item)
    }
    item.windows.push(w)
  }

  var rank = {}
  for (var r = 0; r < (order || []).length; r++) rank[order[r]] = r
  var placed = running.map(function(it, at) { return { item: it, at: rank.hasOwnProperty(it.key) ? rank[it.key] : 100000 + at } })
  placed.sort(function(a, b) { return a.at - b.at })

  return items.slice(0, pinnedCount).concat(placed.map(function(p) { return p.item }))
}

// Window order for cycling: by workspace, special ones last, then as opened.
function cycleOrder(windows) {
  return (windows || []).map(function(w, i) { return { w: w, i: i } }).sort(function(a, b) {
    var x = a.w.workspaceId > 0 ? a.w.workspaceId : 1000
    var y = b.w.workspaceId > 0 ? b.w.workspaceId : 1000
    return x - y || a.i - b.i
  }).map(function(p) { return p.w })
}

// The window a click brings forward, or null when there is nothing to do but
// start the app. step is 1 or -1 when the app already has the focus.
function pickWindow(windows, step, lastUse, workspaceId) {
  var list = cycleOrder(windows)
  if (list.length === 0) return null
  for (var i = 0; i < list.length; i++)
    if (list[i].focused) return list[(i + (step || 1) + list.length) % list.length]

  var best = null
  var score = -1
  for (var j = 0; j < list.length; j++) {
    var used = (lastUse || {})[list[j].key] || 0
    // Without a history, the window on the workspace in front of the person.
    var s = used * 2 + (list[j].workspaceId === workspaceId ? 1 : 0)
    if (s > score) { score = s; best = list[j] }
  }
  return best
}

// The pins with `key` moved to `to`, counted among the pins that are shown.
// Pins that are not shown (not installed) keep their places.
function movePin(pins, shown, key, to) {
  var order = shown.filter(function(id) { return id !== key })
  order.splice(Math.max(0, Math.min(order.length, to)), 0, key)
  var isShown = {}
  for (var i = 0; i < shown.length; i++) isShown[lower(shown[i])] = true
  var next = 0
  return (pins || []).map(function(id) { return isShown[lower(id)] ? order[next++] : id })
}

function withPin(pins, id, pinned) {
  var rest = (pins || []).filter(function(other) { return lower(other) !== lower(id) })
  return pinned ? rest.concat([id]) : rest
}

// The desktop action that opens a new window, if the entry has one.
function newWindowAction(actions) {
  for (var i = 0; i < (actions || []).length; i++) {
    var id = String(actions[i].id || "")
    if (/^(new[-_]?(empty[-_]?)?window)$/i.test(id) || /^new (empty )?window$/i.test(String(actions[i].name || "")))
      return actions[i]
  }
  return null
}

function shorten(text, max) {
  var s = String(text || "").replace(/\s+/g, " ").trim()
  return s.length > max ? s.slice(0, max - 1) + "…" : s
}
