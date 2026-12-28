-- Author: etonedemid
-- "Hyprland --verify-config" reads the settings with no desktop around them, and ends with a crash at the first timer, order
-- to a window, or plugin. While it does, those do nothing, so that a mistake in the settings is all it can find.
local me = io.open("/proc/self/cmdline", "rb")
local how = me and me:read("a") or ""
if me then me:close() end
if not how:find("--verify-config", 1, true) then return end

local function nothing() end
local timer = setmetatable({}, { __index = function() return nothing end })
hl.timer = function() return timer end
hl.dispatch = nothing
hl.plugin.load = nothing
