# Architecture

Entropy is a set of packages on top of CachyOS and Arch, which bring the kernel, the drivers and most programs.

## Repositories

| | |
|---|---|
| [entropy](https://github.com/etonedemid/entropy) | the source, the build and the issues |
| [entropy-updates](https://github.com/etonedemid/entropy-updates) | signed packages, as releases. Computers update from there |

```mermaid
flowchart LR
  source["entropy"] -->|"./forge pkgs"| packages["packages"]
  packages -->|"./forge publish"| updates["entropy-updates"]
  packages -->|"./forge root, ./forge iso"| image["installer image"]
  packages -->|"./forge here"| here["this computer"]
  updates -->|"entropy update"| computers["computers"]
  arch["CachyOS and Arch"] -->|"entropy update"| computers
```

## From start to desktop

| Step | Package |
|---|---|
| The firmware starts one file with the kernel in it. There is no boot menu | `entropy-boot` |
| A red log shows what starts, and its letters turn into the galaxy | `entropy-boot` |
| greetd asks for the password and starts the session | `entropy-greetd`, `entropy-start` |
| Hyprland draws the windows. Its settings are Lua files | `entropy-desktop`, `entropy-windows` |
| Quickshell draws the bar, the menus, the panels and the lock screen | `entropy-hud`, `entropy-shell`, `entropy-desktop` |

## Programs

A key, a menu row or a button starts a small C++ program that does one thing and ends. These keep running beside the shell:

| | |
|---|---|
| `entropyd` | watches the graphics card, games and AI agents |
| `entropy-session` | screens, drives, crashes, input methods and the lock before sleep |
| `entropy-feed` | tells the shell about the clipboard, sound and input devices |

`entropy update`, the installer and going back with the whole system are Python.

`/etc/entropy` has the settings of the system, `~/.config/entropy` those of the user. Updates replace what is under
`/usr/share/entropy` and `/usr/lib/entropy`.

## Releases

`./forge publish` gives each changed package a new number, builds it, signs it and uploads it to the release `packages`. Then it
uploads the signed list as a release of its own, such as `2026-12-28-1`, which names the commit it was built from.

The key is on one computer and not on GitHub. Somebody who gets into the GitHub account can delete releases, but cannot make a
package that Entropy installs.

## Updates

`entropy-keyring` brings the public half of the key and adds `[entropy-updates]` to pacman's settings. pacman refuses a list or a
package without a good signature.

`entropy update` makes a checkpoint, tries the upgrade on a copy of the system, installs it and builds the start-up files.
The update window skips the copy. `entropy reverse system` goes back to a checkpoint.

## Building

`./forge` builds inside `build/` and installs nothing on the computer, except for `./forge here`. Run it without a word for the
list of steps.

Comments name files in `docs/` and `tests/`. Those two folders are not published.
