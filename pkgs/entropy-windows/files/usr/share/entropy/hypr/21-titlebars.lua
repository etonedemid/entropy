-- Title bars: a Hyprland plugin of our own (/usr/lib/entropy/windows, see docs/windows.md).
-- It is loaded only when it was built for exactly the Hyprland that runs. Two desktops that end within a minute, one after
-- the other, leave it out until the computer starts again; three in a row leave it out for good, whatever ended them: a
-- power cut looks the same as a computer that froze. Without it windows have no bars, and Super with the mouse still moves them.
local home = "/usr/lib/entropy/windows"
local trial_file = (os.getenv("XDG_STATE_HOME") or (os.getenv("HOME") .. "/.local/state")) .. "/entropy/titlebars"

local function lines(path)
  local found, file = {}, io.open(path)
  if file then
    for line in file:lines() do found[#found + 1] = line end
    file:close()
  end
  return found
end

-- Hyprland --verify-config reads this file too. It is no desktop: whoever asks for it in a running one must leave no note.
local checking = table.concat(lines("/proc/self/cmdline"), "\n"):find("--verify-config", 1, true) ~= nil

local signature = os.getenv("HYPRLAND_INSTANCE_SIGNATURE") or ""
local boot = lines("/proc/sys/kernel/random/boot_id")[1] or ""
local desktop = signature .. " " .. boot
local built = lines(home .. "/built-for")
local fits, made = built[1] or "", built[2] or ""

-- The first line is the build that is on trial, the others are desktops that began with it and have not lived a minute.
local trial = lines(trial_file)
if trial[1] ~= made then trial = { made } end

local function stopped_too_often()
  local here = 0
  for i = 2, #trial do
    if trial[i] == desktop then return false end          -- the same desktop reads its settings again
    if boot ~= "" and trial[i]:sub(-#boot) == boot then here = here + 1 end
  end
  return here >= 2 or #trial > 3
end

local function remember()
  local file = io.open(trial_file, "w")
  if not file then
    os.execute("mkdir -p '" .. trial_file:match("^(.*)/") .. "'")
    file = io.open(trial_file, "w")
  end
  if file then file:write(table.concat(trial, "\n"), "\n"); file:close() end
end

local why
local switch = io.open(trial_file .. ".off") -- entropy-windows bars off
if switch then switch:close() end
if not switch and not hl.plugin.entropy_windows then
  if fits:match("^%x+") ~= signature:match("^%x+") then
    why = "No title bars until the next update"
  elseif stopped_too_often() then
    why = "No title bars: the desktop kept stopping with them. To try again: entropy-windows bars on"
  elseif trial[#trial] ~= desktop and not checking then
    trial[#trial + 1] = desktop
    remember()
  end
end

if switch then return end
if not why then
  hl.plugin.load(home .. "/entropy-windows.so")
  local function fine() os.remove(trial_file) end
  if trial[#trial] == desktop then hl.timer(fine, { type = "oneshot", timeout = 60000 }) end
  hl.on("hyprland.shutdown", fine)
else
  hl.on("hyprland.start", function()
    hl.dispatch(hl.dsp.exec_cmd("sleep 5; notify-send -a Entropy '" .. why .. "'"))
  end)
end
