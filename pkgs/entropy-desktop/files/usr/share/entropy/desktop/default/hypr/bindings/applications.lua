local keyboard = require("default.hypr.keyboard")

-- Essential application bindings.
o.bind("SUPER + RETURN", "Terminal", o.launch_terminal())
o.bind("SUPER + SHIFT + RETURN", "Browser", { entropy = "browser" })
o.bind("SUPER + SHIFT + F", "File manager", { entropy = "files" })
o.bind("SUPER + ALT + SHIFT + F", "File manager (cwd)", { entropy = "files-cwd" })
o.bind("SUPER + SHIFT + B", "Browser", { entropy = "browser" })
o.bind("SUPER + SHIFT + ALT + B", "Browser (private)", { entropy = "browser --private" })
o.bind("SUPER + SHIFT + N", "Editor", { entropy = "editor" })

if o.preinstalled_bindings_enabled() then
  -- Bindings for preinstalled Entropy applications, TUIs, and web apps.
  o.bind("SUPER + ALT + RETURN", "Tmux", { entropy = "terminal-tmux" })
  o.bind("SUPER + CTRL + RETURN", "Herdr", { entropy = "terminal-herdr" })
  o.bind("SUPER + SHIFT + ALT + M", "Music TUI", { tui = "cliamp", focus = true })
  if o.cmd_present("lazydocker") then
    o.bind("SUPER + SHIFT + D", "Docker", { tui = "entropy-launch-docker-tui" })
  end
  o.bind("SUPER + SHIFT + O", "Obsidian", { launch = "obsidian", focus = "^obsidian$" })
  o.bind("SUPER + SHIFT + " .. keyboard.key("SLASH"), "Passwords", { entropy = "1password" })

  -- Hotkeys for apps and web apps whose services depend on the region
  -- (docs/regions.md).
  require("default.hypr.require_optional").module("default.hypr.bindings.regions." .. o.region())
end
