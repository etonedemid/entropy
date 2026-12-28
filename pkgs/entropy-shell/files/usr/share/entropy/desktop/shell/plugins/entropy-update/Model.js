.pragma library

// The updater's file ($XDG_RUNTIME_DIR/entropy/update.json) as the window and the bar's mark need it. All of it comes from
// outside: a field that is missing or of another kind has its empty value, and no text keeps a control character.

var STATES = ["none", "looking", "ready", "asking", "running", "done", "failed", "stopped"]
var STEPS = ["look", "mark", "keys", "download", "install", "images", "finish", "aur"]
var GROUPS = ["entropy", "restart", "login", "program"]
// What a step is of the whole, by the time it takes on a usual day.
var WEIGHT = { look: 2, mark: 1, keys: 2, download: 46, install: 32, images: 7, finish: 8, aur: 12 }

function empty() {
  return { state: "none", checked: 0, started: 0, ended: 0, packages: [], bytes: 0, aur: [], others: [], steps: [], tail: [],
           log: "", stoppable: false, unreached: false, checkpoint: "", error: null, after: null, key: "" }
}

function isObject(v) { return !!v && typeof v === "object" && !Array.isArray(v) }
function list(v, most) { return Array.isArray(v) ? v.slice(0, most) : [] }
function number(v) { return typeof v === "number" && isFinite(v) && v > 0 ? v : 0 }

