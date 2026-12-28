# Hyprland Configuration

Read this before changing keybindings, monitors, window rules, or any other
Hyprland (window manager) configuration.

Entropy configures Hyprland in Lua. User files are loaded after Entropy's
defaults, so overrides go here:

```
~/.config/hypr/
├── hyprland.lua       # Main config (loads Entropy defaults, then user files)
├── bindings.lua       # Keybindings
├── monitors.lua       # Display configuration
├── input.lua          # Keyboard/mouse settings
├── looknfeel.lua      # Appearance (gaps, borders, animations)
├── autostart.lua      # Startup applications
├── hyprsunset.conf    # Night light / blue light filter
└── xdph.conf          # Screen sharing / desktop portal
```

**Key behaviors (the `.lua` files):**
- Hyprland auto-reloads on config save (no restart needed for most changes)
- Use `hyprctl reload` to force reload
- After ANY Hyprland Lua config change, validate with `hyprctl reload` followed by `hyprctl configerrors`
- If `hyprctl configerrors` reports errors, address them and rerun validation until clean or until a real blocker is identified
- Use `entropy refresh hyprland` to reset the Lua config files to defaults

The two `.conf` files are read by separate processes, so `hyprctl` neither
applies nor validates them:
- `hyprsunset.conf` (night light): apply changes with `entropy restart hyprsunset`; reset with `entropy refresh hyprsunset`
- `xdph.conf` (screen-sharing portal): applies when the portal restarts, e.g. on next login

## Keybindings

Edit `~/.config/hypr/bindings.lua`. The defaults it loads live in `$ENTROPY_PATH/default/hypr/bindings/*.lua` and are the best examples. Format:
```lua
o.bind("SUPER + SHIFT + R", "SSH", "xdg-terminal-exec -e ssh your-server")  -- a plain command; xdg-terminal-exec opens the default terminal
o.bind("SUPER + SHIFT + B", "Browser", { entropy = "browser" })     -- runs entropy-launch-browser (the default browser)
o.bind("SUPER + SHIFT + O", "Obsidian", { launch = "obsidian" })    -- launch wraps with uwsm-app
o.bind("SUPER + SHIFT + O", "Obsidian", { launch = "obsidian", focus = "^obsidian$" })  -- focus the window if it's already open
o.bind("SUPER + SHIFT + W", "Arch wiki", "entropy-launch-browser https://wiki.archlinux.org")  -- a page, in the ordinary browser
o.bind("SUPER + SHIFT + D", "Docker", { tui = "lazydocker" })       -- run a TUI in the default terminal (add focus = true to reuse its window)
o.bind("SUPER + M", "Theme menu", { menu = "theme" })              -- toggle an Entropy menu route
o.bind("SUPER + N", "Network", { panel = "entropy.network" })      -- toggle a shell panel
```

Entropy has no web apps: a page opens in the browser, and what the user wants as an app is a native program. `{ webapp = ... }` still works for a user who asks for exactly that; never suggest it.

Launch the user's chosen defaults through `{ entropy = "browser" }`, `{ entropy = "editor" }` and `o.launch_terminal()` rather than naming an app, so the binding follows `entropy default ...` (see [`apps.md`](apps.md)). `{ entropy = "files" }` always opens Dolphin, whatever `inode/directory` is set to; to bind another file manager, name it with `{ launch = ... }`.

Prefer `{ menu = ... }` and `{ panel = ... }` over running `entropy-menu toggle ...` or `entropy-shell shell toggle ...` as a command. Routes and panels listed in `$ENTROPY_PATH/default/entropy/shortcuts` go straight to the running shell as Hyprland global shortcuts, with no process started on each press; any other route or panel still works, through the command.

View current bindings: `entropy menu keybindings --print`

**IMPORTANT: When re-binding an existing key:**

1. First check existing bindings: `entropy menu keybindings --print`
2. If the key is already bound, use `o.rebind(...)` to remove the existing binding and add its replacement. It takes the same arguments as `o.bind(...)`.
3. Inform the user what the key was previously bound to

Example - rebinding SUPER+F (which is bound to fullscreen by default):
```lua
-- Replace SUPER+F (was: fullscreen) with the file manager.
o.rebind("SUPER + F", "File manager", { entropy = "files" })
```

