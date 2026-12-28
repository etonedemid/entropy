pragma Singleton
import QtQuick
import qs.Commons as Commons

// The look of the start-up log, as the numbers and colors every surface shares: one letter size on one grid, black
// scraps of terminal, red text, and a pale box behind whatever has the focus. docs/look.md says how to use them.
QtObject {
  id: root

  // The grid. A letter cell is cw by ch; a line one can click is `row` high; `px` is the stroke of a letter.
  readonly property int ch: Commons.Style.font.body
  readonly property int cw: Math.round(ch / 2)
  readonly property int row: ch + 8
  readonly property int px: Math.max(1, Math.round(ch / 10))
  readonly property int pad: cw
  readonly property string family: Commons.Style.font.family

  // [hud] in the theme's shell.toml. Without it the shape stays and the colors come from the theme's palette.
  function pick(key, fallback) {
    var v = Commons.Color.pick("hud." + key, "")
    return v === "" ? fallback : Commons.Color.flatColor(v, fallback)
  }
  readonly property color box: pick("box", Qt.darker(Commons.Color.background, 1.6))
  readonly property color text: pick("text", Commons.Color.popups.text)
  readonly property color pale: pick("pale", Commons.Color.foreground)
  readonly property color dim: pick("dim", Commons.Util.mix(text, box, 0.4))
  readonly property color faint: pick("faint", Commons.Util.mix(text, box, 0.65))
  readonly property color well: pick("well", Commons.Util.mix(box, text, 0.07))
  readonly property color focus: pick("focus", pale)
  readonly property color focusText: pick("focus-text", box)
  readonly property color hot: pick("hot", Commons.Color.accent)
  readonly property color hotText: pick("hot-text", box)
  readonly property color bad: pick("bad", Commons.Color.urgent)
  readonly property color mark: pick("mark", hot)          // signs in a list of commands

  // Off with Hyprland's animations. Slips are rare and short on purpose; `calm` in shell.toml keeps only the opening one.
  readonly property bool still: Commons.Style.reduceMotion
  readonly property bool calm: still || Commons.Color.pick("hud.calm", "false") === "true"

  function clamp(v) { v = Number(v); return isFinite(v) ? Math.max(0, Math.min(1, v)) : 0 }
  // How many of `cells` are full. Something is never drawn as nothing, nor nearly all as all.
  function filled(v, cells) {
    v = clamp(v)
    var n = Math.round(v * cells)
    return v > 0 && n === 0 ? 1 : (v < 1 && n === cells ? cells - 1 : n)
  }
  function repeat(s, n) { return n > 0 ? String(s).repeat(n) : "" }
  // "[######----]" as one string, where one color is enough.
  function meter(v, cells) { var n = filled(v, cells); return "[" + repeat("#", n) + repeat("-", cells - n) + "]" }

  // The same broken pattern every time for the same seed.
  function chance(i, seed) { var h = Math.imul((i + 1) ^ (seed * 7919), 2654435761) >>> 0; h ^= h >>> 15; return ((Math.imul(h, 2246822519) >>> 0) % 1000) / 1000 }
}
