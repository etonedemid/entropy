.pragma library

// Which programs a typed query finds, best first. The names, generic names, comments and keywords are matched by
// the shell's search; this adds the command, the pinned ones first, and a query typed in the wrong layout.

var LATIN = "qwertyuiop[]asdfghjkl;'zxcvbnm,.`"
var CYRILLIC = "йцукенгшщзхъфывапролджэячсмитьбюё"

function swap(text, from, to) {
  var out = ""
  for (var i = 0; i < text.length; i++) {
    var at = from.indexOf(text.charAt(i))
    out += at < 0 ? text.charAt(i) : to.charAt(at)
  }
  return out
}

function toLatin(text) { return swap(text.toLowerCase(), CYRILLIC, LATIN) }
function toCyrillic(text) { return swap(text.toLowerCase(), LATIN, CYRILLIC) }

// The program an entry runs, without its folder: "brave" for /usr/bin/brave, and past env and VAR=value.
function program(entry) {
  var words = entry && entry.command ? entry.command : []
  for (var i = 0; i < words.length; i++) {
    var word = String(words[i])
    if (word.indexOf("=") > 0 && word.indexOf("/") !== 0) continue
    var name = word.slice(word.lastIndexOf("/") + 1)
    if (name !== "env" && name !== "sh" && name !== "bash" && word.charAt(0) !== "-") return name.toLowerCase()
  }
  return ""
}

// `find(q)` is the shell's search: rows of { entry, score }. `all` is every program, `pinned` a set of ids.
function rank(query, find, all, pinned) {
  var typed = String(query || "").trim().toLowerCase()
  var found = {}, order = []

  function add(entry, score) {
    var id = String(entry.id)
    if (pinned[id]) score += 100
    if (!found[id]) { found[id] = { entry: entry, score: score }; order.push(id) }
    else if (score > found[id].score) found[id].score = score
  }

  function search(q, penalty) {
    var rows = find(q)
    for (var i = 0; i < rows.length; i++) add(rows[i].entry, rows[i].score - penalty)
    if (q.length < 2) return
    for (var j = 0; j < all.length; j++) {
      var name = program(all[j])
      var at = name.indexOf(q)
      if (at === 0) add(all[j], 9000 - name.length - penalty)
      else if (at > 0) add(all[j], 5500 - name.length - penalty)
    }
  }

  search(typed, 0)
  var latin = toLatin(typed)
  if (latin !== typed) search(latin, 100000)
  else if (!order.length) search(toCyrillic(typed), 100000)

  return order.map(function(id) { return found[id] }).sort(function(a, b) {
    if (a.score !== b.score) return b.score - a.score
    return String(a.entry.name).localeCompare(String(b.entry.name))
  }).map(function(row) { return row.entry })
}

// The desktop's own pages: [id, icon, the words a person might type for it, in both languages].
var PAGES = [
  ["settings", "settings", "settings preferences options настройки параметры"],
  ["displays", "window", "displays monitor screen resolution scale refresh экран монитор разрешение масштаб"],
  ["sound", "mixer", "sound audio volume speakers microphone звук громкость динамики микрофон"],
  ["network", "network", "network internet wifi wi-fi ethernet dns vpn сеть интернет вайфай"],
  ["bluetooth", "bluetooth", "bluetooth headphones pair блютуз наушники"],
  ["appearance", "palette", "appearance look theme wallpaper background font icons оформление тема обои фон шрифт значки"],
  ["keyboard", "keyboard", "keyboard layout language input клавиатура раскладка язык"],
  ["defaults", "apps", "default programs browser editor terminal приложения по умолчанию браузер"],
  ["region", "globe", "region time timezone language formats время часовой пояс язык регион"],
  ["keys", "key", "keys shortcuts hotkeys bindings клавиши сочетания"],
  ["update", "update", "update upgrade обновить обновление"]
]

// The pages a query finds: a word of theirs, or their shown name, starts with it. `name(id)` is the shown one.
function pages(query, name) {
  var typed = String(query || "").trim().toLowerCase()
  if (typed.length < 2) return []
  var tries = [typed, toLatin(typed), toCyrillic(typed)]
  return PAGES.filter(function(page) {
    var text = " " + page[2] + " " + String(name(page[0])).toLowerCase()
    // Only what was typed finds by any word; the other layout needs three letters, or it finds by accident.
    return tries.some(function(q, i) { return (i === 0 || q.length > 2) && text.indexOf(" " + q) >= 0 })
  })
}

// The letter a program is filed under.
function letter(name) {
  var c = String(name || "").trim().charAt(0).toUpperCase()
  return c.toLowerCase() === c ? "#" : c
}
