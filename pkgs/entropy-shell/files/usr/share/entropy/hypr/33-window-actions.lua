-- Author: etonedemid
-- Keys that act on windows, done here: they start no program (docs/windows.md).

entropy = entropy or {}
local A = {}
entropy.actions = A

local state = os.getenv("HOME") .. "/.local/state/entropy/"
local FLAGS = state .. "toggles/hypr/"
local SOURCES = (os.getenv("ENTROPY_PATH") or "/usr/share/entropy/desktop") .. "/default/hypr/toggles/"

local function read(path, most)
  local file = io.open(path, "rb")
  if not file then return end
  local text = file:read(most) or ""
  file:close()
  return text
end

-- Written beside its place and renamed. What fails here, Hyprland shows as a message.
local function save(folder, name, text)
  local path = folder .. name
  local file = io.open(path .. ".new", "w")
  if not file then
    os.execute("mkdir -p " .. o.shell_quote(folder))
    file = assert(io.open(path .. ".new", "w"))
  end
  local written = file:write(text)
  if file:close() and written and os.rename(path .. ".new", path) then return end
  os.remove(path .. ".new")
  error("cannot write " .. path, 0)
end

-- A message on the desktop, in the words of the scripts: each line is a name for entropy-i18n and what fills it in.
local function say(glyph, ...)
  local command = "entropy-notification-send -g " .. o.shell_quote(glyph)
  for _, line in ipairs({ ... }) do
    local words = {}
    for i, word in ipairs(line) do words[i] = o.shell_quote(word) end
    command = command .. ' "$(entropy-i18n ' .. table.concat(words, " ") .. ')"'
  end
  hl.exec_cmd(command)
end

-- ---- Gaps and the square window: a flag file for the next start, and the setting at once -------------------------------------

-- What each of the two flags changes.
local KEYS = {
  ["window-no-gaps"] = { "general.gaps_in", "general.gaps_out", "general.border_size", "decoration.rounding" },
  ["single-window-aspect-ratio"] = { "layout.single_window_aspect_ratio" },
}
local found, left = {}, {} -- the settings as a flag found them, and in words as they were left here

local function current(flag)
  local values, words = {}, {}
  for i, key in ipairs(KEYS[flag]) do
    local v = hl.get_config(key)
    words[i] = tostring(v)
    if type(v) ~= "number" and v ~= nil then
      words[i] = string.format("%s %s %s %s", v.top or v.x, v.right or v.y, v.bottom, v.left)
      v = v.top and { top = v.top, right = v.right, bottom = v.bottom, left = v.left } or { v.x, v.y }
    end
    values[key] = v
  end
  return values, table.concat(words, ", ")
end
local function note(flag) left[flag] = select(2, current(flag)) end

-- Run from its text, not with require or dofile: Hyprland watches those files, and would reload everything when one goes.
local function chunk(folder, flag)
  local path = folder .. flag .. ".lua"
  local text = assert(read(path, "a"), "Flag not found: " .. flag)
  return assert(load(text, "@" .. path)), text
end
-- At a start and a reload toggles.lua asks for the flags by these names, and for the layouts when it has read them all.
for flag in pairs(KEYS) do
  package.preload[flag] = function()
    local run = chunk(FLAGS, flag)
    found[flag] = current(flag)
    run()
    return true
  end
end
local layouts = package.preload["default.hypr.workspace-layouts"]
if layouts then
  package.preload["default.hypr.workspace-layouts"] = function(...)
    for flag in pairs(KEYS) do note(flag) end
    return layouts(...)
  end
end

-- Whoever changed these settings after that (the end of hyprland.lua, another program) is not known here. Then the flag file
-- changes and everything is read again, as the desktop does it.
function A.toggle(flag)
  assert(KEYS[flag], "no such flag")
  local path = FLAGS .. flag .. ".lua"
  local values, words = current(flag)
  local ours, on = left[flag] == words, not read(path, 1)
  if on then
    local run, text = chunk(SOURCES, flag)
    save(FLAGS, flag .. ".lua", text)
    if ours then
      found[flag] = values
      run()
    end
  else
    assert(os.remove(path))
    ours = ours and found[flag] ~= nil
    for key, value in pairs(ours and found[flag] or {}) do
      local group, name = key:match("^(%a+)%.(.+)$")
      hl.config({ [group] = { [name] = value } })
    end
    found[flag] = nil
  end
  if ours then note(flag) else hl.exec_cmd("hyprctl reload") end
  return on
end

function A.square()
  say("\u{f2d0}", { A.toggle("single-window-aspect-ratio") and "window.squareOn" or "window.squareOff" })
end

-- ---- One window -------------------------------------------------------------------------------------------------------------

