---
name: entropy
description: >
  REQUIRED for end-user customization of this desktop (Entropy), and when editing ANY file in ~/.config/
  (hypr, entropy, alacritty, foot, kitty, ghostty). Triggers: Hyprland, keybindings, monitors, window
  rules, gaps, borders, blur, opacity, animations, workspaces, the bar, dock and widgets, themes, fonts,
  backgrounds, terminal config, default apps (browser, terminal, editor), installing software,
  environment variables, keyboard layouts, language, power profiles, night light, idle, lock screen,
  screenshots, screen recording, reminders, and user-facing entropy commands. Not for Entropy source
  development. Making a new theme, shell plugin, or app follows
  entropy-make-theme, entropy-make-plugin, or entropy-make-app instead.
---

# The desktop of Entropy

This computer runs Entropy: an Arch system with CachyOS's packages and a desktop of its own. Guides for other desktops do not fit it.

`/etc/claude-code/CLAUDE.md` (the same text: `/usr/share/entropy/agents/AGENTS.md`) holds the rules of this computer. Where it and this guide disagree, it wins.

| For | Use |
|---|---|
| Updates | `entropy update`: tries the upgrade on a copy first. Never `pacman -Sy PACKAGE` |
| Going back | `entropy reverse` (files, folders, the system) |
| Something is wrong | `entropy doctor`, `entropy status` |
| Start-up, other systems | `entropy boot`, `sudo entropy-uki status`. There is no boot menu |
| Sets of programs | `entropy kit` |
| Signing in by itself | `entropy login` |

This skill is for end-user customization on installed systems.
It is not for contributing to Entropy source code.

## Topic Guides

Deeper instructions for common areas live next to this file. Read the
matching guide before starting:

- [`hyprland.md`](hyprland.md) - keybindings, monitors, window look and feel, keyboard and touchpad, window rules
- [`shell.md`](shell.md) - the Entropy shell: bar layout, dock, built-in widgets, idle behavior
- [`theming.md`](theming.md) - switching and tweaking themes, backgrounds, fonts, icons, and the boot screen
- [`apps.md`](apps.md) - default apps, TUI launchers, installing and removing software
- [`system.md`](system.md) - environment variables, toggles, language, power, network, audio, security, updates
- [`hooks.md`](hooks.md) - automation hooks that run on system events
- [`capture.md`](capture.md) - screenshots, screen recordings, OCR and QR capture, and file sharing

Making something new has a skill of its own: `entropy-make-theme`, `entropy-make-plugin`, and `entropy-make-app`.

## Critical Safety Rules

For privileged commands, follow the Privilege Escalation rules below: `sudo` when a terminal is available for the password prompt, `pkexec` with a reason for its dialog when it is not. Do not wrap commands that already manage privilege elevation themselves.

**For end-user customization tasks, NEVER modify anything in `/usr/share/entropy/desktop/`** - but READING is safe and encouraged.

This directory belongs to Entropy's packages. Any local changes will be
overwritten on the next `entropy update`.

```
/usr/share/entropy/desktop/     # READ-ONLY - NEVER EDIT (reading is OK)
├── bin/                    # Command source (packaged binaries are on PATH)
├── config/                 # Default config templates
├── themes/                 # Stock themes
├── default/                # System defaults
├── shell/                  # Entropy shell source and defaults
└── setup/                  # Parts of the system's setup
```

**Reading `/usr/share/entropy/desktop/` is SAFE and useful** - do it freely to:
- Understand how entropy commands work: `entropy theme set --help` or `cat $(which entropy-theme-set)`
- See default configs before customizing: `cat "$ENTROPY_PATH/config/entropy/shell.json"`
- Check stock theme files to copy for customization
- Reference default hyprland settings: `cat /usr/share/entropy/desktop/default/hypr/*`

**Always use these safe locations instead:**
- `~/.config/` - User configuration (safe to edit)
- `~/.config/entropy/themes/<custom-name>/` - Custom themes
- `~/.config/entropy/hooks/` - Custom automation hooks

If the request is to develop Entropy itself, this skill is out of scope. Follow repository development instructions instead of this skill.

## Privilege Escalation

For an interactive script or command run in a visible terminal, use `sudo` for
privileged work. Entropy may grant passwordless `sudo` access to particular
commands, and the terminal is the appropriate place to request a password
when one is needed.

Use `pkexec` only when the caller cannot interact with a terminal or cannot
enter a password there, such as a command launched by an agent or a graphical
background process. Do not replace `sudo` with `pkexec` merely because a
command changes system state.