Tell the user which action was replaced. Use `hl.unbind(...)` to remove a binding without replacing it. The bindings for apps that Entropy does not bring (Obsidian, Signal, Spotify and so on) are off: `entropy_preinstalled_bindings = false` in `~/.config/hypr/hyprland.lua` does that (above the `require("default.hypr.entropy")` line, or it's read too late); `entropy_default_bindings = false` there drops every binding that comes with the desktop.

## Look and Feel

Common appearance changes have commands, which save the choice so `looknfeel.lua` needn't be edited:

```bash
entropy hyprland corners [theme|sharp|rounded]                 # Window corners
entropy hyprland window transparency [opaque|transparent|glassy]
entropy hyprland window gaps toggle                            # No gaps <-> default gaps
entropy hyprland workspace layout default [dwindle|floating|scrolling]
entropy toggle fullscreen-desktop                              # Hide the bar and remove gaps together
entropy toggle animations                                      # Animations, blur and shadows off (slow GPUs)
```

For anything else (gap sizes, border width and colors, blur strength, animation curves), edit `~/.config/hypr/looknfeel.lua`.

## Keyboard, Mouse, and Touchpad

Keyboard layouts, repeat rate, mouse sensitivity, and touchpad behavior go in `~/.config/hypr/input.lua`; it ships with commented examples:

```lua
hl.config({
  input = {
    kb_layout = "us,dk",
    kb_options = "entropy:shift_caps_compose,grp:alts_toggle",  -- Left Alt + Right Alt switches layouts
    touchpad = { natural_scroll = true },
  },
})
```

- `entropy setup keyboard` picks the layouts interactively, and `entropy setup input [mozc|hangul|pinyin|chewing|cangjie5]` adds a Japanese, Korean or Chinese input method (fcitx5, configured in `~/.config/fcitx5/`).
- Compose sequences go in `~/.XCompose`; apply with `entropy restart xcompose`.
- `entropy device keyboard toprow [mediakeys|fnkeys]` picks what the top row sends; `entropy device touchpad|touchscreen [on|off|toggle]` turns those off.
- To drop Entropy's touchpad gestures, uncomment `entropy_default_gestures = false` in `~/.config/hypr/hyprland.lua`, above the line that loads Entropy's defaults.

## Display/Monitors

Set a monitor's scale, resolution and position with the commands the monitor panel uses. They apply at once and save the choice for that physical monitor in `~/.local/state/entropy/monitors/settings`, which wins over `monitors.lua`:
```bash
entropy hyprland monitor scaling --monitor DP-1 1.6
entropy hyprland monitor resolution --monitor DP-1 3840x2160@60
entropy hyprland monitor rotate --monitor DP-1 90
entropy-hyprland-monitor-layout eDP-1=0x0 DP-1=1280x0   # logical pixels, after scale
entropy hyprland monitor internal [on|off|toggle]      # The laptop's own display
entropy hyprland monitor internal mirror [on|off|toggle]  # Mirror it to every external monitor
entropy display text size [9-20|reset]                 # Scale text in the shell, GTK apps and terminals together
```

Edit `~/.config/hypr/monitors.lua` only for what those don't cover: a mode the monitor panel doesn't offer (it already sets resolution, refresh rate and rotation), keeping a monitor off (`disabled = true`), 10-bit color, variable refresh rate, the default scale for monitors without a choice, or `GDK_SCALE`. The file ships with commented examples. If the user wants that file alone to set their monitors, overriding the monitor panel, add `entropy_monitor_panel_settings = false` to it. Format:
```lua
hl.monitor({ output = "DP-2", mode = "2560x1440@144", position = "auto", scale = 1.5 })
```

List monitors and supported modes: `hyprctl monitors all`

## Window Rules

**CRITICAL: Hyprland window rules syntax changes frequently between versions.**

Before writing ANY window rules, you MUST fetch the current documentation from the official Hyprland wiki:
- https://wiki.hypr.land/Configuring/Basics/Window-Rules/

DO NOT rely on cached or memorized window rule syntax. The format has changed multiple times and using outdated syntax will cause errors or unexpected behavior.

Window rules go in `~/.config/hypr/hyprland.lua` or a required Lua module. Prefer Entropy's `o.window(match, rules)` helper — see examples in `$ENTROPY_PATH/default/hypr/windows.lua`.
