# System: Environment, Toggles, Hardware, and Updates

Read this before setting environment variables or changing idle, power, language, network, audio, security, or update behavior.

## Environment Variables and Shell Setup

- Shell aliases, functions, and exports for terminals go in `~/.bashrc`. Updates never overwrite it.
- Variables the whole desktop should see go in a file in `~/.config/uwsm/env.d/` (e.g. `~/.config/uwsm/env.d/20-mine`, with `export NAME=value` lines). They take effect at the next login. These files run before the desktop starts, so a shell error in one sends the user back to the login screen: keep the syntax plain, and tell the user that moving the file out of `env.d` undoes it.
- Entropy's own session defaults (`TERMINAL=xdg-terminal-exec`, `EDITOR="entropy-launch-editor --inline"`, and so on) are in `$ENTROPY_PATH/default/uwsm/default`; override them in `env.d` rather than editing `~/.config/uwsm/default`.

## Toggles

```bash
entropy toggle idle [stay-awake|allow-idle|status]   # Keep the machine awake (Super+Ctrl+I)
entropy toggle notification silencing                # Do not disturb
entropy toggle nightlight                            # Warm the screen now
entropy toggle screensaver                           # Screensaver on idle
entropy toggle suspend                               # Suspend in the system menu
entropy toggle crash-capture                         # "Process crashed" notifications
entropy crash mute <program> [on|off]                # ...for one program only
```

A scheduled night light needs hyprsunset running from login: set the profiles in `~/.config/hypr/hyprsunset.conf`, add `o.launch_on_start("hyprsunset")` to `~/.config/hypr/autostart.lua`, then `entropy restart hyprsunset` to start it now.

## Language, Region, and Time

```bash
entropy language [<code>|list]     # Display language of Entropy and its apps
entropy region formats [<code>|list|default]  # How dates, times, numbers, and units are written
entropy menu timezone              # Pick the timezone
entropy weather location --set <place>
```

## Power and Sleep

```bash
entropy powerprofiles list
entropy powerprofiles set [autodetect|ac|battery] [power-saver|balanced|performance]  # Remembered per power source
```

Idle and lock timing is in [`shell.md`](shell.md).

## Network, Bluetooth, and Audio

Network and Bluetooth panels are on Super+Ctrl+N and Super+Ctrl+B, and `nmtui` works for anything they don't cover.

```bash
entropy dns [Cloudflare|Google|DHCP|Custom]
entropy network band [auto|2.4|5|6]          # Pin the Wi-Fi band
entropy network password <interface>         # Print the Wi-Fi password
entropy network speedtest [down|up]
entropy bluetooth power <on|off|toggle>
entropy audio output switch                  # Next output, keeping mute
entropy audio input mute
entropy restart audio|bluetooth|wifi|trackpad   # When one gets stuck
```

## Security

```bash
entropy setup security fingerprint     # Fingerprint for sudo, polkit and the lock screen
entropy setup security fido2           # Security key for sudo and polkit
entropy setup security sshd            # SSH server, firewall, and an authorized key
entropy setup security ssh-agent
entropy remove security <fingerprint|fido2|sshd|sudoless-docker>
entropy sudo passwordless [MINUTES|permanent|--disable]
entropy drive password                 # Change the disk encryption password
```

These are interactive: run them in a terminal the user can see.

## Updates, Snapshots, and Recovery

Update with `entropy update` only. It makes a checkpoint, runs the upgrade on a copy of the system, checks the result, and touches the real one when all is well. Never `pacman -Sy PACKAGE`: that breaks a rolling system.

```bash
entropy update --check                # What is new
entropy update                        # Rehearse, then upgrade
entropy reverse list                  # Checkpoints of the home and the system
entropy reverse file|folder PATH      # Bring something back; --dry-run shows it first, --to home:42 picks a checkpoint
entropy reverse system                # The whole system
entropy reverse undo                  # Take the last going back back
entropy boot                          # Start another system once
sudo entropy-uki status               # The start-up images; `build` makes them. There is no boot menu.
```

Never delete checkpoints or snapper's snapshots to make room: `entropy reverse prune` applies the user's limits.

## AI Agents and Dictation

- `entropy default agent <name>` picks the coding agent that `entropy agent` and the bar's agents panel use. Personal rules for every agent go in `~/.agents/AGENTS.md` (`entropy agent instructions --edit`).
- `entropy agent account list|add|use` manages Claude, Codex and Grok subscription accounts.
- `entropy agent resume set [--agent <name>] [--session <id>|--continue] [--dir <path>] [--prompt <text>|--prompt-file <path>]` arms a one-shot resume that reopens the coding agent on the next login and disarms itself automatically (`status` inspects it, `off` cancels it). Pass `--session <id>` when you know your current session/conversation ID, `--continue` to rejoin the latest session in `--dir` (supported for `agy`, `claude`, `codex`, `pi`, `opencode`, and `kilo`), or omit both to open a fresh session with a concrete handoff prompt; if the agent needs another reboot, arm it again. An encrypted disk asks for its password at each start, so nobody has to be away for that.
- Dictation is Alt+Space, or hold Right Alt to talk; `entropy default dictation <voxtype|hex>` picks the backend.