The one exception is installing an app Entropy curates (a coding agent, `gh`,
an AI desktop app): use `entropy-pkg-add-curated`,
from a terminal or not. Its polkit action is what lets the machine's own
session install without a password while SSH still asks, which `sudo` can't
tell apart.

When you run `pkexec` yourself, give the password dialog a reason. Without one, the dialog shows who is asking (when it can tell) and the command, shortened once the command gets long. That tells the person what will run, but not why. Set the reason directly before `pkexec`, in the same shell command, using one array for both:

```bash
cmd=(install -d -m 0755 /etc/myapp)
entropy-shell -q entropy.polkit expect "${cmd[*]}" "Claude needs a system configuration directory for MyApp"
pkexec "${cmd[@]}"
```

The reason appears only on a prompt whose command line matches the one you gave it. That is the command after `pkexec`, with each argument joined by single spaces. A bare program name also matches the full path pkexec finds for it. Keep `pkexec`'s own options out of the array (`pkexec --user postgres "${cmd[@]}"`), because they are not part of the command line. The array keeps the two in step. Typing the command twice may not match, because globs, `$` and quoting expand differently inside a string. If they don't match, nothing fails: the dialog just has no reason. The reason replaces the line that names who is asking, and it is shown on a single line, so name yourself and keep it short. Your command still appears on its own line beneath the reason, so don't repeat it. A reason is used once, by the next matching prompt within a minute, and only the latest one is kept. Give each `pkexec` its own reason, and run them one at a time.

## System Architecture

The desktop is built on:

| Component | Purpose | Config Location |
|-----------|---------|-----------------|
| **Arch Linux** with CachyOS packages | Base OS | `/etc/`, `~/.config/` |
| **Hyprland** | Wayland compositor/WM | `~/.config/hypr/` |
| **Entropy shell** | Bar, dock, notifications, panels, OSD (Quickshell) | `~/.config/entropy/shell.json` |
| **Launcher/menus** | Quickshell menu | `~/.config/entropy/extensions/entropy-menu.jsonc` |
| **foot** (default); others can be installed | Terminals | `~/.config/<terminal>/` |
| **UWSM** | Session and its environment | `~/.config/uwsm/env.d/` |

Which programs open what: [`apps.md`](apps.md).

## Command Discovery

Entropy ships a single `entropy` CLI that dispatches to all `entropy-*` binaries via `entropy <group> <action>`. Always prefer this form — it is self-documenting and stable. The underlying `entropy-*` binaries still exist on `PATH` and remain safe to read for source. The one exception is diagnostics: run `entropy-debug --no-sudo --print` directly. On a package install it lives outside the directory the `entropy` router searches, so `entropy debug` can fail there with "Unknown Entropy command".

```bash
# List every documented command and its summary (--all includes hidden commands)
entropy commands

# Show the commands inside a group
entropy theme --help
entropy refresh --help
entropy restart --help

# Show help for a specific command (does not execute it)
entropy theme set --help

# Machine-readable listing (binary, route, summary, args, aliases)
entropy commands --json

# Read a command's source to understand it
cat $(which entropy-theme-set)
```

### Command Groups

Run `entropy --help` for the full list. The most common groups:

| Group | Purpose | Example |
|-------|---------|---------|
| `entropy default` | Default browser, terminal, editor, dictation, agent | `entropy default browser firefox` |
| `entropy refresh` | Reset config to defaults (backs up first) | `entropy refresh shell` |
| `entropy restart` | Restart a service/app | `entropy restart shell` |
| `entropy toggle` | Toggle feature on/off | `entropy toggle idle` |
| `entropy theme` | Theme and background | `entropy theme set <name>` |
| `entropy font` / `icons` | Monospace font, app icon set | `entropy font set <name>` |
| `entropy bar` / `dock` | Bar and dock layout | `entropy bar position bottom` |
| `entropy hyprland` | Windows, monitors, layouts | `entropy hyprland monitor scaling --monitor DP-1 1.5` |
| `entropy display` | Text scaling everywhere | `entropy display text size 14` |
| `entropy device` | Touchpad, touchscreen, keyboard top row | `entropy device touchpad off` |
| `entropy plugin` | Manage/clone shell plugins | `entropy plugin clone entropy.clock` |
| `entropy hook` | Install automation hooks | `entropy hook install theme-set <script>` |
| `entropy install` / `remove` | Curated software installers | `entropy install browser firefox` |
| `entropy pkg` | Package management | `entropy pkg add <pkg>` |
| `entropy tui` | Launchers for terminal apps | `entropy tui install` |
| `entropy launch` | Launch apps | `entropy launch browser` |
| `entropy capture` | Screenshots, recordings, OCR, QR | `entropy capture screenshot` |
| `entropy language` / `region` | Display language, date and number formats | `entropy language da` |
| `entropy powerprofiles` | Power profile per power source | `entropy powerprofiles set battery power-saver` |
| `entropy setup` | Interactive setup wizards | `entropy setup security fingerprint` |
| `entropy agent` | Coding agents, accounts, local models | `entropy agent account list` |
| `entropy reminder` | Desktop notification reminders | `entropy reminder 15 "Pickup Jack"` |

