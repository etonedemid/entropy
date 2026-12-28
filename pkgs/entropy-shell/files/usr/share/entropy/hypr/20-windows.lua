-- How windows behave. They are loose things on a desk, unless a workspace is set to tile them (Super + L).
--
-- Title bars and dragging come from a plugin (21-titlebars.lua), which only draws and reports; what happens to a window
-- is decided here. Without the plugin the keys, the taskbar and the window menu work the same.
-- What a window is doing is written on the window itself, as tags. So it survives a reload of these settings, and the
-- plugin, the shell and `hyprctl clients` can read it:
--   entropy-max             it fills the space above the bar
--   entropy-snapped         it holds a half or a corner of it, and entropy-zone:left says which
--   entropy-own:x,y,w,h     the place it goes back to from there
--   entropy-back:...        on a workspace that tiles: how it stood before
--   entropy-desk:4:2        put away with the whole desk (Super + D): from workspace 4, second from the top
--   entropy-above           it stays above the others
--   entropy-was:tile        popped out (Super + O, 33-window-actions.lua), and a tile before; or entropy-was:loose
--   entropy-full            it was full screen until another window took the screen, and will be again
-- All places are measured around bar and frame.

local state = (os.getenv("XDG_STATE_HOME") or os.getenv("HOME") .. "/.local/state") .. "/entropy/"

-- Click to focus and to raise. The wheel scrolls what is under the pointer, and the click reaches the program. The pointer
-- stays where the hand left it.
hl.config({
  cursor = { no_warps = true },
  input = { follow_mouse = 2, float_switch_override_focus = 0, focus_on_close = 2, swallow_focus_click = false },
  general = {
    resize_on_border = true,
    extend_border_grab_area = 10,
    -- Windows catch at each other and at the edge of the screen, where the tiles have their gaps.
    snap = { enabled = true, window_gap = 10, monitor_gap = 10, respect_gaps = true },
  },
})

-- ---- Programs -----------------------------------------------------------------------------------------------------------

-- Games: full screen, no blur or borders, no idle lock, tearing allowed.
-- The desktop tags Steam, Proton, Minecraft and RetroArch windows "game" already.
o.window("^(gamescope|cold_start|cold-start|coldstart)$", { tag = "+game" })
o.window({ tag = "game" }, {
  fullscreen = true,
  immediate = true,
  no_blur = true,
  border_size = 0,
  rounding = 0,
  idle_inhibit = "fullscreen",
})

-- Floating and centered on a workspace that tiles too: editors that expect to own their windows, Steam's small windows,
-- file pickers and calculators.
o.window("^(Unity|unityhub)$", { float = true, center = true })
o.window({ class = "^Unity$", title = "^.+ - Unity .+$" }, { size = { "(monitor_w*0.94)", "(monitor_h*0.9)" } })
local blender = "^(Blender|blender|org\\.blender\\.Blender)$"
o.window(blender, { float = true, center = true })
o.window({ class = blender, title = "^(.+ - Blender.*|Blender [0-9].*|\\(Unsaved\\).*)$" }, { size = { "(monitor_w*0.94)", "(monitor_h*0.9)" } })
o.window({
  class = "^steam$",
  title = "^(Friends List|Steam Settings|Settings|.* - Properties|Add a Non-Steam Game|Add Non-Steam Game|Screenshot Manager|Game Recording.*|Steam - .*|Sign in to Steam|Special Offers|Game Servers)$",
}, { center = true })
o.window({ title = "(?i)^((open|save) (file|files|folder)s?( .*)?|save as( .*)?|(choose|select)( an?)? (file|folder|directory)s?( .*)?)$" },
  { float = true, center = true, size = { 960, 640 } })
o.window("^(org\\.gnome\\.Calculator|org\\.kde\\.kcalc|kcalc|qalculate-gtk|qalculate-qt|galculator|speedcrunch)$",
  { float = true, center = true })

-- KDE's progress window. Plasma shows such a job in its tray; here it is a window that opens over the question the job
-- is asking, and takes the keys from it. It opens in the corner instead, and without the keys.
local PROGRESS = { Copying = true, Moving = true, Deleting = true, Trashing = true }
o.window({ title = "^(Copying|Moving|Deleting|Trashing) — .+$" }, { no_initial_focus = true })

-- The first time a program opens, before it has a place of its own: letters for terminals, a share of the screen for what
-- one works in. Everything else opens as large as it asks.
local TERMINAL = { w = 110 * 10 + 20, h = 32 * 20 + 20 }
local SHARES = { roomy = { 0.65, 0.72 }, wide = { 0.8, 0.88 } }
o.window("^((org\\.kde\\.)?(dolphin|kate|kwrite|gwenview|okular|ark)|org\\.gnome\\.Nautilus|thunar|pcmanfm.*|nemo|code|com\\.microsoft\\.VSCode|code-oss|codium|cursor|dev\\.zed\\.Zed|sublime_text|jetbrains-.*|org\\.gnome\\.(TextEditor|Papers)|claude-desktop|Claude|obsidian)$",
  { tag = "+roomy" })
o.window({ tag = "chromium-based-browser" }, { tag = "+wide" })
o.window({ tag = "firefox-based-browser" }, { tag = "+wide" })

-- Who gets a title bar is settled by what a program asks for (docs/windows.md). These ask for none and draw none either,
-- because their settings come from a desktop of tiles.
o.window("^(Alacritty|kitty|com\\.mitchellh\\.ghostty|ghostty)$", { tag = "+entropy-bar" })

-- ---- What is written on a window -------------------------------------------------------------------------------------------

