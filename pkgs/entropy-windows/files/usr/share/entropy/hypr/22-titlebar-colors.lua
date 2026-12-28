-- Title bars in the colors of a theme that says nothing about them: mixed from its palette the way the panels do it (qs.Hud).
-- The entropy theme has its own in themes/entropy/hyprland.lua, and so can any other.
if not hl.plugin.entropy_windows then return end
local theme = os.getenv("HOME") .. "/.local/state/entropy/current/theme/"

local function read(name)
  local file = io.open(theme .. name)
  if not file then return "" end
  local text = file:read("a")
  file:close()
  return text
end
if read("hyprland.lua"):find("entropy_windows", 1, true) then return end

local palette, group = {}, ""
for line in (read("colors.toml") .. "\n" .. read("shell.toml")):gmatch("[^\n]+") do
  group = line:match("^%s*%[([%w_.-]+)%]") or group
  local key, value = line:match('^%s*([%w_-]+)%s*=%s*"#(%x%x%x%x%x%x)')
  if key then palette[(group == "" and "" or group .. ".") .. key] = value end
end

local function channels(color)
  return { tonumber(color:sub(1, 2), 16), tonumber(color:sub(3, 4), 16), tonumber(color:sub(5, 6), 16) }
end
local function mix(a, b, part)
  a, b = channels(a), channels(b)
  local out = ""
  for i = 1, 3 do out = out .. string.format("%02x", math.floor(a[i] + (b[i] - a[i]) * part + 0.5)) end
  return out
end

local ground, letters = palette.background, palette.foreground
if not ground or not letters then return end
local box = palette["hud.box"] or mix(ground, "000000", 1 - 1 / 1.6)
local text = palette["hud.text"] or palette["popups.text"] or letters
local pale = palette["hud.pale"] or letters
local hot = palette["hud.hot"] or palette.accent or letters
local function rgb(color) return "rgb(" .. color .. ")" end

hl.config({ plugin = { entropy_windows = {
  height = 28,
  font = "Entropy Mono",
  font_size = 20,
  col = {
    box = rgb(box),
    text = rgb(text),
    pale = rgb(pale),
    dim = rgb(palette["hud.dim"] or mix(text, box, 0.4)),
    focus = rgb(palette["hud.focus"] or pale),
    focus_text = rgb(palette["hud.focus-text"] or box),
    hot = rgb(hot),
    hot_text = rgb(palette["hud.hot-text"] or box),
  },
} } })