## Configuration Locations

Hyprland config lives in `~/.config/hypr/` — see [`hyprland.md`](hyprland.md).
The Entropy shell (bar, notifications, plugins, idle) is configured in
`~/.config/entropy/shell.json` — see [`shell.md`](shell.md).

### Terminals

```
~/.config/alacritty/alacritty.toml
~/.config/foot/foot.ini
~/.config/kitty/kitty.conf
~/.config/ghostty/config
```

**Command:** `entropy restart terminal`

### Other Configs

| App | Location |
|-----|----------|
| btop | `~/.config/btop/btop.conf` |
| fastfetch | `/etc/fastfetch/config.jsonc` default; `~/.config/fastfetch/config.jsonc` user override |
| starship | `~/.config/starship.toml` |
| git | `~/.config/git/config` (name and email: `entropy setup git`) |
| tmux | `~/.config/tmux/tmux.conf` (`entropy restart tmux`) |
| Shell aliases and exports | `~/.bashrc` |
| Desktop environment variables | `~/.config/uwsm/env.d/` (see [`system.md`](system.md)) |
| Which app opens a file type | `~/.config/mimeapps.list` (see [`apps.md`](apps.md)) |

## Safe Customization Patterns

### Edit User Config Directly

For simple changes, edit files in `~/.config/`:

```bash
# 1. Read current config
cat ~/.config/hypr/bindings.lua

# 2. Backup before changes
cp ~/.config/hypr/bindings.lua ~/.config/hypr/bindings.lua.bak.$(date +%s)

# 3. Make changes with Edit tool

# 4. Apply changes
# - Hyprland: auto-reloads on save, but MUST validate with `hyprctl reload` and `hyprctl configerrors`
# - Entropy shell: shell.json and user plugin code under ~/.config/entropy/plugins/ hot-reload on save
# - Menus/launcher: ~/.config/entropy/extensions/entropy-menu.jsonc hot-reloads on save
# - Terminals: apply with `entropy restart terminal` (reloads running terminals; foot picks changes up in new windows)
```

### Reset to Defaults -- ALWAYS SEEK USER CONFIRMATION BEFORE RUNNING

When customizations go wrong:

```bash
# Reset specific config (creates backup automatically)
entropy refresh shell
entropy refresh hyprland

# The refresh command:
# 1. Backs up current config with timestamp
# 2. Copies default from $ENTROPY_PATH/config/
# 3. Restarts the component where the refresh needs it (e.g. `refresh shell`)
```

## System Commands

```bash
entropy update                  # Full system update, rehearsed on a copy first
entropy status                  # The state of the computer
entropy version                 # Version of the desktop's package
entropy-debug --no-sudo --print # Debug info (ALWAYS use these flags)
entropy system lock             # Lock screen
entropy system shutdown         # Shutdown
entropy system reboot           # Reboot
entropy system logout           # Log out
entropy system firmware         # Reboot into the BIOS/UEFI setup
```

**IMPORTANT:** Always run `entropy-debug` with `--no-sudo --print` flags to avoid interactive sudo prompts that will hang the terminal.

## Troubleshooting

```bash
# Get debug information (ALWAYS use these flags to avoid interactive prompts)
entropy-debug --no-sudo --print

# Reset specific config to defaults
entropy refresh <app>

# Refresh specific config file
# config-file path is relative to ~/.config/
# eg. `entropy refresh config hypr/hyprland.lua` will refresh ~/.config/hypr/hyprland.lua
entropy refresh config <config-file>

# Look for problems, with what fixes each
entropy doctor

# Bring one file back as it was at an earlier checkpoint
entropy reverse file ~/.config/hypr/looknfeel.lua --dry-run
```

## Decision Framework

When user requests system changes:

