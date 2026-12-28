.pragma library

// The list of keys: every key has the name printed on it, two keys for one thing share a row, and so do keys that count: super+1..0.

var KEYS = { minus: "-", equal: "=", comma: ",", period: ".", slash: "/", bracketleft: "[", bracketright: "]", mouse_down: "wheel down",
  mouse_up: "wheel up", "left mouse button": "left button", "right mouse button": "right button", print: "prtsc", super_l: "",
  xf86audiolowervolume: "volume down", xf86audioraisevolume: "volume up", xf86audiomute: "mute", xf86audiomicmute: "mic mute",
  xf86audionext: "next", xf86audioprev: "previous", xf86audioplay: "play", xf86audiopause: "pause", xf86display: "display",
  xf86eject: "eject", xf86kbdbrightnessdown: "keyboard dimmer", xf86kbdbrightnessup: "keyboard brighter", xf86kbdlightonoff: "keyboard light",
  xf86monbrightnessdown: "dimmer", xf86monbrightnessup: "brighter", xf86poweroff: "power", xf86touchpadoff: "touchpad off",
  xf86touchpadon: "touchpad on", xf86touchpadtoggle: "touchpad" }

var WORDS = { "universal copy": "copy", "universal paste": "paste", "universal cut": "cut", "clipboard manager": "clipboard", "emojis": "emoji",
  "lock system": "lock", "theme menu": "theme", "capture menu": "capture", "power menu": "leave", "screenrecording": "record the screen",
  "screenrecording with no audio": "record the screen without sound", "extract text (ocr) from screenshot": "text from the screen",
  "toggle window floating/tiling": "float or tile the window", "toggle window split": "turn the split", "file manager (cwd)": "file manager in this folder",
  "pop window out (float & pin)": "keep window on top", "transcode": "convert files", "toggle menu": "switches", "entropy menu": "menu", "system menu": "leave", "hardware menu": "devices",
  "background switcher": "wallpaper", "keybindings": "keys", "herdr keybindings": "herdr keys", "tmux keybindings": "tmux keys", "color picker": "color from the screen",
  "set reminder": "remind me", "share": "send", "audio": "sound",
  "monitor scaling up": "larger scale", "monitor scaling down": "smaller scale", "toggle locking on idle": "lock when idle, or not" }

function chord(text) {
  return text.split(" / ").map(function(one) {
    var at = one.lastIndexOf(" + ")
    var held = at < 0 ? [] : one.slice(0, at).toLowerCase().split(/[ +]+/)
    var key = (at < 0 ? one : one.slice(at + 3)).trim().toLowerCase()
    key = key in KEYS ? KEYS[key] : key.replace(/_/g, " ")
    return held.concat(key ? [key] : []).join("+")
  }).join("  ")
}

function keys(parsed) {
  var column = 36
  var rows = []
  var same = ({})
  parsed.entries.forEach(function(entry) {
    var cut = entry.label.indexOf(" → ")
    if (cut < 0) return
    var row = { chord: chord(entry.label.slice(0, cut).trim()), does: entry.label.slice(cut + 3).trim().toLowerCase(),
      dispatcher: entry.dispatcher, arg: entry.arg }
    row.does = WORDS[row.does] || row.does
    var counted = /[+\d]\d$/.test(row.chord) && /\d$/.test(row.does)
    var id = counted ? row.chord.replace(/\d$/, "") + row.does.replace(/ ?\d+$/, "") : row.does
    var first = same[id]
    if (first && counted) {
      first.digits.push(row.chord.slice(-1))
    } else if (first && first.chord.length + row.chord.length + 4 <= column) {
      first.chord += "  " + row.chord
    } else {
      if (counted) {
        row.digits = [row.chord.slice(-1)]
        row.does = row.does.replace(/ ?\d+$/, "")
      }
      same[id] = row
      rows.push(row)
    }
  })
  rows.forEach(function(row) {
    if (!row.digits || row.digits.length < 2) return
    row.digits.sort(function(a, b) { return (Number(a) || 10) - (Number(b) || 10) })
    row.chord = row.chord.slice(0, -1) + row.digits[0] + ".." + row.digits[row.digits.length - 1]
  })
  return {
    entries: rows,
    options: rows.map(function(row) { return row.chord + " ".repeat(Math.max(2, column - row.chord.length)) + row.does })
  }
}