// Control characters, marks that turn the direction of a line, and what has no width go out; a line stays one line.
function clean(v, most, indented) {
  if (typeof v !== "string") return ""
  var s = v.slice(0, 4 * (most || 200)).replace(/\x1b\[[0-9;?]*[ -\/]*[@-~]/g, "").replace(/[\x00-\x1f\x7f-\x9f\u2028\u2029]+/g, " ")
    .replace(/[\u00ad\u061c\u200b-\u200f\u202a-\u202e\u2060-\u206f\ufeff\ufff9-\ufffc]/g, "")
  return (indented ? s.replace(/\s+$/, "") : s.trim()).slice(0, most || 200)
}
function names(v, most, indented) { return list(v, most).map(function(x) { return clean(x, 200, indented) }).filter(function(x) { return x !== "" }) }

// The packages change only when somebody looks: while an update runs they stay the same objects, and with them the lists drawn from them.
function parse(text, last) {
  var raw
  try { raw = JSON.parse(String(text || "")) } catch (e) { return null }
  if (!isObject(raw) || STATES.indexOf(raw.state) < 0) return null
  var out = empty()
  out.state = raw.state
  out.checked = number(raw.checked); out.started = number(raw.started); out.ended = number(raw.ended)
  var packages = list(raw.packages, 5000), aur = list(raw.aur, 500)
  out.key = [packages.length, aur.length, number(raw.bytes), out.checked, JSON.stringify(packages[0] || 0), JSON.stringify(packages[packages.length - 1] || 0)].join("\n")
  if (last && last.key === out.key) { out.packages = last.packages; out.aur = last.aur; out.bytes = last.bytes }
  else {
    out.packages = packages.filter(isObject).map(function(p) {
      return { name: clean(p.name), from: clean(p.from), to: clean(p.to), repository: clean(p.repository, 60), bytes: number(p.bytes),
               group: GROUPS.indexOf(p.group) < 0 ? "program" : p.group }
    }).filter(function(p) { return p.name !== "" })
    out.aur = aur.filter(isObject).map(function(p) { return { name: clean(p.name), from: clean(p.from), to: clean(p.to), repository: "aur", bytes: 0, group: "aur" } })
      .filter(function(p) { return p.name !== "" })
    out.bytes = out.packages.reduce(function(sum, p) { return sum + p.bytes }, 0)
  }
  // Left alone, because the AUR has another program of that name.
  out.others = list(raw.others, 200).map(function(x) { return clean(isObject(x) ? x.name : x, 80) }).filter(function(x) { return x !== "" })
  out.steps = list(raw.steps, 40).filter(function(s) { return isObject(s) && STEPS.indexOf(s.id) >= 0 }).map(function(s) {
    var of = number(s.of)
    return { id: s.id, state: ["busy", "ok", "failed", "skipped"].indexOf(s.state) < 0 ? "waiting" : s.state, at: Math.min(number(s.at), of), of: of,
             unit: s.unit === "bytes" || s.unit === "packages" ? s.unit : "", now: clean(s.now) }
  })
  out.tail = names(raw.tail, 60, true).slice(-12)
  out.log = typeof raw.log === "string" && /^\/[^\x00-\x1f]{1,400}$/.test(raw.log) ? raw.log : ""
  out.stoppable = raw.stoppable === true
  out.unreached = raw.unreached === true
  out.checkpoint = typeof raw.checkpoint === "string" && /^system:[0-9]{1,9}$/.test(raw.checkpoint) ? raw.checkpoint : ""
  // The title says "stopped" already.
  if (isObject(raw.error)) out.error = { text: clean(raw.error.text, 600).replace(/^stopped[.,:] +(.)/i, function(m, c) { return c.toLowerCase() }), hint: clean(raw.error.hint, 600), step: STEPS.indexOf(raw.error.step) < 0 ? "" : raw.error.step }
  if (isObject(raw.after)) out.after = {
    restart: names(raw.after.restart, 200), login: names(raw.after.login, 200), settings: names(raw.after.settings, 200),
    trouble: list(raw.after.trouble, 40).filter(function(t) { return isObject(t) && typeof t.id === "string" && t.id !== "" && t.id[0] !== "-" && clean(t.id) === t.id })
      .map(function(t) { return { id: t.id, text: clean(t.text, 600) || t.id, command: clean(t.command, 400) } })
  }
  return out
}

function busy(u) { return u.state === "running" || u.state === "asking" }
function over(u) { return u.state === "done" || u.state === "failed" || u.state === "stopped" }
// Why `entropy` could not: its first line, without the marks.
function why(text) { return clean(String(text || "").trim().split("\n")[0], 300).replace(/^(\[[A-Z ]+\]|[\u2500-\u25ff]|\s)+/, "") }
// The last update was cut off while it installed, or did not come to its start-up images: "start" finishes it though nothing is new.
function owed(u) { return !busy(u) && !over(u) && !!u.error && (u.error.step === "install" || u.error.step === "images") }
// What an update left to do: "restart", "login", "trouble" or "".
function due(u) { return u.state !== "done" || !u.after ? "" : u.after.restart.length ? "restart" : u.after.login.length ? "login" : u.after.trouble.length ? "trouble" : "" }
function count(u) { return u.packages.length + u.aur.length }

function step(u, id) {
  for (var i = 0; i < u.steps.length; i++) if (u.steps[i].id === id) return u.steps[i]
  return null
}
function working(u) {
  for (var i = 0; i < u.steps.length; i++) if (u.steps[i].state === "busy") return u.steps[i]
  return null
}

// Only what did not finish is tried again; the rest is long done.
function part(u) { return busy(u) && u.steps.length > 0 && u.steps.length < 3 }

// How much of an update is behind it, 0 to 1.
function share(u) {
  if (u.state === "done") return 1
  if (part(u)) return 0.95
  var all = 0, done = 0
  u.steps.forEach(function(s) {
    var w = s.state === "skipped" || (s.id === "aur" && !u.aur.length && s.state === "waiting") ? 0 : WEIGHT[s.id]
    all += w
    if (s.state === "ok") done += w
    else if ((s.state === "busy" || s.state === "failed") && s.of > 0) done += w * s.at / s.of * 0.98
  })
  return all > 0 ? Math.min(0.99, done / all) : 0
}

// The bytes of a list up to and with each package, as shares of all.
function sums(packages) {
  var all = packages.reduce(function(sum, p) { return sum + p.bytes }, 0) || 1, sum = 0
  return packages.map(function(p) { sum += p.bytes; return sum / all })
}

// How far a package has come: 0 it waits, 1 it is downloaded, 2 it is installed.
function progress(u) {
  function part(id) { var s = step(u, id); return !s ? 0 : s.state === "ok" ? 1 : s.of > 0 && s.state !== "waiting" ? s.at / s.of : 0 }
  var done = u.state === "done"
  return { download: done ? 1 : part("download"), install: done ? 1 : part("install"), aur: done ? 1 : part("aur") }
}

// A long line of the log goes on in the next one, from a space where there is one.
function fold(lines, cells) {
  var out = []
  lines.forEach(function(line) {
    while (line.length > cells) {
      var at = line.lastIndexOf(" ", cells)
      if (at < cells / 2) at = cells
      out.push(line.slice(0, at)); line = line.slice(at).replace(/^ /, "")
    }
    out.push(line)
  })
  return out
}

// How many letters a name, the version now and the version then get in a row of `cells`: names come first, and versions share
// what they leave. Two letters stand between columns, and the size takes 7 with the one after it.
function columns(u, cells) {
  var need = [1, 1, 1]
  u.packages.concat(u.aur).forEach(function(p) { need = [Math.max(need[0], p.name.length), Math.max(need[1], p.from.length), Math.max(need[2], p.to.length)] })
  var room = cells - 2 - 6 - 7, name = Math.min(need[0], Math.max(Math.floor(room / 2), room - need[1] - need[2]))
  var to = Math.min(need[2], Math.max(Math.ceil((room - name) / 2), room - name - need[1])), from = Math.min(need[1], room - name - to)
  return { name: room - from - to, from: from, to: to }
}

// A step of pacman's that failed is not tried again: only its log says more.
var LOG = "/var/log/entropy-update.log"
function logged(t) { return t.id === "log" }

// What did not finish, by a name of ours when the updater has none, and why, when it says so after a colon.
var KNOWN = ["migrations", "unused", "services", "mise", "aur", "finish"]
function failing(t, strings) {
  var at = t.text.indexOf(": "), head = at > 0 ? t.text.slice(0, at) : t.text, rest = head.replace(/ did not finish$/, "")
  return { head: rest !== head && KNOWN.indexOf(t.id) >= 0 ? strings.t("trouble." + t.id) : rest, why: at > 0 ? t.text.slice(at + 2).replace(/^error: +/i, "").replace(/([^.])\.$/, "$1") : "" }
}
function named(t, strings) { return failing(t, strings).head }

// Lines of `cells` letters, `most` of them.
function lines(text, cells, most) {
  var all = text === "" ? [] : fold([text], cells)
  return all.length > most ? all.slice(0, most - 1).concat([all[most - 1].slice(0, cells - 2).replace(/ \S*$/, "") + " …"]) : all
}

// A row for each: its name, its command where that fits beside it, and "try again". Below: why, and a command that is longer, up to a line.
function troubled(all, cells, strings) {
  var out = [], names = all.map(function(t) { return failing(t, strings) }), room = cells - 15
  var column = 4 + names.reduce(function(n, x) { return x.head.length <= room / 2 ? Math.max(n, x.head.length) : n }, 0)
  all.forEach(function(t, i) {
    var name = lines(names[i].head, room, 3), beside = name.length === 1 && name[0].length + 4 <= column && t.command.length <= room + 2 - column
    out.push({ kind: "trouble", of: t, text: name[0], command: beside ? t.command : "", column: column })
    name.slice(1).forEach(function(line) { out.push({ kind: "why", text: line, name: true }) })
    lines(names[i].why, cells - 3, 4).forEach(function(line) { out.push({ kind: "why", text: line }) })
    if (!beside && !logged(t) && t.command !== "" && t.command.length <= cells - 3) out.push({ kind: "why", text: t.command, command: true })
  })
  return out
}

// Names in lines of `cells` letters, `most` of them.
function wrap(words, cells, most) {
  var out = [], line = ""
  for (var i = 0; i < words.length; i++) {
    var next = words[i] + (i < words.length - 1 ? "," : "")
    if (line !== "" && line.length + 1 + next.length > cells) {
      if (out.length === most - 1) return out.concat([line + " …"])
      out.push(line); line = next
    } else line = line === "" ? next : line + " " + next
  }
  return line === "" ? out : out.concat([line])
}

// The rows of the list. `at` counts packages through both lists.
function rows(u, cells, strings) {
  var out = []
  function section(head, count, add) {
    if (!count) return
    if (out.length) out.push({ kind: "gap" })
    out.push({ kind: "head", head: head, count: count })
    add()
  }
  if (u.state === "done") {
    var a = u.after
    if (!a) return out
    section("trouble", a.trouble.length, function() { out = out.concat(troubled(a.trouble, cells, strings)) })
    // A restart is a new login too.
    ;[a.restart.length ? "restart" : "login"].forEach(function(id) {
      section(id, a[id].length, function() { wrap(a[id], cells - 2, 3).forEach(function(line) { out.push({ kind: "words", text: line }) }) })
    })
    section("settings", a.settings.length, function() { a.settings.forEach(function(path) { out.push({ kind: "words", text: path }) }) })
    return out
  }
  GROUPS.forEach(function(group) {
    var own = []
    u.packages.forEach(function(p, i) { if (p.group === group) own.push({ kind: "package", of: p, at: i }) })
    section(group, own.length, function() { own.forEach(function(row) { out.push(row) }) })
  })
  section("aur", u.aur.length, function() { u.aur.forEach(function(p, i) { out.push({ kind: "package", of: p, at: u.packages.length + i }) }) })
  return out
}
// The row a line belongs to: what is said below a name is part of it.
function owner(all, i) { while (i > 0 && all[i] && all[i].kind === "why") i--; return i }
function pickable(row) { return !!row && (row.kind === "package" || row.kind === "trouble") }

// One pass, so that a text put in cannot name the next place.
function fill(text, values) { return String(text).replace(/%([1-9])/g, function(m, n) { return values[n - 1] === undefined ? m : String(values[n - 1]) }) }
