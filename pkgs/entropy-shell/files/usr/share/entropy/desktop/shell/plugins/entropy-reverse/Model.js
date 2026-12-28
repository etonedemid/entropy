.pragma library

// Reading what `entropy reverse` prints with --json.

var KINDS = ["agent", "update", "manual", "undo", "timeline"]
var SHOWN = 1000   // changed files listed; the total is always said

function clean(value, max) {
  return typeof value === "string" ? value.replace(/[\x00-\x1f\x7f]+/g, " ").trim().slice(0, max || 200) : ""
}

function json(text) {
  try {
    var data = JSON.parse(text)
    return data && typeof data === "object" ? data : null
  } catch (e) { return null }
}

// `list --json`, newest first, or null when it isn't one.
function list(text) {
  var data = json(text)
  if (!data || !Array.isArray(data.checkpoints)) return null
  var points = []
  for (var i = 0; i < data.checkpoints.length && points.length < 2000; i++) {
    var p = data.checkpoints[i]
    var id = p ? clean(p.id, 40) : ""
    if (!id || id.charAt(0) === "-" || !(Number(p.time) > 0)) continue
    var path = typeof p.path === "string" && p.path.charAt(0) === "/" ? p.path : ""
    points.push({ id: id, system: p.scope === "system", time: Number(p.time),
                  kind: KINDS.indexOf(p.kind) < 0 ? "manual" : p.kind,
                  reason: clean(p.reason), path: path, pinned: p.pinned === true })
  }
  points.sort(function(a, b) { return b.time - a.time })
  var limits = data.limits || {}
  return { points: points, used: Number(data.used_gib) || 0, homeLimit: Number(limits.home_gib) || 0,
           systemCount: Number(limits.system_count) || 0 }
}

// Midnight at the start of the local day `time` falls on, in ms.
function day(time) {
  var d = new Date(time * 1000)
  return new Date(d.getFullYear(), d.getMonth(), d.getDate()).getTime()
}

// The timeline as rows: a heading wherever the day changes, then its checkpoints.
function rows(points) {
  var out = [], last = 0
  for (var i = 0; i < points.length; i++) {
    var d = day(points[i].time)
    if (d !== last) { out.push({ day: d, point: null, at: -1 }); last = d }
    out.push({ day: d, point: points[i], at: i })
  }
  return out
}

// `changes --json`: {files:[{path,kind}], total, truncated}, or one list per
// kind with counts. Null when it is neither.
function changes(text) {
  var data = json(text)
  if (!data) return null
  var files = [], total = 0
  if (Array.isArray(data.files)) {
    files = data.files.filter(function(f) { return f && typeof f.path === "string" })
      .map(function(f) { return { path: f.path, kind: f.kind } })
    total = Number(data.total) || files.length
  } else if (Array.isArray(data.changed)) {
    var kinds = ["changed", "added", "deleted"]
    for (var k = 0; k < kinds.length; k++) {
      var names = Array.isArray(data[kinds[k]]) ? data[kinds[k]] : []
      for (var i = 0; i < names.length; i++) files.push({ path: String(names[i]), kind: kinds[k] })
      total += data.counts ? Number(data.counts[kinds[k]]) || 0 : names.length
    }
  } else return null
  // What went and what appeared matter most, so they are listed first.
  var rank = { deleted: 0, added: 1 }
  var order = function(f) { return rank[f.kind] === undefined ? 2 : rank[f.kind] }
  files.sort(function(a, b) { return order(a) - order(b) || (a.path < b.path ? -1 : a.path > b.path ? 1 : 0) })
  return { files: files.slice(0, SHOWN), total: total, partial: data.complete === false }
}
