-- Alt + Tab, the window menu, and what their rows do. The shell draws both (plugins/entropy-switch) and is told by events;
-- the keys are handled here, so that a quick Alt + Tab goes to the window before without waiting for a picture.
local M = entropy.windows
local HOLD = 120 -- ms Alt has to be held before the list shows
local MAP = "entropy-switch"

local function say(...) hl.dispatch(hl.dsp.event("entropy-switch " .. table.concat({ ... }, " "))) end

-- ---- Alt + Tab ----------------------------------------------------------------------------------------------------------------

local open -- while Alt is held: list of addresses, the cursor's row, whether it is on the screen

local function by_use(a, b) return a.focus_history_id < b.focus_history_id end

-- What is on this workspace, the window used last first. Minimized ones come after that, in the same order; but many games
-- minimize themselves as soon as another window has the keyboard, so what is full screen counts as if it were still here.
local function windows()
  local front, special, here, away = hl.get_active_workspace(), hl.get_active_special_workspace(), {}, {}
  for _, window in ipairs(hl.get_windows()) do
    local id = window.workspace and window.workspace.name
    if window.mapped and not window.hidden then
      if M.minimized(window) and (window.fullscreen or 0) < 2 then away[#away + 1] = window
      elseif M.minimized(window) or window.pinned or front and id == front.name or special and id == special.name then here[#here + 1] = window end
    end
  end
  table.sort(here, by_use)
  table.sort(away, by_use)
  for _, window in ipairs(away) do here[#here + 1] = window end
  return here
end

local function keyboard()
  for _, device in ipairs(hl.get_devices()) do
    if device.type == "keyboard" and device.main then return device.active_layout_index end
  end
end

-- The language before Alt or Shift went down: Alt + Shift + Tab has changed it by the time the Tab comes.
local language
local SHIFTERS = { [64] = true, [108] = true, [50] = true, [62] = true }
hl.on("input.keyboard.key", function(code, _, state)
  if state ~= 1 or not SHIFTERS[code] then return end
  for _, key in ipairs({ "Alt_L", "Alt_R", "Shift_L", "Shift_R" }) do
    if hl.is_key_down(key) then return end
  end
  language = keyboard()
end)

local function alt_is_down() return hl.is_key_down("Alt_L") or hl.is_key_down("Alt_R") end

local function show() say("show", open.at, table.concat(open.list, ",")) end

-- Alt is up: go there. With `stay`, everything is as it was.
function M.switch_end(stay)
  local it = open
  if it == nil then return end
  open = nil
  it.timer:set_enabled(false)
  it.keys:remove()
  hl.dispatch(hl.dsp.submap("reset"))
  if it.shown then say("hide") end
  -- Alt + Shift + Tab is Alt + Shift too, which changes the keyboard's language.
  if it.layout and keyboard() ~= it.layout then hl.exec_cmd("hyprctl switchxkblayout all " .. it.layout) end
  local window = not stay and hl.get_window("address:" .. (it.list[it.at] or ""))
  if window then M.focus(window) end
end

function M.switch(step)
  if open == nil then
    local list, active = {}, hl.get_active_window()
    for _, window in ipairs(windows()) do list[#list + 1] = window.address end
    if #list == 0 then return end
    open = { list = list, at = active and active.address == list[1] and 1 or step > 0 and 0 or 1, layout = language }
    open.keys = hl.on("input.keyboard.key", function(_, _, state)
      if state == 0 then hl.timer(function() if open and not alt_is_down() then M.switch_end() end end, { type = "oneshot", timeout = 1 }) end
    end)
    open.timer = hl.timer(function()
      if open then open.shown = true; show() end
    end, { type = "oneshot", timeout = HOLD })
    hl.dispatch(hl.dsp.submap(MAP))
  end
  open.at = (open.at - 1 + step) % #open.list + 1
  if open.shown then say("at", open.at) end
  if not alt_is_down() then M.switch_end() end -- called without the key: just the next window
end

-- The pointer is on that row.
function M.switch_to(row)
  if open and open.list[row] then
    open.at = row
    say("at", row)
  end
end

hl.on("window.close", function(window)
  if open == nil then return end
  for row, address in ipairs(open.list) do
    if address == window.address then
      table.remove(open.list, row)
      if row < open.at or open.at > #open.list then open.at = open.at - 1 end
      if #open.list == 0 then M.switch_end(true) elseif open.shown then show() end
      return
    end
  end
end)

-- Everything else is swallowed: what is typed with Alt held is not meant for the window behind the list.
hl.define_submap(MAP, function()
  local function key(keys, act) hl.bind(keys, act, { repeating = true }) end
  key("ALT + TAB", function() M.switch(1) end)
  key("ALT + SHIFT + TAB", function() M.switch(-1) end)
  key("ALT + DOWN", function() M.switch(1) end)
  key("ALT + UP", function() M.switch(-1) end)
  key("ALT + ESCAPE", function() M.switch_end(true) end)
  key("ALT + RETURN", function() M.switch_end() end)
  hl.bind("catchall", hl.dsp.no_op())
end)
if hl.get_current_submap() == MAP then hl.dispatch(hl.dsp.submap("reset")) end
hl.on("config.unload", function() M.switch_end(true) end)

-- ---- The window menu -----------------------------------------------------------------------------------------------------------

-- What the rows of the menu do; the shell calls entropy.windows.act("0x...", "minimize").
local acts = {
  minimize = M.minimize,
  restore = M.focus,
  maximize = function(window) M.maximize(window) end,
  full = function(window)
    M.focus(window)
    hl.dispatch(hl.dsp.window.fullscreen({ mode = "fullscreen", action = "toggle", window = window }))
  end,
  above = function(window)
    hl.dispatch(hl.dsp.window.tag({ tag = "entropy-above", window = window })) -- without a sign, a tag is put on or taken off
    M.raise(window)
  end,
  everywhere = function(window) hl.dispatch(hl.dsp.window.pin({ action = "toggle", window = window })) end,
  tile = function() M.layout(M.tiled() and "floating" or "dwindle") end,
  close = function(window) hl.dispatch(hl.dsp.window.close({ window = window })) end,
  kill = function(window) hl.dispatch(hl.dsp.window.kill({ window = window })) end,
}

function M.act(address, what, number)
  local window = hl.get_window("address:" .. address)
  if window == nil then return end
  if what == "to" then
    M.send(window, number)
  elseif acts[what] then acts[what](window) end
end

-- To this monitor's workspace 1 to 10, without going there.
function M.send(window, number)
  if window.monitor == nil then return end
  local active, from = window.active, window.workspace
  if window.pinned then hl.dispatch(hl.dsp.window.pin({ action = "off", window = window })) end
  local id = o.workspaces.workspace_id(window.monitor, number)
  hl.dispatch(hl.dsp.window.move({ workspace = tostring(id), follow = false, window = window }))
  if active and from and from.id ~= id then M.focus_latest(from) end
end

-- At the pointer, or without one below the window's own title bar.
function M.menu(window, at)
  window = window or hl.get_active_window()
  if window == nil then return end
  if at == nil then
    local frame = M.frame_of(window)
    at = { x = frame.x + 2, y = frame.y + 30 }
  end
  local state = {}
  local function add(name, is) if is then state[#state + 1] = name end end
  add("named", at.named)
  add("minimized", M.minimized(window))
  add("max", M.zone_of(window) == "max" or window.fullscreen == 1)
  add("full", (window.fullscreen or 0) >= 2)
  add("above", o.has_tag(window, "entropy-above"))
  add("everywhere", window.pinned)
  add("floats", window.floating)
  add("tiled", M.tiled())
  local slot = window.workspace and window.workspace.id and window.workspace.id > 0 and (window.workspace.id - 1) % 10 + 1 or 0
  say("menu", window.address, math.floor(at.x), math.floor(at.y), slot, table.concat(state, ","))
end