local function act(dispatcher, arguments) hl.dispatch(hl.dsp.window[dispatcher](arguments)) end

-- Out of the layout, 1300 by 900 in the middle, on every workspace; and back to a tile or a loose window, as the tag
-- entropy-was says. What is full screen stays so, as with the other keys.
function A.pop()
  local window = hl.get_active_window()
  if window == nil or (window.fullscreen or 0) >= 2 then return end
  local desk = entropy.windows
  if window.pinned then
    local was = o.has_tag(window, "entropy-was:tile") and "tile" or o.has_tag(window, "entropy-was:loose") and "loose"
    local tiles = not desk or desk.tiled(window.workspace)
    local either = (window.workspace.id or 0) < 1 -- the scratchpad and its like take both kinds
    act("pin", { action = "off", window = window })
    if was ~= "loose" and (tiles or was and either) then act("float", { action = "off", window = window }) end
    for _, tag in ipairs({ "-pop", "-entropy-was:tile", "-entropy-was:loose" }) do act("tag", { tag = tag, window = window }) end
    return
  end
  local was = window.floating and "loose" or "tile"
  if desk and desk.zone_of(window) then desk.restore(window) end -- no longer maximized or snapped
  if window.fullscreen == 1 then act("fullscreen", { mode = "maximized", action = "unset", window = window }) end
  act("float", { action = "on", window = window })
  act("resize", { x = 1300, y = 900, window = window })
  act("center", { window = window })
  act("pin", { action = "on", window = window })
  act("alter_zorder", { mode = "top", window = window })
  for _, tag in ipairs({ "+pop", "-entropy-was:tile", "-entropy-was:loose", "+entropy-was:" .. was }) do act("tag", { tag = tag, window = window }) end
end

function A.tiled_full_screen()
  local window = hl.get_active_window()
  if window == nil then return end
  act("fullscreen_state", { internal = 0, client = window.fullscreen_client == 2 and 0 or 2, window = window })
end

-- "save" or "restore". The files are those of entropy-hyprland-window-width.
function A.width(what)
  local window = hl.get_active_window()
  if window == nil or window.workspace == nil then return end
  local name
  for _, value in ipairs({ window.class or "", window.initial_class or "", window.title or "" }) do
    if value ~= "" then name = value break end
  end
  if not name then return end
  local workspace = tostring(window.workspace.id or window.workspace.name) -- a special workspace has no number
  local folder, file = state .. "window-sizes/", ("workspace-" .. workspace .. "-" .. name):gsub("[/\n]", "_") .. ".width"
  local address = "address:" .. window.address
  local function width()
    local now = hl.get_window(address)
    return now and math.floor(now.size.x)
  end
  if what == "save" then
    save(folder, file, width() .. "\n")
    say("\u{f07e}", { "window.savedWidth", name, workspace }, { "window.restoreWidthHint" })
    return
  end
  local text = read(folder .. file, 32)
  if not text then
    say("\u{f07e}", { "window.noSavedWidth", name, workspace }, { "window.saveWidthHint" })
    return
  end
  local wanted = tonumber(text:match("^(%d%d?%d?%d?%d?)\n*$"))
  local now = width()
  if not wanted or now == wanted then return end
  local function by(x)
    act("resize", { x = x, y = 0, relative = true, window = window })
    return width()
  end
  -- A tile may grow when told to shrink: find out which way this one goes.
  local direction
  for _, probe in ipairs({ 10, -10 }) do
    local after = by(probe)
    if after and after ~= now then
      direction = (after - now) * probe > 0 and 1 or -1
      now = after
      break
    end
  end
  if not direction then return end
  for _ = 1, 6 do
    if now == wanted then return end
    local after = by((wanted - now) * direction)
    if not after or after == now then return end
    now = after
  end
end

-- ---- The keys, with the usual words ----------------------------------------------------------------------------------------

if _G.entropy_default_bindings == false then return end

local function key(keys, description, expression)
  local run = load("return function() " .. expression .. " end")()
  o.bind_expressions[run] = "function() " .. expression .. " end" -- the list of keys runs these words
  o.rebind(keys, description, run)
end

key("SUPER + SHIFT + BACKSPACE", "Toggle window gaps", 'entropy.actions.toggle("window-no-gaps")')
key("SUPER + CTRL + BACKSPACE", "Toggle single-window square aspect", "entropy.actions.square()")
key("SUPER + O", "Pop window out (float & pin)", "entropy.actions.pop()")
key("SUPER + CTRL + F", "Tiled full screen", "entropy.actions.tiled_full_screen()")
key("SUPER + ALT + Home", "Save window width", 'entropy.actions.width("save")')
key("SUPER + Home", "Restore window width", 'entropy.actions.width("restore")')
