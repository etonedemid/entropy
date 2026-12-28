.pragma library
// Where each icon stands. A cell is "column,row"; a person's own places are kept, everything else fills up from the top left.

// Files may be called "constructor" or "__proto__", so names are never looked up in a plain object.
function map(from) { return Object.assign(Object.create(null), from || {}) }

function key(c, r) { return c + "," + r }

function cell(text) {
  var m = /^(\d+),(\d+)$/.exec(String(text || ""))
  return m ? { c: Number(m[1]), r: Number(m[2]) } : null
}

// name -> { c, r } for as many as there is room for, in the order given.
function place(names, saved, cols, rows) {
  var at = map(), taken = map(), rest = []
  names.forEach(function(name) {
    var want = cell(saved[name])
    if (want && want.c < cols && want.r < rows && !taken[key(want.c, want.r)]) {
      at[name] = want
      taken[key(want.c, want.r)] = true
    } else rest.push(name)
  })
  var i = 0
  rest.forEach(function(name) {
    while (i < cols * rows && taken[key(Math.floor(i / rows), i % rows)]) i++
    if (i >= cols * rows) return
    at[name] = { c: Math.floor(i / rows), r: i % rows }
    taken[key(at[name].c, at[name].r)] = true
  })
  return at
}

// The saved places with some new ones in them. Who is away and had such a cell has lost it.
function give(saved, cells, isHere) {
  var next = map(saved), given = map()
  for (var name in cells) if (name !== "") given[key(cells[name].c, cells[name].r)] = true
  for (var other in next) if (given[next[other]] && !cells[other] && !isHere(other)) delete next[other]
  for (name in cells) if (name !== "") next[name] = key(cells[name].c, cells[name].r)
  return next
}

// The free cell nearest to one that may be taken.
function nearest(want, taken, cols, rows) {
  var best = null, far = Infinity
  for (var c = 0; c < cols; c++) for (var r = 0; r < rows; r++) {
    if (taken[key(c, r)]) continue
    var d = (c - want.c) * (c - want.c) + (r - want.r) * (r - want.r)
    if (d < far) { far = d; best = { c: c, r: r } }
  }
  return best
}

// Moves some icons together, by columns and rows. Whoever stands in the way goes to the nearest free cell.
function move(at, names, dc, dr, cols, rows) {
  var next = map(), taken = map(), name
  names = names.filter(function(n) { return at[n] })
  names.forEach(function(n) {
    dc = Math.max(-at[n].c, Math.min(cols - 1 - at[n].c, dc))
    dr = Math.max(-at[n].r, Math.min(rows - 1 - at[n].r, dr))
  })
  names.forEach(function(n) {
    next[n] = { c: at[n].c + dc, r: at[n].r + dr }
    taken[key(next[n].c, next[n].r)] = true
  })
  var displaced = []
  for (name in at) {
    if (next[name]) continue
    if (taken[key(at[name].c, at[name].r)]) { displaced.push(name); continue }
    next[name] = at[name]
    taken[key(at[name].c, at[name].r)] = true
  }
  displaced.forEach(function(n) {
    var free = nearest(at[n], taken, cols, rows)
    if (!free) return
    next[n] = free
    taken[key(free.c, free.r)] = true
  })
  return next
}

// The icon an arrow key goes to: the closest one on that side, straight ahead before to the side.
function neighbor(at, from, dc, dr) {
  if (!at[from]) return null
  var best = null, far = Infinity
  for (var name in at) {
    if (name === from) continue
    var c = at[name].c - at[from].c, r = at[name].r - at[from].r
    var ahead = c * dc + r * dr, aside = Math.abs(c * dr) + Math.abs(r * dc)
    if (ahead <= 0) continue
    var d = ahead + aside * 3
    if (d < far) { far = d; best = name }
  }
  return best
}

// Where the arrow keys start: the top left.
function first(at) {
  var best = null
  for (var name in at)
    if (best === null || at[name].c < at[best].c || at[name].c === at[best].c && at[name].r < at[best].r) best = name
  return best
}
