# Themes, Backgrounds, and Fonts

Read this before changing themes, backgrounds, fonts, theme colors, app icons, or the boot screen.
Making a new theme follows the entropy-make-theme skill.

## Theme Commands

```bash
entropy theme list              # Show the themes on offer
entropy theme current           # Show current theme
entropy theme set <name>        # Apply theme ("Tokyo Night" and "tokyo-night" both work)
entropy theme bg next           # Cycle background
entropy theme bg set <path>     # Use any image or video as the background
entropy theme bg intro <enable|disable>  # Background intros
entropy theme install <url>     # Install from git repo
```

Entropy offers six of the installed themes: entropy, vantablack, tokyo-night, gruvbox, everforest and catppuccin-latte.
`/etc/entropy/themes` names them; add a line for another folder of `/usr/share/entropy/desktop/themes` to bring it back (it needs sudo).
`entropy theme set` takes the unlisted ones too, and the user's own always show. Each of the six has Entropy's wallpapers in its own colors.

Additional user backgrounds for any theme (stock or custom) go in
`~/.config/entropy/backgrounds/<theme-slug>/`.

A theme installed from a git repo keeps everything but what runs code: its
`*.lua`, terminal configs, and `vscode.json` are regenerated from its
`colors.toml` instead, and named on stderr.

To change how Entropy themes an app for every theme, write the template rather
than the theme: `~/.config/entropy/themed/<config-name>.tpl` overrides the
built-in one. See `docs/theming.md` in the Entropy repo.

## Customizing a Stock Theme

Never edit stock themes under `/usr/share/entropy/desktop/themes/` — changes are lost
on update. Two safe options:

**Overlay (preferred for small tweaks):** create a user theme directory with
the SAME slug containing only the files you want to change. When the theme is
applied, the stock theme is copied first and your files win on top:

```bash
mkdir -p ~/.config/entropy/themes/gruvbox
cp /usr/share/entropy/desktop/themes/gruvbox/colors.toml ~/.config/entropy/themes/gruvbox/
# Edit the copied colors.toml, then re-apply:
entropy theme set gruvbox
```

**Fork:** copy the whole stock theme under a new name for a fully independent
variant:

```bash
cp -r /usr/share/entropy/desktop/themes/gruvbox ~/.config/entropy/themes/gruvbox-custom
# Edit ~/.config/entropy/themes/gruvbox-custom/, then:
entropy theme set gruvbox-custom
```

## Fonts

```bash
entropy font list               # Available fonts
entropy font current            # Current font
entropy font set <name>         # Change the monospace font used everywhere
entropy font cjk [jp|kr|sc|tc|hk|default]  # Glyph forms for Chinese, Japanese, and Korean text
```

`entropy font list` shows installed Nerd Fonts; a new one comes from the menu's Programs > Fonts, or `entropy programs add NAME` (`entropy programs list` names them).

## App Icons

Icon sets are chosen apart from themes:

```bash
entropy icons list
entropy icons set <name>
entropy icons install <git-repo-url>
```

## Branding

The boot splash, its disk-unlock prompt and the login screen follow the theme's colors on their own. On Apple Silicon the disk-unlock prompt keeps Entropy's default look, and nothing themes it.

Two plain texts are the user's to set, and a change shows at the next start of each:

- `~/.config/entropy/branding/about.txt`: the logo in About (`entropy launch about`), which then opens in a terminal
- `~/.config/entropy/branding/screensaver.txt`: what the screensaver's letters gather into instead of the galaxy (64 lines of 200 letters at most). The same file from `/etc/skel` brings the usual one back.
