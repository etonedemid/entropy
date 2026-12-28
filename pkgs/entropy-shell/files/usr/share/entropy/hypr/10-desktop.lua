-- Keyboard, monitors, and how things move.

-- No pointer before there is a desktop. The start-up log lets it show as it breaks apart; without the log, ten seconds do.
local runtime, instance = os.getenv("XDG_RUNTIME_DIR"), os.getenv("HYPRLAND_INSTANCE_SIGNATURE")
local arrived = runtime and instance and runtime .. "/hypr/" .. instance .. "/arrived"
local there = arrived and io.open(arrived)
if there then
  there:close()
elseif arrived then
  hl.config({ cursor = { invisible = true } })
  hl.timer(function()
    hl.config({ cursor = { invisible = false } })
    local mark = io.open(arrived, "w")
    if mark then mark:close() end
  end, { timeout = 10000, type = "oneshot" })
end

-- What was answered in the big bang (/usr/lib/entropy/boot/bang-apply): "key value" lines.
local chosen = {}
local answers = io.open((os.getenv("XDG_CONFIG_HOME") or os.getenv("HOME") .. "/.config") .. "/entropy/choices")
if answers then
  for line in answers:lines() do
    local key, value = line:match("^(%l+) +(.+)$")
    if key then chosen[key] = value end
  end
  answers:close()
end
-- Only what looks like a layout or an option of XKB gets through: a wrong name would leave no keyboard at all.
local function clean(value, pattern, otherwise) return value and value:match(pattern) and value or otherwise end

-- Keyboard: English, and Alt+Shift switches when there is more than one, unless answered otherwise.
local switch = clean(chosen.switch, "^grp:[%l_]+$", "grp:alt_shift_toggle")
-- XKB's Alt+Shift switches on the press, so Alt+Shift+Tab and every other Shift+Alt key changed the language too. Here it
-- switches on the release, and only when no other key came in between, as KDE does.
local on_release = switch == "grp:alt_shift_toggle"
-- What was picked later in settings, under keyboard layouts, comes before the big bang's answer.
local picked = {}
local list = io.open((os.getenv("XDG_CONFIG_HOME") or os.getenv("HOME") .. "/.config") .. "/entropy/keyboard-layouts")
if list then
  for line in list:lines() do
    local key, value = line:match("^(XKB%u+)=(.*)$")
    if key then picked[key] = value end
  end
  list:close()
end
local layouts = clean(picked.XKBLAYOUT, "^[%l,]+$", nil)
hl.config({
  input = {
    kb_layout = layouts or clean(chosen.layouts, "^[%l,]+$", "us"),
    kb_variant = layouts and clean(picked.XKBVARIANT, "^[%w_,%-]*$", "") or "",
    kb_options = "entropy:shift_caps_compose" .. (on_release and "" or "," .. switch),
  },
})
if on_release then
  local modifiers = { [50] = "shift", [62] = "shift", [64] = "alt", [108] = "alt" }
  local held, armed = {}, false
  hl.on("input.keyboard.key", function(code, _, state)
    local kind = modifiers[code]
    if not kind then
      armed = false
    elseif state == 1 then
      held[code] = kind
      local down = {}
      for _, k in pairs(held) do down[k] = true end
      armed = down.alt and down.shift
    else
      held[code] = nil
      if armed then hl.exec_cmd("hyprctl switchxkblayout all next") end
      armed = false
    end
  end)
end

-- Monitors: every one at its highest refresh rate. The display panel's saved choices still win.
hl.monitor({ output = "", mode = "highrr", position = "auto", scale = "auto" })
hl.env("GDK_SCALE", "1")

-- Tight gaps, square corners. Tearing is allowed, and only game windows ask for it.
hl.config({
  general = { gaps_in = 4, gaps_out = 8, allow_tearing = true },
  decoration = { rounding = 0 },
})
o.window({ tag = "pop" }, { rounding = 0 })

-- Windows and panels are there or not, like text on a screen. Only what moves slides, in 120 ms.
hl.curve("entropy", { type = "bezier", points = { { 0.23, 1 }, { 0.32, 1 } } })
hl.animation({ leaf = "global", enabled = false })
for _, leaf in ipairs({ "windowsIn", "windowsOut", "fade", "layers", "border" }) do hl.animation({ leaf = leaf, enabled = false }) end
hl.animation({ leaf = "windowsMove", enabled = true, speed = 1.2, bezier = "entropy" })
-- The drop-down console keeps its slide.
hl.animation({ leaf = "specialWorkspaceIn", enabled = true, speed = 1.4, bezier = "entropy", style = "slide top" })
hl.animation({ leaf = "specialWorkspaceOut", enabled = true, speed = 1.0, bezier = "entropy", style = "slide bottom" })
if chosen.motion == "still" then hl.config({ animations = { enabled = false } }) end

-- The desktop icons are simply there, like the wallpaper under them.
hl.layer_rule({ match = { namespace = "^entropy-desktop$" }, no_anim = true, animation = "none" })
