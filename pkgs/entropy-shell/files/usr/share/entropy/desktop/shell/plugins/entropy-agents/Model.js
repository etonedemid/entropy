.pragma library

// Reading the warden's agents.json.

var RANK = { waiting: 0, working: 1, idle: 2 }
var TOOLS = { claude: "Claude Code", codex: "Codex", hermes: "Hermes", opencode: "opencode", pi: "Pi", qwen: "Qwen" }

function clean(value, max) {
  return typeof value === "string" ? value.replace(/[\x00-\x1f\x7f]+/g, " ").trim().slice(0, max || 60) : ""
}

// An empty text is a missing file: nothing runs. Null is a file that can't be
// read as state, so the caller keeps what it had. Waiting comes first, the one
// that has waited longest ahead; the rest keep the order they started in.
function parse(raw) {
  if (!String(raw || "").trim()) return []
  var data
  try { data = JSON.parse(raw) } catch (e) { return null }
  if (!data || !Array.isArray(data.sessions)) return null

  var sessions = []
  var list = data.sessions.slice(0, 64)
  for (var i = 0; i < list.length; i++) {
    var s = list[i]
    if (!s || !clean(s.id, 80)) continue
    var tool = clean(s.tool, 24)
    var cwd = clean(s.cwd, 240)
    sessions.push({
      id: clean(s.id, 80),
      tool: TOOLS[tool] || tool || "?",
      project: clean(s.project) || cwd.replace(/\/+$/, "").split("/").pop() || "?",
      cwd: cwd,
      state: RANK[s.state] === undefined ? "idle" : s.state,
      since: Number(s.since) > 0 ? Number(s.since) : 0,
      pid: Number(s.pid) > 1 ? Math.floor(Number(s.pid)) : 0
    })
  }
  sessions.sort(function(a, b) {
    return RANK[a.state] - RANK[b.state]
      || (a.state === "waiting" ? a.since - b.since : a.pid - b.pid)
      || a.id.localeCompare(b.id)
  })
  return sessions
}

function waiting(sessions) {
  return sessions.filter(function(s) { return s.state === "waiting" }).length
}

// How long ago `since` was, as a unit and a whole count of it.
function age(since, now) {
  var seconds = since ? Math.max(0, now - since) : 0
  if (seconds < 60) return { unit: "moment", count: 0 }
  if (seconds < 3600) return { unit: "min", count: Math.floor(seconds / 60) }
  if (seconds < 86400) return { unit: "hour", count: Math.floor(seconds / 3600) }
  return { unit: "day", count: Math.floor(seconds / 86400) }
}
