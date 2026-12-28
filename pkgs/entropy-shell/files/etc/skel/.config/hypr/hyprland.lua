-- Learn how to configure Hyprland: https://wiki.hypr.land/Configuring/Start/

-- Entropy's bootstrap keeps path setup out of this user config.
dofile((os.getenv("ENTROPY_PATH") or "/usr/share/entropy/desktop") .. "/default/hypr/bootstrap.lua")

-- Disable all Entropy default bindings. Add your own in hypr/bindings.lua.
-- entropy_default_bindings = false
--
-- Keys for programs that Entropy does not have (Obsidian, 1Password ...) stay off.
entropy_preinstalled_bindings = false
--
-- Disable Entropy's default touchpad gestures. Add your own in hypr/input.lua.
-- entropy_default_gestures = false

-- Load Entropy defaults.
require("default.hypr.entropy")

-- Entropy's own defaults, one file to a subject in /usr/share/entropy/hypr. Your files below win over them.
-- A mistake in one of them is reported after the rest has loaded.
local entropy_mistakes = {}
local entropy_files = io.popen("ls /usr/share/entropy/hypr/*.lua 2>/dev/null")
if entropy_files then
  for file in entropy_files:lines() do
    local ok, mistake = pcall(dofile, file)
    if not ok then table.insert(entropy_mistakes, mistake) end
  end
  entropy_files:close()
end

-- Put your personal overrides in these files.
require("hypr.monitors")
require("hypr.input")
require("hypr.bindings")
require("hypr.looknfeel")
require("hypr.autostart")

-- Toggle config flags dynamically.
require("default.hypr.toggles")

-- Add any other personal Hyprland configuration below.
-- o.window("qemu", { workspace = "5" })

if #entropy_mistakes > 0 then error(table.concat(entropy_mistakes, "\n"), 0) end