1. **Is it a stock entropy command?** Use it directly
2. **Is it a config edit?** Edit in `~/.config/`, never `/usr/share/entropy/desktop/`
3. **Is it a theme customization?** Follow [`theming.md`](theming.md); overlay or fork into `~/.config/entropy/themes/`, never edit a stock theme
4. **Is it automation?** Follow [`hooks.md`](hooks.md); use `entropy hook install` and the hook `.d` directories
5. **Is it a package install?** Prefer a curated `entropy install ...` when one exists, else `sudo pacman -S --needed <pkgs...>`; ask the user before anything from the AUR; see [`apps.md`](apps.md)
6. **Is it which app opens something?** Use `entropy default ...` or `xdg-mime`; see [`apps.md`](apps.md)
7. **Is it an environment variable?** `~/.bashrc` for terminals, `~/.config/uwsm/env.d/` for the desktop; see [`system.md`](system.md)
8. **Is it built-in shell/plugin code?** Follow [`shell.md`](shell.md); clone it with `entropy plugin clone`, never edit the packaged copy
9. **Unsure if command exists?** Run `entropy commands` (or `entropy <group> --help` for one group)

### Reminder Requests

When the user asks to set a reminder, use `entropy reminder <minutes> [message]` directly. Convert natural language durations to minutes and title-case short reminder labels when appropriate.

```bash
entropy reminder 15 "Pickup Jack"
entropy reminder 60 "Check laundry"
entropy reminder show
entropy reminder clear
```

## Out of Scope

This skill intentionally does not cover Entropy source development. Do not use this skill for:
- Editing files in `/usr/share/entropy/desktop/` (`bin/`, `config/`, `default/`, `shell/`, `themes/`, etc.)

## Example Requests

- "Change my theme to gruvbox" -> `entropy theme set gruvbox`
- "Add a keybinding for Super+E to open file manager" -> Check existing bindings first, then use `o.rebind` to replace one or `o.bind` to add one in `~/.config/hypr/bindings.lua`
- "Configure my external monitor" -> `entropy hyprland monitor scaling|resolution|rotate --monitor <name> ...`; edit `~/.config/hypr/monitors.lua` only for the extras in hyprland.md (disabled outputs, 10-bit, VRR, unlisted modes)
- "Make the window gaps smaller" -> Edit `~/.config/hypr/looknfeel.lua` (`entropy hyprland window gaps toggle` turns them off entirely)
- "Make windows square" -> `entropy hyprland corners sharp`
- "Turn on night light" -> `entropy toggle nightlight` (for a schedule, see `system.md`: hyprsunset must also be started from `autostart.lua`)
- "Make Firefox my default browser" -> `entropy default browser firefox` (installs it first if it's missing)
- "Use Ghostty instead of foot" -> `entropy install terminal ghostty` (installs it and makes it the default)
- "Open PDFs in another app" -> `xdg-mime default <app>.desktop application/pdf`
- "Add YouTube as an app" -> look for a native program for it (`pacman -Ss`), else put its page on a key or in the browser's bookmarks
- "Show a 12-hour clock" -> `entropy bar set entropy.clock format "h:mm AP"`
- "Move the bar to the bottom" -> `entropy bar position bottom`
- "Keep my laptop awake" -> `entropy toggle idle stay-awake`
- "Add a Danish keyboard layout" -> `kb_layout = "us,dk"` in `~/.config/hypr/input.lua` (or `entropy setup keyboard`)
- "Set an environment variable for all apps" -> A file in `~/.config/uwsm/env.d/`, applied at next login
- "Make text bigger everywhere" -> `entropy display text size <9-20>`
- "Set a reminder to pickup jack in 15 minutes" -> `entropy reminder 15 "Pickup Jack"`
- "Show my reminders" -> `entropy reminder show`
- "Clear all reminders" -> `entropy reminder clear`
- "Customize the gruvbox theme colors" -> Overlay: put an edited `colors.toml` in `~/.config/entropy/themes/gruvbox/`, then re-apply the theme (see `theming.md`)
- "Run a script every time I change themes" -> Install it with `entropy hook install theme-set <script>`
- "Change how workspace labels are rendered" -> Clone `entropy.workspaces`, which switches the bar to `<username>.workspaces`, then edit the clone
- "Lock after ten minutes" -> Set `idle.lock` to `600` in `~/.config/entropy/shell.json`
- "Reset shell/bar to defaults" -> `entropy refresh shell`
- "Record my screen" -> `entropy screenrecord --fullscreen`, then `entropy screenrecord --stop-recording` (see `capture.md`)
- "Update my computer" -> `entropy update`
- "Undo what happened to this file" -> `entropy reverse file PATH --dry-run`, then without `--dry-run`