local DESK = "floating"           -- a workspace that does not tile; the others are Hyprland's layouts, dwindle and scrolling
local GAP = 8                     -- between a snapped window and the edge of the screen
local STEP = 30                   -- a title bar and its frame: how far a new window steps aside
local AWAY = "special:minimized"

local M = {}
entropy = entropy or {}
entropy.windows = M

local function note(window, prefix)
  for _, tag in ipairs(window.tags or {}) do
    if tag:sub(1, #prefix) == prefix then return (tag:sub(#prefix + 1):gsub("%*$", "")) end
  end
end

local function write(window, tag) hl.dispatch(hl.dsp.window.tag({ tag = "+" .. tag, window = window })) end

local function erase(window, prefix)
  local text = note(window, prefix)
  while text do
    hl.dispatch(hl.dsp.window.tag({ tag = "-" .. prefix .. text, window = window }))
    local again = note(window, prefix)
    if again == text then return end
    text = again
  end
end

local function as_text(box) return string.format("%d,%d,%d,%d", box.x, box.y, box.w, box.h) end
local function as_box(text)
  local x, y, w, h = (text or ""):match("(-?%d+),(-?%d+),(%d+),(%d+)")
  if x then return { x = tonumber(x), y = tonumber(y), w = tonumber(w), h = tonumber(h) } end
end

-- "max", "left", "topright" ..., or nothing for a window at its own place.
local function zone_of(window)
  if o.has_tag(window, "entropy-max") then return "max" end
  return note(window, "entropy-zone:")
end

local function facts(window)
  local plugin = hl.plugin.entropy_windows
  return plugin and plugin.facts(window.address) or {}
end

local function minimized(window) return window.workspace ~= nil and window.workspace.name == AWAY end
M.minimized, M.zone_of = minimized, zone_of
local function full_screen(window) return (window.fullscreen or 0) >= 2 end

-- ---- Places ------------------------------------------------------------------------------------------------------------------

-- What the bar leaves of a monitor, in the layout's own coordinates.
local function space_of(monitor)
  local w, h = math.floor(monitor.width / monitor.scale + 0.5), math.floor(monitor.height / monitor.scale + 0.5)
  if (monitor.transform or 0) % 2 == 1 then w, h = h, w end
  local r = monitor.reserved or {}
  local left, top = math.floor(r.left or 0), math.floor(r.top or 0)
  return { x = monitor.x + left, y = monitor.y + top, w = w - left - math.floor(r.right or 0), h = h - top - math.floor(r.bottom or 0) }
end

local function inset(box, by) return { x = box.x + by, y = box.y + by, w = box.w - 2 * by, h = box.h - 2 * by } end

local function zone_box(zone, monitor)
  local all = space_of(monitor)
  if zone == "max" then return all end
  all = inset(all, GAP)
  local box, w, h = { x = all.x, y = all.y, w = all.w, h = all.h }, all.w // 2, all.h // 2
  if zone:find("left") then box.w = w elseif zone:find("right") then box.x, box.w = all.x + w, all.w - w end
  if zone:find("top") then box.h = h elseif zone:find("bottom") then box.y, box.h = all.y + h, all.h - h end
  return box
end

-- How far bar and frame reach beyond the program's own window: left, top, right, bottom. A window that closes has lost
-- both already, and its place is still to be noted.
local reaches, closing = {}, nil
local function reach(window)
  local plugin = hl.plugin.entropy_windows
  if closing and reaches[closing] then return table.unpack(reaches[closing]) end
  if plugin then
    local left, top, right, bottom = plugin.frame(window.address)
    if left then
      reaches[window.address] = { left, top, right, bottom }
      return left, top, right, bottom
    end
  end
  local border = hl.get_config("general.border_size") or 0
  return border, border, border, border
end

local function frame_of(window)
  local left, top, right, bottom = reach(window)
  return {
    x = math.floor(window.at.x - left), y = math.floor(window.at.y - top),
    w = math.floor(window.size.x + left + right), h = math.floor(window.size.y + top + bottom),
  }
end

M.frame_of = frame_of

-- Hyprland resizes around the middle, so the place comes last.
local function put(window, box)
  local left, top, right, bottom = reach(window)
  hl.dispatch(hl.dsp.window.resize({ x = box.w - left - right, y = box.h - top - bottom, relative = false, window = window }))
  hl.dispatch(hl.dsp.window.move({ x = box.x + left, y = box.y + top, relative = false, window = window }))
end

local function within(box, space)
  local w, h = math.min(box.w, space.w), math.min(box.h, space.h)
  return {
    w = w, h = h,
    x = math.max(space.x, math.min(box.x, space.x + space.w - w)),
    y = math.max(space.y, math.min(box.y, space.y + space.h - h)),
  }
end

local function centered(w, h, on) return { x = on.x + (on.w - w) // 2, y = on.y + (on.h - h) // 2, w = w, h = h } end

-- Down and to the right, until no other window's title bar lies exactly below this one's. Without room for that it begins
-- again at the left, and at last becomes smaller.
local function step_aside(window, box, space)
  local others = {}
  for _, other in ipairs(hl.get_workspace_windows(window.workspace)) do
    if other.address ~= window.address and other.floating and other.mapped then others[#others + 1] = frame_of(other) end
  end
  local function free(at)
    for _, other in ipairs(others) do
      if math.abs(other.x - at.x) < STEP and math.abs(other.y - at.y) < STEP then return false end
    end
    return at.x + at.w <= space.x + space.w and at.y + at.h <= space.y + space.h
  end
  box = within(box, space)
  for smaller = 0, 5 do
    local w, h = box.w - smaller * STEP, box.h - smaller * STEP
    for column = -1, 12 do
      local x, y = column < 0 and box.x or space.x + column * STEP, column < 0 and box.y or space.y
      for step = 0, 40 do
        local at = { x = x + step * STEP, y = y + step * STEP, w = w, h = h }
        if at.x + w > space.x + space.w or at.y + h > space.y + space.h then break end
        if free(at) then return at end
      end
    end
  end
  return box
end

local function write_file(name, lines)
  local path = state .. name
  local file = io.open(path .. ".new", "w")
  if not file then
    os.execute("mkdir -p " .. o.shell_quote(state))
    file = io.open(path .. ".new", "w")
    if not file then return end
  end
  file:write(table.concat(lines, "\n"), "\n")
  file:close()
  os.rename(path .. ".new", path)
end

-- Where programs had their windows last, one line each: name, x, y, w, h from the corner of the free space, and the zone.
local places, order = {}, {}
local save_soon

-- Steam's notifications are windows too, each with a number of its own in the name. They place themselves, and nobody looks
-- for the next one where the last one was.
local function is_notice(name) return name:find("notificationtoasts", 1, true) ~= nil end

local function load_places()
  local file = io.open(state .. "windows")
  if not file then return end
  for line in file:lines() do
    local name, box, zone = line:match("^([^\t]+)\t([^\t]+)\t?([^\t]*)$")
    if name and as_box(box) and not is_notice(name) then
      places[name] = { box = as_box(box), zone = zone ~= "" and zone or nil }
      order[#order + 1] = name
    end
  end
  file:close()
end
load_places()

local function save_places()
  if not save_soon then return end
  save_soon:set_enabled(false)
  save_soon = nil
  while #order > 200 do places[table.remove(order, 1)] = nil end
  local lines = {}
  for _, name in ipairs(order) do
    local place = places[name]
    lines[#lines + 1] = name .. "\t" .. as_text(place.box) .. (place.zone and "\t" .. place.zone or "")
  end
  write_file("windows", lines)
end

-- Steam gives all its windows one name.
local function name_of(window)
  local name = window.class ~= "" and window.class or window.initial_class
  if name == "steam" then name = name .. " " .. window.initial_title end
  return (name:gsub("[%c]", " "))
end

local mode_of

-- Only windows a person arranges: no dialogs, no picture that floats over everything.
local function has_place(window)
  return window.floating and not window.pinned and (window.fullscreen or 0) == 0 and window.class ~= ""
    and window.monitor ~= nil and not is_notice(window.initial_title or "") and not facts(window).parent
end

local function remember(window)
  if closing and not reaches[closing] then return end
  if not has_place(window) or not (minimized(window) or mode_of(window.workspace) == DESK) then return end
  local name, space = name_of(window), space_of(window.monitor)
  local zone = zone_of(window)
  local box = zone and as_box(note(window, "entropy-own:")) or frame_of(window)
  box = { x = box.x - space.x, y = box.y - space.y, w = box.w, h = box.h }
  local last = places[name]
  if last and last.zone == zone and as_text(last.box) == as_text(box) then return end
  for i, other in ipairs(order) do
    if other == name then table.remove(order, i) break end
  end
  order[#order + 1] = name
  places[name] = { box = box, zone = zone }
  if not save_soon then save_soon = hl.timer(save_places, { type = "oneshot", timeout = 2000 }) end
end

-- ---- Halves, corners, all of it ------------------------------------------------------------------------------------------------

local function loose(window)
  return window ~= nil and window.mapped and window.floating and (window.fullscreen or 0) == 0
end

-- Its own button then shows the way back.
local function tell_maximized(window, on)
  local plugin = hl.plugin.entropy_windows
  if plugin then plugin.maximized(window.address, on)
  elseif (window.fullscreen_client or 0) ~= (on and 1 or 0) then
    hl.dispatch(hl.dsp.window.fullscreen_state({ internal = 0, client = on and 1 or 0, window = window }))
  end
end

local function forget_zone(window)
  erase(window, "entropy-max")
  erase(window, "entropy-snapped")
  erase(window, "entropy-zone:")
end

-- Gives a window a zone: "max", "left", "right", "topleft", "topright", "bottomleft", "bottomright". `from` is the place to
-- go back to, when that is not where the window is now.
function M.snap(window, zone, monitor, from)
  if not loose(window) then return end
  monitor = monitor or window.monitor
  if monitor and window.monitor and monitor.name ~= window.monitor.name and monitor.active_workspace then
    local active = window.active
    hl.dispatch(hl.dsp.window.move({ workspace = tostring(monitor.active_workspace.id), follow = false, window = window }))
    if active then hl.dispatch(hl.dsp.focus({ window = window })) end
  end
  local now = zone_of(window)
  if not now then
    erase(window, "entropy-own:")
    write(window, "entropy-own:" .. as_text(from or frame_of(window)))
  end
  if now ~= zone then
    forget_zone(window)
    write(window, zone == "max" and "entropy-max" or "entropy-snapped")
    if zone ~= "max" then write(window, "entropy-zone:" .. zone) end
  end
  tell_maximized(window, zone == "max")
  put(window, zone_box(zone, monitor or window.monitor))
  remember(window)
end

-- Gives it its own place back; `at` is a pointer that holds it, and keeps holding the same spot of it.
function M.restore(window, at)
  local zone = zone_of(window)
  if not zone then return end
  local box, now = as_box(note(window, "entropy-own:")), frame_of(window)
  forget_zone(window)
  erase(window, "entropy-own:")
  tell_maximized(window, false)
  local space = inset(space_of(window.monitor), GAP)
  box = box or centered(space.w * 2 // 3, space.h * 2 // 3, space)
  if at then
    box.x = math.floor(at.x - (at.x - now.x) / now.w * box.w)
    box.y = at.y - now.y < STEP and now.y or math.floor(at.y - (at.y - now.y) / now.h * box.h)
  else
    box = within(box, space)
  end
  put(window, box)
  if not at then remember(window) end
end

function M.maximize(window, on)
  if window == nil or full_screen(window) then return end
  if not window.floating then
    hl.dispatch(hl.dsp.window.fullscreen({ mode = "maximized", action = on == nil and "toggle" or on and "set" or "unset", window = window }))
    return
  end
  local now = zone_of(window) == "max"
  if on == nil then on = not now end
  if on and not now then M.snap(window, "max") elseif now and not on then M.restore(window) end
end

-- ---- Out of the way, and back ------------------------------------------------------------------------------------------------------

-- The window used last on a workspace, other than `not_this`.
local function latest(workspace, not_this)
  local best
  for _, window in ipairs(hl.get_workspace_windows(workspace)) do
    if window.mapped and not window.hidden and window.address ~= not_this and window.accepts_input ~= false
      and (best == nil or window.focus_history_id < best.focus_history_id) then best = window end
  end
  return best
end

function M.raise(window) hl.dispatch(hl.dsp.window.alter_zorder({ mode = "top", window = window })) end

function M.focus(window)
  if window == nil then return end
  if minimized(window) then M.unminimize(window) end
  hl.dispatch(hl.dsp.focus({ window = window }))
  if window.floating then M.raise(window) end
end

function M.focus_latest(workspace, not_this)
  local window = latest(workspace, not_this)
  if window then M.focus(window)
  elseif hl.plugin.entropy_windows then hl.plugin.entropy_windows.unfocus() end
end

function M.minimize(window)
  if window == nil or minimized(window) or window.workspace == nil then return end
  if window.pinned then
    hl.dispatch(hl.dsp.window.pin({ action = "off", window = window }))
    write(window, "entropy-everywhere")
  end
  local workspace, active = window.workspace, window.active
  hl.dispatch(hl.dsp.window.move({ workspace = AWAY, follow = false, window = window }))
  if active then M.focus_latest(workspace, window.address) end
end

-- To the workspace in front, wherever it was before.
function M.unminimize(window)
  if window == nil or not minimized(window) then return end
  erase(window, "entropy-desk:")
  local workspace = hl.get_active_workspace()
  if workspace == nil then return end
  hl.dispatch(hl.dsp.window.move({ workspace = tostring(workspace.id), follow = false, window = window }))
  if o.has_tag(window, "entropy-everywhere") then
    erase(window, "entropy-everywhere")
    hl.dispatch(hl.dsp.window.pin({ action = "on", window = window }))
  end
  hl.dispatch(hl.dsp.focus({ window = window }))
  if window.floating then M.raise(window) end
end

-- Puts everything away, and brings all of it back as it lay.
function M.show_desk()
  local workspace = hl.get_active_workspace()
  if workspace == nil or workspace.special then return end
  local here = {}
  for _, window in ipairs(hl.get_workspace_windows(workspace)) do
    if window.mapped and not window.pinned then here[#here + 1] = window end
  end
  if #here > 0 then
    table.sort(here, function(a, b) return a.focus_history_id < b.focus_history_id end)
    for i, window in ipairs(here) do
      erase(window, "entropy-desk:")
      write(window, string.format("entropy-desk:%d:%d", workspace.id, i))
      hl.dispatch(hl.dsp.window.move({ workspace = AWAY, follow = false, window = window }))
    end
    M.focus_latest(workspace)
    return
  end
  local away = {}
  for _, window in ipairs(hl.get_workspace_windows(AWAY)) do
    local id, place = (note(window, "entropy-desk:") or ""):match("^(%d+):(%d+)$")
    if tonumber(id) == workspace.id then away[#away + 1] = { window = window, place = tonumber(place) } end
  end
  table.sort(away, function(a, b) return a.place > b.place end)
  for _, it in ipairs(away) do M.unminimize(it.window) end
end

-- ---- Workspaces that tile ------------------------------------------------------------------------------------------------------------

local modes, default_mode = {}, DESK
local ready, rules, front_loose = false, 0, nil

-- Takes a workspace or its number. The scratchpad and its like keep a window as it came.
mode_of = function(workspace)
  local id = type(workspace) == "table" and workspace.id or type(workspace) == "userdata" and workspace.id or tonumber(workspace)
  if not id or id < 1 then return nil end
  return modes[tostring(id)] or default_mode
end

-- Runs of workspaces that do not tile, for rules to match.
local function desks()
  local tiled, runs = {}, {}
  for id, mode in pairs(modes) do
    if mode ~= DESK and default_mode == DESK then tiled[#tiled + 1] = tonumber(id) end
    if mode == DESK and default_mode ~= DESK then runs[#runs + 1] = { tonumber(id), tonumber(id) } end
  end
  if default_mode ~= DESK then return runs end
  table.sort(tiled)
  local from = 1
  for _, id in ipairs(tiled) do
    if id > from then runs[#runs + 1] = { from, id - 1 } end
    from = id + 1
  end
  runs[#runs + 1] = { from, 2147483647 }
  return runs
end

-- Matches every window but those of programs that float by a rule of their own.
local function no_rule_of_its_own(match)
  local own = { class = {}, title = {} }
  for _, key in ipairs({ "class", "title" }) do
    for _, pattern in ipairs(o.floating_apps[key]) do table.insert(own[key], pattern) end
  end
  for tag in pairs(o.floating_apps.tags) do
    for _, tagged in ipairs(o.floating_apps.tagged[tag] or {}) do table.insert(own[tagged.key], tagged.pattern) end
  end
  for key, patterns in pairs(own) do
    if #patterns > 0 then match[key] = "negative:(?:" .. table.concat(patterns, ")|(?:") .. ")" end
  end
  return match
end

-- Windows open loose from their first moment. The two tags say which ones do so only because the workspace does not tile:
-- the second is the desktop's, which looks at it before it makes a Steam game full screen.
local function sync_rules()
  hl.window_rule({ name = "entropy-tileable", match = no_rule_of_its_own({ modal = false }), tag = "+entropy-tileable" })
  -- A window dragged smaller than its own title bar's signs has nothing left to take hold of.
  hl.window_rule({ name = "entropy-smallest", match = { tag = "entropy-tileable" }, min_size = { 240, 120 } })
  -- Browsers and Steam are told to tile by their tag; only a later rule that goes by a tag wins against that.
  hl.window_rule({ name = "entropy-opened", match = { tag = "entropy-mode-opened" }, float = true })
  local runs = desks()
  for i = 1, math.max(#runs, rules) do
    local run = runs[i]
    if run then
      local range = string.format("r[%d-%d]", run[1], run[2])
      hl.window_rule({ name = "entropy-desk-" .. i, enabled = true, match = { workspace = range }, float = true })
      hl.window_rule({ name = "entropy-opened-" .. i, enabled = true, match = no_rule_of_its_own({ workspace = range, modal = false }), tag = "+entropy-mode-opened" })
    else
      hl.window_rule({ name = "entropy-desk-" .. i, enabled = false })
      hl.window_rule({ name = "entropy-opened-" .. i, enabled = false })
    end
  end
  rules = math.max(#runs, rules)
end

-- A program is told its first size before it is on any workspace. While the one in front does not tile, that is "as large
-- as you like"; otherwise every window would begin as large as the screen.
local function sync_front()
  local front = hl.get_active_workspace()
  local on = (front and mode_of(front) or default_mode) == DESK
  if on == front_loose then return end
  front_loose = on
  hl.window_rule({ name = "entropy-loose", enabled = on, match = { class = ".*" }, float = true })
end

local function to_tile(window)
  if not loose(window) or window.pinned or not o.has_tag(window, "entropy-tileable") or facts(window).dialog then return end
  local zone = zone_of(window)
  local box = zone and as_box(note(window, "entropy-own:")) or frame_of(window)
  erase(window, "entropy-back:")
  write(window, "entropy-back:" .. (zone or "own") .. ":" .. as_text(box))
  forget_zone(window)
  erase(window, "entropy-own:")
  tell_maximized(window, false)
  hl.dispatch(hl.dsp.window.float({ action = "off", window = window }))
end

local first_place

local function to_desk(window)
  if window.pinned or full_screen(window) then return end
  local back = note(window, "entropy-back:")
  if window.floating and not back then return end
  if (window.fullscreen or 0) == 1 then hl.dispatch(hl.dsp.window.fullscreen({ mode = "maximized", action = "unset", window = window })) end
  if not window.floating then hl.dispatch(hl.dsp.window.float({ action = "on", window = window })) end
  local zone, box = (back or ""):match("^(%a+):(.*)$")
  erase(window, "entropy-back:")
  if as_box(box) then
    box = within(as_box(box), space_of(window.monitor))
    put(window, box)
    if zone ~= "own" then M.snap(window, zone) return end
    -- A tile can be some half pixel wide, and that half is still in it now.
    hl.timer(function()
      if loose(window) and not zone_of(window) then put(window, box) end
    end, { type = "oneshot", timeout = 20 })
  else
    first_place(window)
  end
end

local function arrange(window)
  local mode = mode_of(window.workspace)
  if mode == DESK then
    to_desk(window)
    if loose(window) then tell_maximized(window, zone_of(window) == "max") end
  elseif mode then to_tile(window) end
end

-- ~/.local/state/entropy/layouts: "default floating", then a line for each workspace that differs: "3 dwindle". The bar and
-- `entropy-windows` read it.
local function save_layouts()
  local lines = {}
  for id, mode in pairs(modes) do lines[#lines + 1] = id .. " " .. mode end
  table.sort(lines)
  table.insert(lines, 1, "default " .. default_mode)
  write_file("layouts", lines)
end

local function set_default(mode)
  default_mode = mode
  if mode ~= DESK then hl.config({ general = { layout = mode } }) end
end

local function set_mode(id, mode)
  modes[id] = mode
  if mode ~= DESK then hl.workspace_rule({ workspace = id, layout = mode }) end
end

local KNOWN = { [DESK] = true, dwindle = true, scrolling = true }
do
  local file = io.open(state .. "layouts")
  if file then
    for line in file:lines() do
      local id, mode = line:match("^(%w+) (%a+)$")
      if KNOWN[mode] and id == "default" then set_default(mode) elseif KNOWN[mode] and tonumber(id) then set_mode(id, mode) end
    end
    file:close()
  else
    save_layouts() -- the bar can only watch a file that exists
  end
end

local function apply()
  sync_rules()
  sync_front()
  for _, window in ipairs(hl.get_windows()) do
    reach(window)
    arrange(window)
  end
end

-- Once everything else is read: programs that float by a rule of their own are known only then. The desktop asks for its module
-- of saved layouts at that point. This one takes its place: the other would give every window one size, shadows, and title
-- bars of another plugin. If nobody asks, the timer does it.
function M.apply()
  if ready then return end
  ready = true
  apply()
end
for _, name in ipairs({ "default.hypr.workspace-modes", "default.hypr.workspace-layouts" }) do
  package.loaded[name] = nil
  package.preload[name] = function()
    M.apply()
    return M
  end
end
hl.timer(M.apply, { type = "oneshot", timeout = 1 })
o.floating_apps_changed = function()
  if ready then sync_rules() end
end

-- "floating", "dwindle" or "scrolling" for the workspace in front; "next" and "back" go around in this order.
local ROUND = { next = { [DESK] = "dwindle", dwindle = "scrolling" }, back = { [DESK] = "scrolling", scrolling = "dwindle" } }
function M.layout(mode)
  local workspace = hl.get_active_workspace()
  if workspace == nil or workspace.id < 1 then return end
  local now = mode_of(workspace)
  if ROUND[mode] then mode = ROUND[mode][now] or DESK end
  if mode == now or not KNOWN[mode] then return end
  local id = tostring(workspace.id)
  set_mode(id, mode)
  apply()
  if mode == default_mode then modes[id] = nil end
  save_layouts()
end

-- For workspaces without a layout of their own. One with windows on it keeps what it has.
function M.default_layout(mode)
  if mode == default_mode or not KNOWN[mode] then return end
  local kept = {}
  for _, workspace in ipairs(hl.get_workspaces()) do
    local now = mode_of(workspace)
    if now and now ~= mode and #hl.get_workspace_windows(workspace) > 0 then kept[tostring(workspace.id)] = now end
  end
  modes = {}
  set_default(mode)
  for id, now in pairs(kept) do set_mode(id, now) end
  apply()
  save_layouts()
end

function M.tiled(workspace) return (mode_of(workspace or hl.get_active_workspace()) or DESK) ~= DESK end

-- ---- A window opens, moves, closes ---------------------------------------------------------------------------------------------------------

-- For a window that has just appeared here: over its parent, at its program's last place, or in the middle.
first_place = function(window)
  if window.monitor == nil then return end
  local space, now, known = inset(space_of(window.monitor), GAP), frame_of(window), facts(window)
  if PROGRESS[window.title:match("^(%a+) — ")] then
    put(window, { x = space.x + space.w - now.w, y = space.y + space.h - now.h, w = now.w, h = now.h })
    return
  end
  local parent = known.parent and hl.get_window("address:" .. known.parent)
  if parent and parent.mapped and not minimized(parent) then
    put(window, within(centered(now.w, now.h, frame_of(parent)), space))
    return
  end
  local place = has_place(window) and places[name_of(window)]
  if place then
    local full = space_of(window.monitor)
    local box = within({ x = place.box.x + full.x, y = place.box.y + full.y, w = place.box.w, h = place.box.h }, space)
    if known.dialog then box.w, box.h = now.w, now.h end -- it has one size only
    -- Another window of the program may hold the same half already.
    local zone = place.zone
    for _, other in ipairs(hl.get_workspace_windows(window.workspace)) do
      if zone and zone ~= "max" and other.address ~= window.address and zone_of(other) == zone then zone = nil end
    end
    put(window, step_aside(window, box, space))
    if zone then M.snap(window, zone) end
    return
  end
  local w, h = now.w, now.h
  if known.dialog then
    -- as it is
  elseif o.has_tag(window, "terminal") and not o.has_tag(window, "floating-window") then
    local left, top, right, bottom = reach(window)
    w, h = TERMINAL.w + left + right, TERMINAL.h + top + bottom
  else
    for tag, share in pairs(SHARES) do
      if o.has_tag(window, tag) then w, h = math.floor(space.w * share[1]), math.floor(space.h * share[2]) end
    end
  end
  local box = now
  if w ~= now.w or h ~= now.h or now.w > space.w or now.h > space.h then box = centered(math.min(w, space.w), math.min(h, space.h), space) end
  put(window, step_aside(window, box, space))
end

hl.on("window.open", function(window)
  local mode = mode_of(window.workspace)
  if is_notice(window.initial_title or "") then return end
  if mode == DESK and loose(window) and not window.pinned then
    tell_maximized(window, false)
    first_place(window)
  elseif mode ~= DESK and mode then
    to_tile(window) -- it opened behind a workspace that does not tile
  end
end)
hl.on("workspace.active", sync_front)

hl.on("window.close", function(window)
  closing = window.address
  remember(window)
  reaches[closing], closing = nil, nil
end)

-- ---- Full screen ---------------------------------------------------------------------------------------------------------------------------

-- As on a KDE desktop, a full screen window covers everything while it has the keyboard. As soon as another window has it,
-- that one lies on top and the bar is back; what is full screen stays so behind them. Hyprland by itself leaves a window on
-- top of the full screen for good once it was raised there, and never shows the bar.

local function bar_above(window, on)
  local plugin = hl.plugin.entropy_windows
  if plugin and plugin.above and window.monitor then plugin.above("entropy-bar", window.monitor.name, on) end
end

-- Everything else on its workspace goes below it, in the order it lies in. Its own dialogs stay.
local function cover(full)
  local others = hl.get_workspace_windows(full.workspace) -- the lowest first
  for i = #others, 1, -1 do
    local other = others[i]
    if other.address ~= full.address and other.floating and not other.pinned and facts(other).parent ~= full.address then
      hl.dispatch(hl.dsp.window.alter_zorder({ mode = "bottom", window = other }))
    end
  end
end

-- A workspace has one full screen window at a time. One that made room for another becomes it again when it is used, or
-- when the other one is gone. Tiles hand it to each other by themselves.
local was_full = {}
local function takes_turns(window) return minimized(window) or mode_of(window.workspace) == DESK end
for _, window in ipairs(hl.get_windows()) do was_full[window.address] = full_screen(window) or nil end

local function fill(window)
  erase(window, "entropy-full")
  hl.dispatch(hl.dsp.window.fullscreen({ mode = "fullscreen", action = "set", window = window }))
end

local function settle_full()
  local active = hl.get_active_window()
  if active == nil or not active.mapped or active.workspace == nil or minimized(active) then return end
  local full, waits
  for _, window in ipairs(hl.get_workspace_windows(active.workspace)) do
    if full_screen(window) then full = window
    elseif o.has_tag(window, "entropy-full") and (waits == nil or window.focus_history_id < waits.focus_history_id) then waits = window end
  end
  if waits and takes_turns(waits) and (full == nil or waits.address == active.address) then
    fill(waits)
    full = waits
    -- The other one is below it for a moment, and Hyprland takes the keyboard from a window that is out of sight.
    if full.address ~= active.address then hl.dispatch(hl.dsp.focus({ window = active })) end
  end
  if full == nil then return end
  if full.address == active.address then
    cover(full)
    bar_above(full, false)
    return
  end
  if active.floating and not active.pinned then M.raise(active) end
  bar_above(full, facts(active).parent ~= full.address)
end

local settling
local function settle_full_soon()
  if settling then return end
  settling = hl.timer(function()
    settling = nil
    settle_full()
  end, { type = "oneshot", timeout = 1 })
end

hl.on("window.fullscreen", function(window)
  local address = window.address
  if full_screen(window) then
    was_full[address] = true
    erase(window, "entropy-full")
  elseif was_full[address] then
    was_full[address] = nil
    hl.timer(function()
      if not window.mapped or window.workspace == nil or full_screen(window) or not takes_turns(window) then return end
      for _, other in ipairs(hl.get_workspace_windows(window.workspace)) do
        if other.address ~= address and full_screen(other) then write(window, "entropy-full") return end
      end
    end, { type = "oneshot", timeout = 1 })
  end
  settle_full_soon()
end)
for _, event in ipairs({ "window.open", "window.close", "window.move_to_workspace", "workspace.active", "layer.opened" }) do hl.on(event, settle_full_soon) end
hl.on("window.close", function(window) was_full[window.address] = nil end)

-- Whatever gets the focus is in front: a person is about to use it.
hl.on("window.active", function(window)
  if window == nil then return end
  if window.floating and not window.pinned and mode_of(window.workspace) == DESK then M.raise(window) end
  if full_screen(window) then cover(window) end
  settle_full_soon()
end)

-- A move is still being committed when this fires, so it is answered a moment later.
hl.on("window.move_to_workspace", function(window)
  hl.timer(function()
    if not window.mapped then return end
    arrange(window)
    local zone = loose(window) and mode_of(window.workspace) and zone_of(window)
    if zone then put(window, zone_box(zone, window.monitor)) end
  end, { type = "oneshot", timeout = 1 })
end)
hl.on("window.fullscreen", function(window)
  hl.timer(function()
    if window.mapped and not full_screen(window) then arrange(window) end
  end, { type = "oneshot", timeout = 1 })
end)

-- A program's own minimize button.
hl.on("window.minimize", function(window, wanted)
  if wanted == false then M.focus(window) else M.minimize(window) end
end)

-- The bar moved, a monitor came or went: what fills a zone fills it again, and nothing stays out of reach.
local spaces
local function refit()
  local now = {}
  for _, monitor in ipairs(hl.get_monitors()) do now[#now + 1] = monitor.name .. as_text(space_of(monitor)) end
  now = table.concat(now, " ")
  if now == spaces then return end
  local first = spaces == nil
  spaces = now
  if first then return end
  for _, window in ipairs(hl.get_windows()) do
    if loose(window) and mode_of(window.workspace) == DESK and window.monitor then
      local zone, box = zone_of(window), frame_of(window)
      local space = space_of(window.monitor)
      if zone then put(window, zone_box(zone, window.monitor))
      elseif as_text(within(box, space)) ~= as_text(box) then put(window, within(box, inset(space, GAP))) end
    end
  end
end
-- While the shell starts, its bar is at another edge for a moment.
local soon
for _, event in ipairs({ "monitor.layout_changed", "monitor.added", "monitor.removed", "layer.opened", "layer.closed", "config.reloaded" }) do
  hl.on(event, function()
    if soon then soon:set_enabled(false) end
    soon = hl.timer(refit, { type = "oneshot", timeout = 400 })
  end)
end

-- The desktop gives the workspaces of a monitor that is gone to another monitor, under new numbers, where nobody looks for them.
-- What the gone monitor showed joins what the other one shows, and goes back when the monitor returns.
local shown, lent = {}, {}
local function look()
  for _, monitor in ipairs(hl.get_monitors()) do
    if monitor.active_workspace then shown[monitor.name] = { id = monitor.active_workspace.id, space = space_of(monitor) } end
  end
end
local function carry(window, id) hl.dispatch(hl.dsp.window.move({ workspace = tostring(id), follow = false, window = window })) end

for _, event in ipairs({ "workspace.active", "monitor.layout_changed", "config.reloaded" }) do
  hl.on(event, function() hl.timer(look, { type = "oneshot", timeout = 200 }) end)
end

hl.on("monitor.removed", function(gone)
  local was = gone and shown[gone.name]
  if not was then return end
  shown[gone.name] = nil
  local guests, front = {}, {}
  for name, now in pairs(shown) do front[name] = now.id end
  for _, window in ipairs(hl.get_windows()) do
    if window.workspace and window.workspace.id == was.id then
      local box = window.floating and frame_of(window)
      guests[#guests + 1] = { address = window.address, id = was.id, x = box and box.x - was.space.x, y = box and box.y - was.space.y, w = box and box.w, h = box and box.h }
    end
  end
  lent[gone.name] = guests
  -- The desktop renumbers a millisecond after this.
  hl.timer(function()
    for _, guest in ipairs(guests) do
      local window = hl.get_window("address:" .. guest.address)
      local id = window and window.monitor and front[window.monitor.name]
      if id then
        carry(window, id)
        guest.on = id
        if guest.x and not zone_of(window) then
          local space = space_of(window.monitor)
          put(window, within({ x = space.x + guest.x, y = space.y + guest.y, w = guest.w, h = guest.h }, space))
        end
      end
    end
    for name, id in pairs(front) do
      if hl.get_monitor(name) then hl.dispatch(hl.dsp.focus({ workspace = tostring(id) })) end
    end
  end, { type = "oneshot", timeout = 60 })
end)

hl.on("monitor.added", function(back)
  local guests = back and lent[back.name]
  if not guests then return end
  lent[back.name] = nil
  hl.timer(function()
    local monitor = hl.get_monitor(back.name)
    if not monitor then return end
    local space = space_of(monitor)
    for _, guest in ipairs(guests) do
      local window = hl.get_window("address:" .. guest.address)
      -- A window that was moved since then stays where it was put.
      if window and window.workspace and window.workspace.id == guest.on then
        carry(window, guest.id)
        local zone = zone_of(window)
        if zone then put(window, zone_box(zone, monitor))
        elseif guest.x then put(window, within({ x = space.x + guest.x, y = space.y + guest.y, w = guest.w, h = guest.h }, space)) end
      end
    end
  end, { type = "oneshot", timeout = 700 })
end)

for _, event in ipairs({ "config.unload", "hyprland.shutdown" }) do hl.on(event, save_places) end

-- ---- What a person does with the title bar --------------------------------------------------------------------------------------------------

-- Never out of reach: some of the bar stays on the screen.
local function settle(window)
  if not loose(window) or zone_of(window) or window.monitor == nil then return end
  local space, box = space_of(window.monitor), frame_of(window)
  local x = math.max(space.x + 100 - box.w, math.min(box.x, space.x + space.w - 100))
  local y = math.max(space.y, math.min(box.y, space.y + space.h - STEP))
  if x ~= box.x or y ~= box.y then put(window, { x = x, y = y, w = box.w, h = box.h }) end
  remember(window)
end

local taken = {} -- the window that is being dragged, and where from
local answers = {
  grab = function(window) taken = { [window.address] = frame_of(window) } end,
  close = function(window) hl.dispatch(hl.dsp.window.close({ window = window })) end,
  minimize = function(window) M.minimize(window) end,
  toggle = function(window) M.maximize(window) end,
  maximize = function(window) M.maximize(window, true) end,
  unmaximize = function(window) M.maximize(window, false) end,
  menu = function(window, _, at) if M.menu then M.menu(window, at) end end,
  zone = function(_, zone)
    local monitor = zone ~= "" and hl.get_monitor_at_cursor()
    if monitor then
      local box = zone_box(zone, monitor)
      hl.plugin.entropy_windows.outline(box.x, box.y, box.w, box.h)
    else
      hl.plugin.entropy_windows.outline()
    end
  end,
  drop = function(window, zone) M.snap(window, zone, hl.get_monitor_at_cursor(), taken[window.address]) end,
  lift = function(window, _, at)
    taken = { [window.address] = as_box(note(window, "entropy-own:")) }
    M.restore(window, at)
  end,
  -- Resized by hand it is a window like any other, as large as it is now.
  loose = function(window)
    forget_zone(window)
    erase(window, "entropy-own:")
    tell_maximized(window, false)
  end,
  done = settle,
}

-- Every reload of the settings starts here again, and the event exists only once the plugin is loaded.
if hl.plugin.entropy_windows then
  hl.on("entropy_windows", function(window, what, zone, x, y)
    if window and answers[what] then answers[what](window, zone, { x = x, y = y }) end
  end)
end

-- ---- And with the arrow keys --------------------------------------------------------------------------------------------------------------------

-- As in KDE: left and right take that half, once more the next monitor's, or give the window its place back. Up fills the
-- screen, down restores, then minimizes. Up or down within a second after a half makes it that corner.
local fresh
function M.arrow(way)
  local window = hl.get_active_window()
  if window == nil or M.tiled() or not loose(window) then
    hl.dispatch(hl.dsp.focus({ direction = way:sub(1, 1) }))
    return
  end
  local zone, was_fresh = zone_of(window), fresh ~= nil
  if fresh then fresh:set_enabled(false); fresh = nil end
  if way == "up" or way == "down" then
    if was_fresh and (zone == "left" or zone == "right") then M.snap(window, (way == "up" and "top" or "bottom") .. zone)
    elseif way == "up" then M.maximize(window, true)
    elseif zone then M.restore(window)
    else M.minimize(window) end
    return
  end
  if zone ~= way then M.snap(window, way)
  else
    local next_one, here = nil, window.monitor
    for _, monitor in ipairs(hl.get_monitors()) do
      local beside = way == "left" and monitor.x + monitor.width / monitor.scale == here.x or way == "right" and monitor.x == here.x + here.width / here.scale
      if beside and monitor.name ~= here.name then next_one = monitor end
    end
    if next_one then M.snap(window, way == "left" and "right" or "left", next_one) else M.restore(window) return end
  end
  fresh = hl.timer(function() fresh = nil end, { type = "oneshot", timeout = 1000 })
end

function M.beside(way)
  if M.tiled() then hl.dispatch(hl.dsp.window.move({ into_group = way:sub(1, 1) }))
  else hl.dispatch(hl.dsp.focus({ direction = way:sub(1, 1) })) end
end
