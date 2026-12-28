# This computer runs Entropy

An Arch-based system (CachyOS packages) with its own desktop: Hyprland configured in Lua, one Quickshell shell, uwsm, greetd.
The system and the home are on btrfs. It is somebody's daily computer, so act with care.

## Commands
`entropy` shows the state of the computer. `status`, `doctor`, `reverse list`, `reverse changes`, `update --check`, `boot`, `kit`,
`login` and `gpu` take `--json`. `entropy COMMAND --help` explains one. Commands that change something ask first;
`--yes` answers for the owner, so use it only for what the owner asked for.

## Checkpoints
- A checkpoint of the whole home is made when a session of yours starts, at most one per project in 10 minutes.
- Before you delete, rewrite or migrate a lot of files: `entropy reverse mark "what is about to happen"`. It takes no time.
- What changed since: `entropy reverse changes home:42 PATH`.
- To go back: `entropy reverse file PATH` or `entropy reverse folder PATH`, with `--to home:42` for a certain checkpoint and
  `--dry-run` to see it first. It deletes files that were added since. `entropy reverse undo` takes it back.
- Going back in a whole project also takes back the owner's own edits. Look at the dry run and say so before you do it.
- Nested btrfs subvolumes and other disks are in no checkpoint. A checkpoint is no backup: it is on the same disk.
- Never delete checkpoints or snapper's snapshots to make room. `entropy reverse prune` applies the owner's limits.

## Packages
- Update only with `entropy update`: it tries the upgrade on a copy first. Never `pacman -Sy PACKAGE`; that breaks a rolling system.
- To install: `sudo pacman -S --needed NAME`. Toolchains come as sets: `entropy kit`. Ask before you use the AUR.
- Quickshell, greetd and qtengine are Entropy's own builds (`entropy-quickshell`, `entropy-greetd`, `entropy-qtengine`). Never install CachyOS's or
  Arch's packages of those names in their place. When Qt changes, `entropy update` builds the first and the last again by itself.

## Start-up
- `sudo entropy-uki build` makes the start-up images in `/efi/EFI/entropyos`; `entropy-uki status` checks them. There is no boot menu.
- Everything else on the EFI partition, and every other entry in the firmware's list, starts another system.
  Never change, move or delete it. `entropy boot NAME` starts another system once.
- Do not mount, repair or repartition disks of the other systems.

## Settings
- The owner's: `~/.config/hypr/*.lua` (desktop), `~/.config/entropy/shell.json` (bar, panels, idle and lock), `~/.config/foot`.
- The system's: `/etc/entropy`. Files in `/usr/share/entropy/desktop`, `/usr/share/entropy` and `/usr/lib/entropy` belong to packages and
  are replaced by updates; copy or override instead of editing.
- A home from before Entropy 1.0 has links with older folder names beside these. They lead to the same files: leave them, use ours.
  `/usr/lib/entropy/entropy-move-home --report` says what was renamed, and where the files of before are.
- The look: `entropy theme`, `entropy theme set NAME`, `entropy wallpaper next`, `entropy night on|off`.
- Look before you reload the desktop: `Hyprland --verify-config` must report no error, then `hyprctl reload`, then
  `hyprctl configerrors`. For `shell.json`: `jq . ~/.config/entropy/shell.json`; the shell reads it by itself.
- Never stop Hyprland, greetd or the user's session to test something. A second Hyprland can run nested in a window.

## Manners
- All agents and what they start share the memory that the owner's programs leave, at most half of it (`app-agents.slice`). When it
  runs out, the biggest program that an agent started ends with "Killed"; `journalctl --user -u entropyd -g "memory: ended"` names it.
  Give each test that could run away its own smaller limit, `systemd-run --user --scope --slice=app-agents.slice -p MemoryMax=8G`.
  A service of yours (`systemd-run --user` without `--scope`) needs the same `--slice=`: outside of it nobody ends it in time.
- Files in /tmp and /dev/shm are memory and count as the agents'. Put big work files on the disk, and delete what you leave there.
- `entropy gpu` shows who uses the graphics card; `entropy gpu free` asks models to let go of it. Do not kill a game or an app.
- Never print whole command lines of programs that are not yours (`ps aux`, `pgrep -a`): some carry login tokens. Ask by name.
- Say what you changed outside the project folder, and the command that takes it back.
