# Entropy Shell: Bar, Widgets, and Idle

Read this before changing the status bar layout, notifications, built-in
widgets, or idle/lock behavior. Writing a new plugin or widget, or the QML of
a cloned one, follows the entropy-make-plugin skill.

The bar, dock, notification daemon, settings panel, and assorted overlays all
run inside a single long-running Quickshell process (logged in the journal as
`entropy-shell`). The `entropy-shell` command is its IPC client.

```
~/.config/entropy/shell.json             # User overrides: bar, plugins, idle
~/.config/entropy/plugins/<plugin-id>/   # User-owned shell plugins
$ENTROPY_PATH/config/entropy/shell.json  # Canonical defaults
```

The shell hot-reloads `shell.json` on save — no restart needed for layout
changes. `idle.screensaver` and `idle.lock` are seconds since user idle began.

**Commands:** `entropy restart shell`, `entropy refresh shell`

## Bar Layout

Use the `entropy bar` group to move and manage widgets:

```bash
entropy bar position [top|bottom|left|right]
entropy bar background [opaque|glassy|none|cycle]
entropy bar move entropy.clock --section right
entropy bar put entropy.keyboard-layout --after entropy.clock   # Add a widget
entropy bar set entropy.clock format "dddd h:mm AP"             # A widget's own option (here a 12-hour clock)
entropy bar get entropy.clock format
entropy bar reset                                               # Back to the built-in bar
entropy toggle bar [on|off]                                     # Hide or show it (on hides)
```

For layout edits beyond what the commands cover, edit the bar configuration
in `~/.config/entropy/shell.json`; it hot-reloads on save.

`bar.layout` has five sections, in the order they run along the bar: `left`,
`centerBegin`, `center`, `centerEnd`, and `right`, plus `tray`, drawn inside
the tray's drawer. `center` is a box in the middle of the bar whose widgets
are centered as one group; `centerBegin` and `centerEnd` hang off its two
edges. Put a widget beside the clock in `centerBegin` or `centerEnd`, not in
`center`, or the clock moves off center.

## Dock

The dock shows on every workspace. As it comes (`first-app`), it is out while the workspace is empty and hidden until the pointer reaches its edge once the workspace has a window; `always` keeps it out and `hidden` keeps it hidden. `off` turns it off. Its pinned apps are desktop ids (`dock.pinned` in `shell.json`):

```bash
entropy dock position [top|bottom|left|right]
entropy dock visibility [always|first-app|hidden|off]
entropy dock pin org.kde.dolphin
entropy dock unpin org.kde.dolphin
entropy refresh dock                 # back to the default settings and pinned apps
```

## Customizing Built-In Plugins and Widgets

To customize a built-in bar widget, never edit `$ENTROPY_PATH/shell/plugins/`.
Clone it into the user plugin directory instead:

```bash
entropy plugin clone entropy.workspaces
# Edit ~/.config/entropy/plugins/<username>.workspaces/; saved changes reload automatically.
```

Cloning switches the bar to the cloned copy (e.g. `<username>.workspaces`),
which is yours to edit and survives updates. Follow the entropy-make-plugin
skill for the QML you write in it.

Saving a file anywhere under `~/.config/entropy/plugins/` reloads plugin code
automatically. If a change somehow fails to apply, force a reload with
`entropy-shell shell reloadPlugins`.

## Idle and Lock

Set `idle.screensaver` and `idle.lock` in `~/.config/entropy/shell.json`,
in seconds since user idle began. Example: "lock after ten minutes" means
setting `idle.lock` to `600`.
