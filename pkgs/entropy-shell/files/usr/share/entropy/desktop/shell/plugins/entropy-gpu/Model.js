.pragma library

// Reading the warden's gpu.json (SPEC.md, "GPU state").

var KINDS = { model: 0, game: 1, app: 2, desktop: 3 }
var NAMES = { qwen: "Qwen", comfyui: "ComfyUI", ollama: "Ollama", lmstudio: "LM Studio", "llama-swap": "llama-swap" }
var ICONS = { qwen: "qwen", ollama: "ollama", lmstudio: "lmstudio", comfyui: "nodes", "llama-swap": "server",
              "llama-server": "server", vllm: "server", blender: "blender", brave: "brave", discord: "discord",
              unity: "unity", godot: "godotengine", "obs-studio": "obsstudio", obs: "obsstudio", steam: "steam",
              "vs-code": "vscode", "visual-studio-code": "vscode", krita: "krita", gimp: "gimp", mpv: "mpv",
              firefox: "firefoxbrowser", chromium: "googlechrome", aseprite: "aseprite", spotify: "spotify" }
var HEAVY = 1024   // MiB: from here a holder is worth a meter in the bar

function clean(value, max) {
  return typeof value === "string" ? value.replace(/[\x00-\x1f\x7f]+/g, " ").trim().slice(0, max || 60) : ""
}

function amount(value) {
  var n = Number(value)
  return isFinite(n) && n > 0 ? n : 0
}

// An id goes back to `entropy gpu free` as an argument, so it must not read as an option.
function id(value) {
  var text = clean(value, 80)
  return text.charAt(0) === "-" ? "" : text
}

function empty() {
  return { present: false, name: "", used: 0, total: 0, util: 0, temp: 0, watts: 0, limit: 0,
           holders: [], parked: [], gameRunning: false, gameLabel: "" }
}

// An empty text is a missing file: no card. Null is a file that can't be read
// as state, so the caller keeps what it had.
function parse(raw) {
  if (!String(raw || "").trim()) return empty()
  var data
  try { data = JSON.parse(raw) } catch (e) { return null }
  if (!data || typeof data !== "object") return null
  var total = amount(data.total)
  if (data.present !== true || !total) return empty()

  var holders = []
  var list = Array.isArray(data.holders) ? data.holders.slice(0, 32) : []
  for (var i = 0; i < list.length; i++) {
    var h = list[i]
    if (!h || !id(h.id)) continue
    holders.push({ id: id(h.id), label: clean(h.label) || id(h.id), kind: KINDS[h.kind] === undefined ? "app" : h.kind,
                   mib: amount(h.mib), freeable: h.freeable === true })
  }
  // A fixed order, so rows don't trade places while memory moves.
  holders.sort(function(a, b) {
    return KINDS[a.kind] - KINDS[b.kind] || a.label.localeCompare(b.label) || a.id.localeCompare(b.id)
  })

  var game = data.game || {}
  return {
    present: true,
    name: clean(data.name) || "GPU",
    used: Math.min(amount(data.used), total),
    total: total,
    util: Math.round(amount(data.util)),
    temp: Math.round(amount(data.temp)),
    watts: Math.round(amount(data.watts)),
    limit: Math.round(amount(data.limit)),
    holders: holders,
    parked: (Array.isArray(data.parked) ? data.parked.slice(0, 8) : []).map(id).filter(Boolean),
    gameRunning: game.running === true,
    gameLabel: clean(game.label)
  }
}

function heavy(state) {
  return state.gameRunning || level(state) === "hot"
    || state.holders.some(function(h) { return h.kind !== "desktop" && h.mib >= HEAVY })
}

// "hot" above 95%, "held" while a game or model has memory, else "idle".
function level(state) {
  if (state.total && state.used / state.total > 0.95) return "hot"
  if (state.gameRunning) return "held"
  return state.holders.some(function(h) { return (h.kind === "model" || h.kind === "game") && h.mib > 0 }) ? "held" : "idle"
}

// What the parked models held, from the warden's parked.json: what bringing them back takes again.
function parkedMib(raw, parked) {
  var data = null
  try { data = JSON.parse(raw) } catch (e) {}
  var sum = 0
  for (var i = 0; data && i < parked.length; i++) sum += data[parked[i]] ? amount(data[parked[i]].mib) : 0
  return sum
}

function icon(holder) {
  var key = holder.id.replace(/^(app|game):/, "")
  if (ICONS[key]) return ICONS[key]
  if (holder.kind === "game") return key.indexOf("steam-") === 0 ? "steam" : "gamepad"
  return holder.kind === "model" ? "spark" : "window"
}

function parkedName(key) {
  return NAMES[key] || key.charAt(0).toUpperCase() + key.slice(1)
}

// The answer of `entropy gpu free|restore --json`, or null.
function outcome(raw) {
  try {
    var data = JSON.parse(raw)
    return data && Array.isArray(data.results) ? data : null
  } catch (e) { return null }
}
