-- Keys. Super alone opens and closes the start menu; releasing Super after another shortcut does not.
o.bind("SUPER + SUPER_L", "Start menu", { panel = "entropy.start" }, { release = true })
for _, keys in ipairs({ "SUPER + E", "SUPER + SHIFT + F" }) do
  o.rebind(keys, "File manager", o.cmd_present("dolphin") and o.launch("dolphin") or { entropy = "files" })
end
o.bind("SUPER + CTRL + G", "Game launcher", "uwsm-app -- steam")

o.rebind("SUPER + SHIFT + Z", "Checkpoints", { panel = "entropy.reverse" })
o.rebind("SUPER + SHIFT + G", "GPU", { panel = "entropy.gpu" })
o.rebind("SUPER + SHIFT + A", "Running agents", { panel = "entropy.agents" })

-- Keyboards on a desk have no keys for the brightness: Super with the volume keys, or with F5 and F6.
for _, keys in ipairs({ "SUPER + XF86AudioRaiseVolume", "SUPER + F6" }) do
  o.bind(keys, "Brightness up", { brightness = "raise" }, { locked = true, repeating = true })
end
for _, keys in ipairs({ "SUPER + XF86AudioLowerVolume", "SUPER + F5" }) do
  o.bind(keys, "Brightness down", { brightness = "lower" }, { locked = true, repeating = true })
end

-- The usual words, where ours differ.
o.rebind("SUPER + SPACE", "Menu", { menu = "root" })
o.rebind("SUPER + ESCAPE", "Leave", { menu = "system" })
o.rebind("CTRL + ALT + DELETE", "Leave", { menu = "system" })
o.rebind("SUPER + K", "Keys", { menu = "learn.keybindings" })
o.rebind("SUPER + SHIFT + SPACE", "Hide or show the bar", "entropy-toggle-bar")
o.rebind("SUPER + SHIFT + T", "Processes", { tui = "btop" })

-- Keys of programs, widgets and hardware that are not here.
hl.unbind("SUPER + ALT + K")
hl.unbind("SUPER + CTRL + K")
hl.unbind("SUPER + CTRL + ALT + E")
hl.unbind("SUPER + CTRL + ALT + W")
hl.unbind("SUPER + CTRL + H")
local function battery()
  for i = 0, 2 do
    local file = io.open("/sys/class/power_supply/BAT" .. i .. "/type")
    if file then file:close() return true end
  end
end
if not battery() then
  for _, keys in ipairs({ "P", "ALT + B", "Delete", "ALT + Delete" }) do hl.unbind("SUPER + CTRL + " .. keys) end
end

-- ---- Windows, as in KDE (20-windows.lua) ----------------------------------------------------------------------------------------
-- The list of keys can run these too: it is given the words to say to Hyprland.
local function window_key(keys, description, expression)
  local act = load("return function() " .. expression .. " end")()
  o.bind_expressions[act] = "function() " .. expression .. " end"
  o.rebind(keys, description, act)
end
local function window_does(name) return "entropy.windows." .. name .. "(hl.get_active_window())" end

-- On a workspace that tiles, the arrows go to the tile on that side.
window_key("SUPER + LEFT", "Window to the left half", 'entropy.windows.arrow("left")')
window_key("SUPER + RIGHT", "Window to the right half", 'entropy.windows.arrow("right")')
window_key("SUPER + UP", "Maximize window", 'entropy.windows.arrow("up")')
window_key("SUPER + DOWN", "Restore window, then minimize it", 'entropy.windows.arrow("down")')
window_key("SUPER + Page_Up", "Maximize or restore window", window_does("maximize"))
window_key("SUPER + Page_Down", "Minimize window", window_does("minimize"))
window_key("SUPER + ALT + F", "Maximize or restore window", window_does("maximize"))
window_key("SUPER + M", "Minimize window", window_does("minimize"))
window_key("SUPER + D", "Show the desktop, and bring everything back", "entropy.windows.show_desk()")
window_key("ALT + F3", "Window menu", "entropy.windows.menu()")
o.bind("ALT + F4", "Close window", hl.dsp.window.close())
-- As on a KDE desktop, beside Super + Return.
o.bind("CTRL + ALT + T", "Terminal", o.launch_terminal())
o.rebind("SUPER + PRINT", "Color picker", "entropy-capture color")
window_key("ALT + TAB", "Next window", "entropy.windows.switch(1)")
window_key("ALT + SHIFT + TAB", "Previous window", "entropy.windows.switch(-1)")

-- Super + L locks, as on KDE and Windows; Super + Ctrl + L still does as well.
o.rebind("SUPER + L", "Lock", "entropy-system-lock")
window_key("SUPER + ALT + L", "Next layout for this workspace: windows, tiles, columns", 'entropy.windows.layout("next")')
window_key("XF86Display", "Next layout for this workspace", 'entropy.windows.layout("next")')

-- The focus goes that way. On a workspace that tiles, these move a tile into
-- the group on that side.
for _, side in ipairs({ { "LEFT", "on the left" }, { "RIGHT", "on the right" }, { "UP", "above" }, { "DOWN", "below" } }) do
  window_key("SUPER + ALT + " .. side[1], "Focus the window " .. side[2] .. ", or group a tile with it",
    'entropy.windows.beside("' .. side[1]:lower() .. '")')
end
