# Automation Hooks

Read this before setting up scripts that run on system events (theme changes,
updates, boot, low battery, etc.).

Hooks live in `~/.config/entropy/hooks/<name>.d/` — one directory per event,
holding any number of independent scripts. Install with
`entropy hook install <name> <script>` (copies the script in and makes it
executable). The runner also executes a flat `~/.config/entropy/hooks/<name>`
file first, if one exists.

```
~/.config/entropy/hooks/
├── battery-low.d/          # Low battery (percentage in $1)
├── font-set.d/             # After font change (font name in $1)
├── post-boot.d/            # After the desktop starts
└── theme-set.d/            # After theme change (theme slug in $1)
```

Example hook script:
```bash
#!/bin/bash
THEME_NAME=$1
echo "Theme changed to: $THEME_NAME"
# Add custom actions here
```

Scripts to run after an update go in `~/.config/entropy/hooks/post-update.d/`: `entropy update` runs them with bash, by name, as the user, after the packages and the desktop's migrations.
