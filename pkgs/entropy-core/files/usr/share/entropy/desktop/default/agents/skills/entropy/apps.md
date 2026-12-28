# Apps: Defaults, Launchers, and Installing

Read this before changing which app opens something, adding a TUI launcher, or installing or removing software.

## Default Applications

The user may have chosen other programs than those Entropy brings. Ask the computer: `entropy default browser`, `xdg-mime query default inode/directory`.

| Role | Change it with |
|------|----------------|
| Terminal (foot) | `entropy default terminal <alacritty\|foot\|ghostty\|kitty>` |
| Browser | `entropy default browser <chromium\|chrome\|brave\|brave-origin\|edge\|firefox\|zen\|ladybird>` |
| Editor (GUI and `$EDITOR`) | `entropy default editor <plain\|code\|cursor\|zed\|sublime_text\|helix\|vim\|emacs\|nvim>` |
| Coding agent | `entropy default agent <claude\|codex\|opencode\|pi\|...>` |
| Files | `xdg-mime default <app>.desktop inode/directory` |
| Images, video, music, PDF, Markdown | `xdg-mime default <app>.desktop <mimetype>` |
| Email links | `xdg-mime default <app>.desktop x-scheme-handler/mailto` |

Each `entropy default` command prints the current choice when run without an argument, and the same choices are in the menu under Settings > Default programs. `entropy install terminal <name>` installs a terminal and switches to it; `entropy install browser <name>` only installs, so change the browser with `entropy default browser <name>`, which installs a missing one first. The terminal is reached through `xdg-terminal-exec` (`$TERMINAL`), and every editor through `entropy-launch-editor` (`$EDITOR`), so bindings and scripts that use those follow the choice.

`xdg-mime default` writes `~/.config/mimeapps.list`, which overrides Entropy's defaults in `/usr/share/applications/mimeapps.list`. Leave `~/.config/hyprland-mimeapps.list` alone: it routes web links through `entropy-browser.desktop`, which opens them in whichever browser is the default.

Web apps, Neovim with a setup, lazygit, LocalSend and printing are not part of Entropy. `entropy menu keybindings --print` shows every key and what it opens.

## Terminal Programs in the Launcher

A TUI launcher opens a terminal program in its own window. It writes a `.desktop` file to `~/.local/share/applications/`, so it shows in the app launcher:

```bash
entropy tui install "Disk Usage" "dust" float <icon-url-or-name>   # window style: float or tile
entropy tui remove "Disk Usage"
```

Run either without arguments for an interactive prompt. To put one on a key, use the `{ tui = ... }` binding form in [`hyprland.md`](hyprland.md).

Entropy has no web apps, and starts no browser at login. A page opens in the ordinary browser (`entropy launch browser URL`); for what the user wants as an app, look for a native program, not one made of web pages (Electron). `entropy webapp install NAME URL ICON` and `entropy webapp remove NAME` still work: only for a user who asks for a web app in these words.

## Installing and Removing Software

```bash
sudo pacman -S --needed <pkg...>  # Never `pacman -Sy <pkg>`: that breaks a rolling system
entropy kit                       # Sets of programs for one kind of work: games, music, Android, 3D printing ...
yay -S <pkg...>                   # From the AUR. Ask the user first
```

Curated installers set an app up the Entropy way (theme, defaults, launcher), and most have a matching `entropy remove ...`:

```bash
entropy install browser firefox
entropy install editor vscode          # Also helix, zed, emacs
entropy install dev-env ruby           # node, python, go, rust, elixir, ... (via mise)
entropy install service tailscale      # Also 1password, dropbox, signal, nordvpn, sunshine, ...
entropy install gaming steam           # Also epic, lutris, heroic, retroarch, geforce-now, xbox-cloud, ...
entropy install docker dbs             # A database in Docker
```

`entropy install --help` and `entropy remove --help` list them all; the menu's Install and Remove sections hold the same.
