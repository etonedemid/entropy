# Entropy

Entropy is a linux distro with aim on speed and having a SICK HYPRLAND FLOATING RICE 🔥 Consult the [speed tables](#speed)

![The start-up log whirls into the galaxy on the desktop](pictures/start.gif)

I built it for my own computer, AMD is untested.
[CachyOS](https://cachyos.org) Kernel

**Status: alpha.**

## Screenshots

The start menu:

![The desktop with the start menu open](pictures/desktop.png)


![A terminal on the left half and the file manager on the right half](pictures/windows.png)


![The first start asks which agent and which programs you want](pictures/setup.png)



![The update window with 62 new packages](pictures/update.png)


![The panel of the graphics card](pictures/gpu.png)



![The list of keys over a window](pictures/keys.png)



![The lock screen](pictures/lock.png)

Tokyo Night, Gruvbox, Everforest and Catppuccin Latte:

| | |
|---|---|
| ![Tokyo Night](pictures/theme-tokyo-night.png) | ![Gruvbox](pictures/theme-gruvbox.png) |
| ![Everforest](pictures/theme-everforest.png) | ![Catppuccin Latte](pictures/theme-catppuccin-latte.png) |

Two more of the moving wallpapers:

| | |
|---|---|
| ![Event horizon](pictures/wallpaper-event-horizon.png) | ![Loose tiles](pictures/wallpaper-loose-tiles.png) |

## Keys

| | |
|---|---|
| Super | start menu |
| Super + K | list of all keys |
| Ctrl + Alt + T | terminal |
| Super + arrows | snap, maximize, minimize |
| Super + D | show the desktop |
| Super + L | lock |
| Print | screenshot |

`entropy help` lists the commands.

## AI agents

An agent that you open from the menu or with a key works without asking first. When you start it in a terminal by its own name, it
asks as usual. `entropy reverse` takes back what it changed in your home folder.

## What you need

- A 64-bit processor with x86-64-v3
- UEFI
- 40 GiB of free space

## Build it

Building needs CachyOS or Entropy, because it takes the package mirrors from there. Clone it to a btrfs disk.

```bash
./forge all
```

The image goes to `build/out`. Write it to a USB stick and start from it, or run `./install` to put Entropy beside the Linux you use now.

## Update

Open Update from the start menu, or run:

```bash
entropy update
```

## Speed

Before is the script or the Python program that did the same work, and now is the C++ program. Every number is the middle of
several runs on the same computer (Core i7-13700K, RTX 3090), measured in December 2026.

### Keys and commands

|  | Before | Now | Faster |
|---|---:|---:|---:|
| Change the theme | 289 ms | 12.1 ms | 24× |
| Change to another theme | 205 ms | 14.1 ms | 15× |
| Next wallpaper | 24.2 ms | 1.9 ms | 13× |
| Night light, first time | 46 ms | 17 ms | 2.7× |
| Night light, once it runs | 23 ms | 1.4 ms | 16× |
| Hide or show the bar | 45.9 ms | 1.1 ms | 42× |
| Window gaps on or off | 52.2 ms | 4.6 ms | 11× |
| Whole screen saved as a picture | 136 ms | 20 ms | 6.8× |
| Volume key | 23 ms | 3 ms | 7.7× |
| Microphone key | 24 ms | 1.6 ms | 15× |
| Brightness key, with no backlight to set | 15 ms | 1.3 ms | 12× |
| Show a notification | 4.1 ms | 1.5 ms | 2.7× |
| Call into the shell | 6.2 ms | 1.3 ms | 4.8× |
| Is a package installed? | 52.2 ms | 1.4 ms | 37× |
| Which terminal is the default? | 13.8 ms | 1.4 ms | 9.9× |
| List the themes | 6.4 ms | 1.3 ms | 4.9× |
| `entropy --help` | 11.4 ms | 1.2 ms | 9.5× |
| Reload Hyprland's settings | 51.4 ms | 36.3 ms | 1.4× |

### Screen capture

|  | Before | Now | Faster |
|---|---:|---:|---:|
| From the Print key until you can pick an area | 131 ms | 12 ms | 11× |
| Is a recording running? (the bar asks) | 3.3 ms | 0.5 ms | 6.6× |

### Files on the desktop

|  | Before | Now | Faster |
|---|---:|---:|---:|
| List the desktop, 5 files | 61.7 ms | 3.3 ms | 19× |
| List the desktop, 100 files | 64.3 ms | 5.4 ms | 12× |
| List the desktop, 2000 files | 116.9 ms | 33.7 ms | 3.5× |
| Open a text file, 5 on the desktop | 63.9 ms | 4.1 ms | 16× |
| Open a text file, 100 on the desktop | 63.7 ms | 3.9 ms | 16× |
| Open a text file, 2000 on the desktop | 64 ms | 4.1 ms | 16× |
| Open a launcher, 5 on the desktop | 64.6 ms | 4 ms | 16× |
| Open a launcher, 100 on the desktop | 64.2 ms | 3.6 ms | 18× |
| Open a launcher, 2000 on the desktop | 64.4 ms | 4.6 ms | 14× |
| Which programs open this file? | 63.3 ms | 3.6 ms | 18× |
| Make a folder | 56.4 ms | 1.3 ms | 43× |
| Copy a small file | 67 ms | 2 ms | 34× |
| Find an agent's window | 15.4 ms | 1.2 ms | 13× |
| Facts in the About window | 26.8 ms | 3 ms | 8.9× |
| Menu of a tray icon | 4.2 ms | 1.6 ms | 2.6× |

### Panels

|  | Before | Now | Faster |
|---|---:|---:|---:|
| State of the monitors | 25.9 ms | 0.5 ms | 52× |
| Scaling of a monitor | 7.9 ms | 0.3 ms | 26× |
| Is the laptop's lid closed? | 0.9 ms | 0.2 ms | 4.5× |
| Power profiles | 72.9 ms | 0.7 ms | 104× |
| Battery | 5.2 ms | 0.6 ms | 8.7× |
| Which sound outputs are there? | 5.7 ms | 1.3 ms | 4.4× |
| Reminders | 6.3 ms | 1.9 ms | 3.3× |
| List the fonts | 15.3 ms | 13.8 ms | 1.1× |
| Current font | 8.4 ms | 7.2 ms | 1.2× |
| List of all keys, first time | 69 ms | 23.3 ms | 3.0× |
| List of all keys, after that | 17.6 ms | 3.2 ms | 5.5× |

### Menu and pickers

|  | Before | Now | Faster |
|---|---:|---:|---:|
| Which of the menu's rows apply here? (366 conditions) | 160 ms | 9.8 ms | 16× |
| Which version is this? | 119 ms | 1.3 ms | 92× |
| Which update channel? | 120 ms | 1.3 ms | 92× |
| Can the computer hibernate? | 4.3 ms | 0.3 ms | 14× |
| Is there an NVIDIA card? | 1.3 ms | 0.4 ms | 3.2× |
| How does the computer start? | 2.5 ms | 0.3 ms | 8.3× |
| Name of the processor | 4.8 ms | 1.7 ms | 2.8× |
| Small pictures for the image picker, 20 pictures | 7.3 ms | 0.4 ms | 18× |
| Small pictures of the wallpapers | 8 ms | 0.4 ms | 20× |
| Catalog of plugins | 8.5 ms | 1.8 ms | 4.7× |
| List the plugins | 4.6 ms | 1.1 ms | 4.2× |
| Open the About window | 3.3 ms | 1.1 ms | 3.0× |
| List the kernels | 2.1 ms | 0.3 ms | 7.0× |
| Is a theme installed? | 1 ms | 0.2 ms | 5.0× |

### Usage of AI agents

The rows in seconds count processor time.

|  | Before | Now | Faster |
|---|---:|---:|---:|
| One refresh on my own desktop, all agents | 3.95 s | 0.21 s | 19× |
| 1 GB of transcripts, first time | 6.3 s | 2 s | 3.1× |
| The same, nothing new | 3.3 s | 0.01 s | 330× |
| The same, a little new | 3.4 s | 0.1 s | 34× |
| The same, only the limits | 1.8 s | 0.01 s | 180× |
| On a computer without agents | 916 ms | 4.2 ms | 218× |

### Network and Bluetooth

|  | Before | Now | Faster |
|---|---:|---:|---:|
| Network status on a cable, panel closed | 2.9 ms | 0.7 ms | 4.1× |
| Network status on a cable, panel open | 59 ms | 5.3 ms | 11× |
| Network status on Wi-Fi, panel closed | 48 ms | 5.9 ms | 8.1× |
| Network status on Wi-Fi, panel open | 79 ms | 5.7 ms | 14× |
| Wi-Fi band | 66 ms | 6.4 ms | 10× |
| Wi-Fi password | 31 ms | 5.9 ms | 5.3× |
| Wi-Fi QR code | 41 ms | 9.6 ms | 4.3× |
| `network wifi status` | 103 ms | 6.8 ms | 15× |
| `network wifi list` | 95 ms | 7.2 ms | 13× |
| `bluetooth status --json` | 38 ms | 1.4 ms | 27× |
| Is Bluetooth on? | 8.6 ms | 1.3 ms | 6.6× |
| Which DNS servers are in use? | 4.8 ms | 0.7 ms | 6.9× |

### Clipboard

|  | Before | Now | Faster |
|---|---:|---:|---:|
| From a copied word to the history | 27 ms | 1.3 ms | 21× |
| From a copied picture of 3 MB to the history | 23 ms | 4.2 ms | 5.5× |
| From a copied text of 1 MB to the history | 108 ms | 79 ms | 1.4× |
| Put a text on the clipboard | 32 ms | 1.7 ms | 19× |

### Windows and workspaces


|  | Before | Now | Faster |
|---|---:|---:|---:|
| Is a switch on? | 0.9 ms | 0.2 ms | 4.5× |
| Are the animations off? | 1.9 ms | 0.3 ms | 6.3× |
| Layout of new workspaces | 5.7 ms | 0.4 ms | 14× |
| Window gaps, our part alone | 4.3 ms | 0.4 ms | 11× |
| Make the camera picture smaller | 4.3 ms | 0.4 ms | 11× |
| Lock before sleep | 15 ms | 8 ms | 1.9× |
| Ask Hyprland to reload | 3.7 ms | 0.3 ms | 12× |

### Bar, dock and settings

|  | Before | Now | Faster |
|---|---:|---:|---:|
| Where is the bar? | 3.3 ms | 0.2 ms | 16× |
| Move the bar | 8.6 ms | 2 ms | 4.3× |
| Keep an app in the dock | 8.7 ms | 2 ms | 4.3× |
| Background of the dock | 12.3 ms | 2 ms | 6.2× |
| Weather in the bar | 8.8 ms | 4 ms | 2.2× |
| Place for the weather | 3.2 ms | 1.9 ms | 1.7× |
| List the languages | 2.9 ms | 0.3 ms | 9.7× |
| How long notifications stay | 8.9 ms | 2.7 ms | 3.3× |
| Rows of the theme picker | 5.8 ms | 2 ms | 2.9× |
| Window corners | 0.9 ms | 0.2 ms | 4.5× |

### Starting programs

|  | Before | Now | Faster |
|---|---:|---:|---:|
| Start a program or bring its window up | 5.1 ms | 0.25 ms | 20× |
| The same for a terminal program | 4.6 ms | 0.49 ms | 9.4× |
| Bring a window up | 5 ms | 0.25 ms | 20× |
| Start the browser | 9.4 ms | 0.5 ms | 19× |
| Start the editor | 1.1 ms | 0.3 ms | 3.7× |
| Open a floating terminal | 1 ms | 0.29 ms | 3.4× |
| Restart a program | 1.4 ms | 0.22 ms | 6.4× |
| Lock the screen | 4.9 ms | 0.26 ms | 19× |
| Wake the screen | 1.6 ms | 0.62 ms | 2.6× |
| Close all windows | 8.7 ms | 0.38 ms | 23× |

### Checkpoints

The programs before were my own, in Python.

|  | Before | Now | Faster |
|---|---:|---:|---:|
| What changed in a folder of 100,000 files | 282.5 ms | 68.7 ms | 4.1× |
| The same, when nothing changed | 21.5 ms | 2.6 ms | 8.3× |
| `entropy doctor`, without the check of the start-up images | 62.8 ms | 7.4 ms | 8.5× |
| Look for checkpoints that are over the limits | 8.1 s | 0.66 s | 12× |

### Helpers in the background

Left alone for a minute:

| | Before | Now |
|---|---:|---:|
| Screens, drives, crashes, lock before sleep: memory | 37.9 MB | 1.2 MB |
| The same: wake-ups | 131 | 0 |
| The same: processes | 13 | 2 |
| Clipboard, sound, devices, plugins: memory | 3.7 MB | 1.8 MB |
| The same: processes | 5 | 1 |

### A quiet desktop

Nobody touches the computer and one maximized window is open. Before is Entropy a day earlier.

| | Before | Now |
|---|---:|---:|
| The shell: processor time in a second | 76 ms | 0.7 ms |
| The shell: wake-ups in a second | 305 | 3 |
| The shell: memory after the login | 196 MB | 167 MB |
| Hyprland: processor time in a second | 21 ms | 0.5 ms |
| Daily index of file names: size on disk | 2.9 GB | 101 MB |
| Daily index of file names: processor time, one run each | 3 min 31 s | 8.8 s |

## Where things are

| | |
|---|---|
| `entropy.conf` | name, version, author |
| `pkgs/` | the packages: `boot` (first stage, log, galaxy, goodbye), `core` (the `entropy` command, the warden, kits), `hud` and `shell` (bar, menus, panels), `desktop` (commands, settings, themes), `look` (colors, icons, pointer, programs), `theme` (changes theme and wallpaper), `keys` (what keys and panels start), `moves` (windows, workspaces, default programs, the lock before sleep), `start` (login, the shell's watchman, turning off, starting programs), `panels` (what the panels for screens, power and sound ask), `net` (network and Bluetooth), `session` (what waits in the background), `settings` (bar, dock, fonts, language, weather), `feed` (what the shell hears of: clipboard, sound, devices, plugins), `files` (what the desktop's icons do with files), `capture` (pictures and films of the screen), `usage` (what AI agents used, for the bar), `windows` (title bars, window keys), `picks` (the menu's pickers and plugins), `facts` (what the menu and the sign-in ask about the computer), `install`, `programs` (adds and removes programs), `type`, `fonts` and `fonts-cjk` (letters), `share-picker` (what to share in a call), `keyring` (the key of the updates), `greetd`, `quickshell` and `qtengine` (made here from their source), `steam`, `discord`, `telegram` |
| `pkgs/lib/` | what the C++ programs share |
| `art/` | the code that draws every picture |
| `lib/`, `forge` | the build |
| `config/` | the package lists, package sources and keys an image is built from |
| `install` | puts a finished image on this computer |
| `licenses/` | the licenses of what others made |
| `pictures/` | the pictures of this page |

[ARCHITECTURE.md](ARCHITECTURE.md) shows how it fits together and where the updates come from.

## Report a problem

Run `entropy doctor` and put its output in an [issue](https://github.com/etonedemid/entropy/issues), with your processor,
graphics card and what you did before it happened.

## Credits

Made by etonedemid. [CREDITS](CREDITS) lists what it is built with, and the licenses.

Entropy is under the [MIT License](LICENSE), except for what CREDITS lists under other licenses.
