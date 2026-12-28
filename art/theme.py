#!/usr/bin/env python3
# Author: etonedemid
"""Writes the look of programs into entropy-look: the "entropy" theme's program files, what programs outside the theme read
from /etc and /usr, and the marks GTK and Qt draw with.

  python3 theme.py ORIGINALS OUT      ORIGINALS: a root folder with the desktop's first files (build/stable), OUT: pkgs/entropy-look/files

The palette below is the one in docs/look.md. Where the desktop has a template for a program, that template is rendered with
these colors and then corrected; the rest is written here. Run it again when a template changes (`art/build theme`).
Written by hand, and only read here: colors.toml, hyprland.lua, shell.toml.
"""
import json, pathlib, re, sys, zlib

BOX, TEXT, PALE, DIM, FAINT, WELL = "#040202", "#ff6a60", "#ffe8e0", "#a83c3a", "#5c1f22", "#140809"
HOT, BAD = "#e01414", "#ff4848"
NOTE = "#c25a56"        # comments in code: DIM is 3.3:1 on the box, a comment has to be 4.5:1
ORANGE, YELLOW, GREEN, CYAN, BLUE, MAGENTA = "#e8602c", "#e0a040", "#8fb35a", "#4fb8b0", "#8296dc", "#d8609a"
THEME = "usr/share/entropy/desktop/themes/entropy"
FONT = "Entropy Mono"

# The 16 terminal colors: red is ordinary text, white is pale, the others are tuned to sit beside them and stay readable.
ANSI = ["#1c0b0d", BAD, GREEN, YELLOW, BLUE, MAGENTA, CYAN, PALE, DIM, "#ff7a6e", "#b2dc7c", "#ffc966", "#a8b8f4", "#ec80b2", "#80e6dc", PALE]

# Under the names the templates use.
COLORS = dict(mode="dark", theme_type="dark", accent=HOT, background=BOX, dark_background=BOX, darker_background=BOX, lighter_background=WELL,
              foreground=TEXT, dark_foreground=DIM, light_foreground=PALE, bright_foreground=PALE, muted=DIM, brown="#7a3320", orange=ORANGE,
              selection=FAINT, selection_background=PALE, selection_foreground=BOX,
              **dict(zip("red green yellow blue magenta cyan".split(), ANSI[1:7])),
              **{f"bright_{n}": c for n, c in zip("red green yellow blue magenta cyan".split(), ANSI[9:15])})

def mix(a, b, share): return "#" + "".join(f"{round(x + (y - x) * share):02x}" for x, y in zip(bytes.fromhex(a[1:]), bytes.fromhex(b[1:])))
def triple(h): return ",".join(str(b) for b in bytes.fromhex(h[1:]))
def rgba(h): return (*bytes.fromhex(h[1:]), 255)

def render(orig, name, **other):
    """Entropy's template NAME with our colors, the way entropy-theme-set-templates would fill it in."""
    colors = {**COLORS, **other}
    def value(token):
        words = token.split()
        if words[0].startswith("mix"):
            h = mix(colors[words[1]], colors[words[2]], float(words[3].rstrip("%")) / 100); form = words[0][4:]
        else:
            key, form = (words[0].rsplit("_", 1) if words[0].endswith(("_rgb", "_strip")) else (words[0], ""))
            h = colors[key]
        return triple(h) if form == "rgb" else h[1:] if form == "strip" else h
    return re.sub(r"\{\{\s*(.*?)\s*\}\}", lambda m: value(m[1]), (orig / "usr/share/entropy/desktop/default/themed" / f"{name}.tpl").read_text())

def put(out, path, text):
    p = out / path; p.parent.mkdir(parents=True, exist_ok=True); p.write_text(text)

# ---- marks: "#" takes the color of the words around it, "o" the pale one
MARK = {
    "[": "........ ........ ........ ..####.. ..##.... ..##.... ..##.... ..##.... ..##.... ..##.... ..##.... ..##.... ..####.. ........ ........ ........",
    "]": "........ ........ ........ ..####.. ....##.. ....##.. ....##.. ....##.. ....##.. ....##.. ....##.. ....##.. ..####.. ........ ........ ........",
    "(": "........ ........ ........ ....##.. ...##... ..##.... ..##.... ..##.... ..##.... ..##.... ..##.... ...##... ....##.. ........ ........ ........",
    ")": "........ ........ ........ ..##.... ...##... ....##.. ....##.. ....##.. ....##.. ....##.. ....##.. ...##... ..##.... ........ ........ ........",
    "x": "........ ........ ........ ........ ........ oo...oo. oo...oo. .oo.oo.. ..ooo... .oo.oo.. oo...oo. oo...oo. ........ ........ ........ ........",
    "o": "........ ........ ........ ........ ........ .ooooo.. oo...oo. oo...oo. oo...oo. oo...oo. oo...oo. .ooooo.. ........ ........ ........ ........",
    "-": "........ ........ ........ ........ ........ ........ ........ ........ ooooooo. ........ ........ ........ ........ ........ ........ ........",
    "$": "........ ........ ...#.... ...#.... .#####.. ##.#.##. ##.#.... ##.#.... .#####.. ...#.##. ...#.##. ##.#.##. .#####.. ...#.... ...#.... ........",
    ">": "........ ........ ........ ........ .##..... ..##.... ...##... ....##.. .....##. ....##.. ...##... ..##.... .##..... ........ ........ ........",
    "*": "........ ........ ........ ........ ........ ........ .##.##.. ..###... #######. ..###... .##.##.. ........ ........ ........ ........ ........",
    " ": "........ " * 16,
}
ARROW = "................ ................ ................ ................ ................ ................ ..##........##.. ...##......##... ....##....##.... .....##..##..... ......####...... .......##....... ................ ................ ................ ................"
MENU = "................ ................ ................ ..############.. ..############.. ................ ................ ..############.. ..############.. ................ ................ ..############.. ..############.. ................ ................ ................"
# The signs of our title bars (pkgs/entropy-windows/src/letters.cpp), for programs that draw their own.
SIGN = {"minimize": "...... ...... ...... ...... ...... ######", "maximize": "###### #....# #....# #....# #....# ######", "restore": "..#### ..#..# ####.# #..### #..#.. ####..",
        "close": "#....# .#..#. ..##.. ..##.. .#..#. #....#"}

def rows(mark): return mark.split()
def word(letters): return ["".join(parts) for parts in zip(*(rows(MARK[c]) for c in letters))]
def turn(r): return ["".join(col) for col in zip(*r[::-1])]

def picture(path, lines, colors, scale=1):
    from PIL import Image
    im = Image.new("RGBA", (len(lines[0]), len(lines))); im.putdata([colors.get(c, (0, 0, 0, 0)) for r in lines for c in r])
    im.resize((im.width * scale, im.height * scale), Image.NEAREST).save(path, optimize=True)

def marks(out):
    """GTK colors a *.symbolic.png itself: black is the color of the text, red the first color of -gtk-icon-palette."""
    d = out / "usr/share/themes/Entropy/assets"; d.mkdir(parents=True, exist_ok=True)
    down = rows(ARROW)
    for name, lines in {
        "check-off": word("[ ]"), "check-on": word("[x]"), "check-some": word("[-]"), "radio-off": word("( )"), "radio-on": word("(o)"), "radio-some": word("(-)"),
        "down": down, "left": turn(down), "up": turn(turn(down)), "right": turn(turn(turn(down))), "menu": rows(MENU), "prompt": word(">"), "section": word("$"),
    }.items(): picture(d / f"{name}.symbolic.png", lines, {"#": (0, 0, 0, 255), "o": (255, 0, 0, 255)})
    blank = "." * 16
    for name, dots in SIGN.items():         # a dot is two pixels
        lines = [blank] * 2 + [".." + "".join(c * 2 for c in r) + ".." for r in dots.split() for _ in "12"] + [blank] * 2
        picture(d / f"{name}.symbolic.png", lines, {"#": (0, 0, 0, 255)})
    for i, stars in enumerate(("*  ", "** ", "***", " **", "  *")): picture(d / f"busy-{i}.symbolic.png", [l.replace("#", "o") for l in word(stars)], {"o": (255, 0, 0, 255)})

# ---- Qt and KDE: a KDE color scheme
def scheme(box, words, dim, hot_words, line, alternate=None):
    names = {"BackgroundNormal": box, "BackgroundAlternate": alternate or box, "ForegroundNormal": words, "ForegroundInactive": dim, "ForegroundActive": hot_words, "ForegroundLink": hot_words,
             "ForegroundVisited": words, "ForegroundNegative": BAD if words == TEXT else words, "ForegroundNeutral": hot_words, "ForegroundPositive": hot_words, "DecorationFocus": line, "DecorationHover": line,
             # Message strips and the like: without these KDE mixes its own brown and green.
             **{f"Background{n}": WELL if words == TEXT else box for n in ("Active", "Link", "Visited", "Negative", "Neutral", "Positive")}}
    return "\n".join(f"{k}={triple(v)}" for k, v in names.items())

def qt(out):
    """KDE programs read a second group when their window is not in front; without one they fall back to the home's kdeglobals."""
    plain, turned = scheme(BOX, TEXT, DIM, PALE, PALE), scheme(PALE, BOX, BOX, BOX, BOX)
    groups = {"Window": plain, "View": plain, "Button": plain, "Header": plain, "Complementary": plain, "Selection": turned, "Tooltip": turned}
    put(out, f"{THEME}/qtengine.colors", "\n".join([
        "# Made by art/theme.py. Qt and KDE programs take their colors from here, through qtengine (docs/programs.md).",
        "[General]\nColorScheme=Entropy\nName=Entropy\n", "[KDE]\ncontrast=0\n",
        "[ColorEffects:Disabled]\nEnable=true\nIntensityEffect=0\nColorEffect=0\nContrastEffect=1\nContrastAmount=0.55\n",
        "[ColorEffects:Inactive]\nEnable=false\nChangeSelectionColor=false\n",
        "# What a palette has no name for. Only the Entropy style reads it.",
        "[Entropy]\n" + "\n".join(f"{k}={triple(v)}" for k, v in {"Pale": PALE, "Dim": DIM, "Faint": FAINT, "Well": WELL, "Hot": HOT, "Bad": BAD}.items()) + "\n",
        *(f"[Colors:{name}]\n{body}\n\n[Colors:{name}][Inactive]\n{body}\n" for name, body in groups.items()),
        f"[WM]\nactiveBackground={triple(BOX)}\nactiveBlend={triple(BOX)}\nactiveForeground={triple(PALE)}\ninactiveBackground={triple(BOX)}\ninactiveBlend={triple(BOX)}\ninactiveForeground={triple(DIM)}\n"]))
    # A few KDE programs (Gwenview) look for the colors in kdeglobals only. These stand where the session has no colors of
    # the theme in use (hypr/40-programs.lua): locked here, they would stay red under every theme.
    put(out, "etc/xdg/kdeglobals", "\n".join([
        "# Made by art/theme.py. KDE programs in this system; [$i] keeps the kdeglobals in the home, which belongs to the other system's desktop, out of it.",
        # "Open Terminal Here" looks for Konsole, which is not here, also when the home names it.
        "[General]\nTerminalApplication[$i]=foot\nTerminalService[$i]=foot.desktop\n",
        "[KDE][$i]\nAnimationDurationFactor=0\nShowIconsInMenuItems=false\nShowIconsOnPushButtons=false\nSingleClick=false\ncontrast=0\nwidgetStyle=Entropy\n",
        "[Toolbar style][$i]\nToolButtonStyle=TextBesideIcon\n", "[Icons][$i]\nTheme=Entropy\n",
        *(f"[Colors:{name}]\n{body}\n\n[Colors:{name}][Inactive]\n{body}\n" for name, body in groups.items())]))

# ---- terminals
def terminals(orig, out):
    put(out, f"{THEME}/foot.ini", "\n".join(["[colors-dark]", "# The start-up log's red for ordinary text; what one types and what stands out is pale.",
        f"foreground={TEXT[1:]}", f"background={BOX[1:]}", f"selection-foreground={BOX[1:]}", f"selection-background={PALE[1:]}", "", f"cursor={BOX[1:]} {PALE[1:]}", "",
        *(f"regular{i}={c[1:]}" for i, c in enumerate(ANSI[:8])), "",
        # Faint text stays on the palette: faint pale is the plain red (Claude Code's second voice), not a pinkish gray.
        f"dim1={DIM[1:]}", f"dim7={TEXT[1:]}", "", *(f"bright{i}={c[1:]}" for i, c in enumerate(ANSI[8:]))]) + "\n")
    for name, black, white in (("alacritty.toml", 'black = "%s"', 'white = "%s"'), ("ghostty.conf", "palette = 0=%s", "palette = 7=%s"), ("kitty.conf", "color0 %s", "color7 %s")):
        # Black text must still show on the box, and white is pale, as in foot: the templates give them the ground and the text.
        text = render(orig, name).replace(black % BOX, black % ANSI[0], 1).replace(white % TEXT, white % PALE, 1)
        if name == "ghostty.conf": text += f'font-family = "{FONT}"\nfont-size = 15\ncursor-style = block\ncursor-style-blink = true\n'
        put(out, f"{THEME}/{name}", text)

# ---- code: few hues, mostly red. Plain 7.4:1, comments 4.8:1. No slant and no smeared bold: the font has no italic.
CODE = dict(keyword=PALE, string=YELLOW, number=ORANGE, type=MAGENTA, function="#ffb0a0", macro=CYAN, comment=NOTE)
SCOPES = {
    "comment": "comment punctuation.definition.comment string.comment",
    "keyword": "keyword storage storage.type storage.modifier keyword.control keyword.operator.new keyword.operator.expression variable.language.this constant.language.import-export-all",
    "string": "string punctuation.definition.string markup.inline.raw",
    "number": "constant.numeric constant.language constant.character support.constant variable.other.constant variable.other.enummember",
    "type": "entity.name.type entity.name.class entity.other.inherited-class support.type support.class storage.type.built-in storage.type.primitive keyword.type entity.name.namespace entity.name.scope-resolution",
    "function": "entity.name.function support.function meta.function-call.generic variable.function",
    "macro": "meta.preprocessor keyword.control.directive entity.name.function.preprocessor entity.name.function.decorator punctuation.definition.decorator meta.decorator",
}
TEXTUAL = "variable meta.embedded punctuation keyword.operator meta.preprocessor.macro variable.parameter entity.name.tag meta.template.expression"

def vscode(orig, out):
    theme = json.loads(render(orig, "vscode-theme.json", muted=NOTE))
    theme["name"] = "Entropy"
    theme["tokenColors"] = [{"scope": TEXTUAL.split(), "settings": {"foreground": TEXT, "fontStyle": ""}},
        *({"scope": s.split(), "settings": {"foreground": CODE[k], "fontStyle": ""}} for k, s in SCOPES.items()),
        {"scope": ["invalid", "invalid.illegal"], "settings": {"foreground": BAD, "fontStyle": "underline"}},
        {"scope": ["markup.heading", "entity.name.section"], "settings": {"foreground": PALE}},
        {"scope": ["markup.inserted"], "settings": {"foreground": GREEN}}, {"scope": ["markup.deleted"], "settings": {"foreground": BAD}},
        {"scope": ["markup.changed"], "settings": {"foreground": YELLOW}}, {"scope": ["markup.underline.link"], "settings": {"foreground": TEXT, "fontStyle": "underline"}},
        {"scope": ["markup.italic", "markup.bold"], "settings": {"foreground": PALE, "fontStyle": ""}}]
    theme["semanticTokenColors"] = {
        **{k: CODE["type"] for k in "class interface enum struct type typeParameter namespace".split()}, "type.defaultLibrary": CODE["type"],
        **{k: CODE["function"] for k in ("function", "method", "function.defaultLibrary")}, "macro": CYAN, "decorator": CYAN,
        **{k: TEXT for k in ("variable", "parameter", "property", "variable.readonly", "property.readonly", "operator")},
        "keyword": CODE["keyword"], "string": YELLOW, "number": ORANGE, "boolean": ORANGE, "regexp": ORANGE, "enumMember": ORANGE, "comment": NOTE}
    c = theme["colors"]
    for key in ("list.activeSelectionBackground", "list.focusBackground", "quickInputList.focusBackground", "menu.selectionBackground", "menubar.selectionBackground",
                "editorSuggestWidget.selectedBackground", "button.hoverBackground", "statusBarItem.focusBorder", "terminal.selectionBackground"): c[key] = PALE
    for key in ("list.activeSelectionForeground", "list.focusForeground", "list.activeSelectionIconForeground", "list.focusHighlightForeground", "quickInputList.focusForeground",
                "quickInputList.focusIconForeground", "menu.selectionForeground", "menubar.selectionForeground", "editorSuggestWidget.selectedForeground", "editorSuggestWidget.selectedIconForeground",
                "editorSuggestWidget.focusHighlightForeground", "button.foreground", "badge.foreground", "activityBarBadge.foreground", "terminal.selectionForeground", "button.hoverForeground"): c[key] = BOX
    for key in ("widget.shadow", "scrollbar.shadow", "list.focusOutline", "list.inactiveFocusOutline", "toolbar.hoverOutline"): c[key] = "#00000000"
    c.update({
        "focusBorder": PALE, "selection.background": FAINT, "contrastActiveBorder": None,
        # Selected code stays colored, so its ground is dark: a theme cannot turn the letters over in the editor.
        "editor.selectionBackground": FAINT, "editor.inactiveSelectionBackground": WELL, "editor.selectionHighlightBackground": FAINT + "80",
        "editor.lineHighlightBackground": WELL, "editor.lineHighlightBorder": WELL,
        "editorCursor.foreground": PALE, **{f"editorBracketHighlight.foreground{i}": TEXT for i in range(1, 7)},
        # Marks of the word under the caret are gray where a theme says nothing, in the text and beside the scroll bar.
        **{f"editor.{k}Background": FAINT for k in ("wordHighlight", "wordHighlightStrong", "wordHighlightText")},
        **{f"editorOverviewRuler.{k}Foreground": DIM for k in ("wordHighlight", "wordHighlightStrong", "wordHighlightText", "selectionHighlight", "findMatch", "rangeHighlight")}, "editorLineNumber.foreground": DIM, "editorLineNumber.activeForeground": PALE,
        "list.inactiveSelectionBackground": FAINT, "list.hoverBackground": WELL, "list.highlightForeground": PALE,
        "tab.activeBackground": HOT, "tab.activeForeground": BOX, "tab.activeBorder": HOT, "tab.activeBorderTop": HOT, "tab.inactiveForeground": DIM,
        "tab.unfocusedActiveBackground": FAINT, "tab.unfocusedActiveForeground": PALE, "tab.hoverBackground": WELL,
        "statusBar.background": BOX, "statusBar.foreground": TEXT, "statusBar.debuggingBackground": HOT, "statusBar.debuggingForeground": BOX,
        "statusBarItem.remoteBackground": HOT, "statusBarItem.remoteForeground": BOX,
        "activityBar.activeBackground": WELL, "activityBar.activeBorder": PALE,
        "input.border": FAINT, "dropdown.border": FAINT, "button.border": "#00000000", "button.background": HOT,
        "button.secondaryBackground": FAINT, "button.secondaryForeground": PALE, "button.secondaryHoverBackground": DIM,
        "scrollbarSlider.background": FAINT, "scrollbarSlider.hoverBackground": DIM, "scrollbarSlider.activeBackground": TEXT,
        **{f"terminal.ansi{n}": ANSI[i] for i, n in enumerate("Black Red Green Yellow Blue Magenta Cyan White BrightBlack BrightRed BrightGreen BrightYellow BrightBlue BrightMagenta BrightCyan BrightWhite".split())},
        "terminal.foreground": TEXT, "terminal.background": BOX, "terminalCursor.foreground": PALE})
    # The newer tabs have names of their own. The panel and side ones (and the activity bar, which follows them) paint no
    # background of their own on every one, so their letters stay light.
    c.update({"modernTab.activeBackground": FAINT, "modernTab.activeForeground": PALE, "modernTab.hoverBackground": WELL, "modernTab.hoverForeground": PALE,
        "modernEditorTab.activeBackground": HOT, "modernEditorTab.activeForeground": BOX, "modernEditorTab.hoverBackground": WELL, "modernEditorTab.hoverForeground": PALE,
        "modernEditorTab.activeHoverBackground": HOT, "modernEditorTab.activeActionBackground": HOT, "modernEditorTab.activeHoverActionBackground": HOT})
    theme["colors"] = {k: v for k, v in c.items() if v is not None}
    text = json.dumps(theme, indent=2) + "\n"
    put(out, f"{THEME}/vscode-theme.json", text)
    # 20 px, not 16: Electron's drawing at 16 fills the gaps in m and w.
    # A built-in extension: VS Code gets the theme and the font as its own defaults, so nothing is written into the home.
    # Its name is not "Entropy": that is what entropy-theme-set-vscode calls the theme it writes, and of two with one name VS Code takes this one.
    ext = "usr/share/code/resources/app/extensions/entropy-look"
    put(out, f"{ext}/themes/entropy.json", text)
    package = {"name": "entropy-look", "displayName": "Entropy", "description": "Entropy's theme and font, as defaults",
        "publisher": "entropy", "license": "MIT", "engines": {"vscode": "*"}, "categories": ["Themes"],
        "contributes": {"themes": [{"id": "Entropy Look", "label": "Entropy Look", "uiTheme": "vs-dark", "path": "./themes/entropy.json"}],
            "configurationDefaults": {"workbench.colorTheme": "Entropy Look", "editor.fontFamily": f"'{FONT}', monospace", "editor.fontSize": 20, "editor.lineHeight": 20,
                "editor.cursorStyle": "block", "editor.cursorBlinking": "blink", "editor.cursorSmoothCaretAnimation": "off", "editor.smoothScrolling": False,
                "editor.fontLigatures": False, "editor.roundedSelection": False, "editor.minimap.enabled": False,
                "terminal.integrated.fontFamily": f"'{FONT}', monospace", "terminal.integrated.fontSize": 20, "terminal.integrated.cursorBlinking": True,
                "markdown.preview.fontFamily": f"'{FONT}', monospace", "markdown.preview.fontSize": 16, "debug.console.fontSize": 16,
                "workbench.reduceMotion": "on", "workbench.startupEditor": "none",
                "terminal.integrated.initialHint": False,
                # git would paint a tab's name orange or green on the red of the open tab.
                "workbench.editor.decorations.colors": False,
                # Copilot's panel, its sign-in buttons and offers of more extensions are not part of an editor here.
                "chat.disableAIFeatures": True, "workbench.secondarySideBar.defaultVisibility": "hidden",
                "extensions.ignoreRecommendations": True}}}
    # VS Code keeps what it read about an extension until the version changes, so the version follows the content.
    package["version"] = f"1.0.{zlib.crc32((text + json.dumps(package)).encode())}"
    put(out, f"{ext}/package.json", json.dumps(package, indent=2) + "\n")

# GTK's text editors colour code with their own schemes; this is the one of this system (dconf picks it for Text Editor).
def sourceview(orig, out):
    styles = dict(text=(TEXT, BOX), cursor=(PALE,), selection=(BOX, PALE), **{"current-line": (None, WELL), "current-line-number": (PALE, WELL), "line-numbers": (DIM, BOX), "right-margin": (FAINT, WELL),
        "bracket-match": (BOX, DIM), "bracket-mismatch": (BOX, BAD), "search-match": (BOX, YELLOW), "background-pattern": (None, WELL)},
        **{f"def:{k}": (c,) for k, c in {"comment": NOTE, "shebang": NOTE, "doc-comment-element": NOTE, "keyword": PALE, "statement": PALE, "string": YELLOW, "character": YELLOW, "number": ORANGE,
           "decimal": ORANGE, "base-n-integer": ORANGE, "floating-point": ORANGE, "boolean": ORANGE, "constant": ORANGE, "special-char": ORANGE, "type": MAGENTA, "function": CODE["function"],
           "builtin": CODE["function"], "preprocessor": CYAN, "identifier": TEXT, "operator": TEXT, "error": BAD, "note": YELLOW, "heading": PALE, "link-text": TEXT, "inserted-line": GREEN,
           "removed-line": BAD, "changed-line": YELLOW, "diff-location": CYAN}.items()})
    lines = ["<?xml version='1.0' encoding='utf-8'?>", "<!-- Made by art/theme.py. -->", '<style-scheme id="entropy" name="Entropy" version="1.0">',
             "  <author>etonedemid</author>", "  <description>The start-up log's colors</description>", '  <metadata><property name="variant">dark</property></metadata>']
    for name, (fg, *bg) in styles.items():
        lines.append(f'  <style name="{name}"' + (f' foreground="{fg}"' if fg else "") + (f' background="{bg[0]}"' if bg else "") + "/>")
    put(out, "usr/share/gtksourceview-5/styles/entropy.xml", "\n".join(lines + ["</style-scheme>"]) + "\n")
    # Meld is built on version 4, which refuses <metadata>, and takes the colors of its change blocks from the scheme too; its own are blue and gray.
    tint = lambda c, share: mix(BOX, c, share)
    meld = {f"meld:{k}": dict(background=tint(c, .2), foreground=tint(c, .75), **{"line-background": tint(c, .35)})
            for k, c in {"insert": GREEN, "delete": BAD, "replace": YELLOW, "conflict": HOT, "error": ORANGE}.items()}
    meld |= {"meld:inline": dict(background=tint(YELLOW, .42)), "meld:current-line-highlight": dict(foreground=PALE, background=WELL),
             "meld:current-chunk-highlight": dict(background=WELL), "meld:overscroll": dict(background=WELL), "meld:unknown-text": dict(foreground=DIM),
             "meld:dimmed": dict(foreground=DIM), "meld:syncpoint-outline": dict(foreground=PALE), "map-overlay": dict(background="#rgba(255, 106, 96, 0.25)"),
             "draw-spaces": dict(foreground=FAINT)}
    lines += [f'  <style name="{name}" ' + " ".join(f'{k}="{v}"' for k, v in a.items()) + "/>" for name, a in meld.items()]
    put(out, "usr/share/gtksourceview-4/styles/entropy.xml", "\n".join([l for l in lines if "<metadata>" not in l] + ["</style-scheme>"]) + "\n")

# Neovim without a configuration of its own: the same colors, made here so it needs no plugin.
def neovim(orig, out):
    plain = dict(Normal=(TEXT, BOX), NormalFloat=(TEXT, BOX), FloatBorder=(FAINT, BOX), Comment=(NOTE,), Constant=(ORANGE,), String=(YELLOW,), Character=(YELLOW,), Number=(ORANGE,),
        Boolean=(ORANGE,), Identifier=(TEXT,), Function=(CODE["function"],), Statement=(PALE,), Keyword=(PALE,), Operator=(TEXT,), PreProc=(CYAN,), Type=(MAGENTA,), Special=(ORANGE,),
        Delimiter=(TEXT,), Error=(BAD,), Todo=(BOX, YELLOW), Title=(PALE,), Directory=(PALE,), Cursor=(BOX, PALE), Visual=(BOX, PALE), Search=(BOX, YELLOW), CurSearch=(BOX, PALE),
        IncSearch=(BOX, PALE), MatchParen=(BOX, DIM), LineNr=(DIM,), CursorLineNr=(PALE,), CursorLine=(None, WELL), CursorColumn=(None, WELL), ColorColumn=(None, WELL),
        SignColumn=(None, BOX), Folded=(NOTE, WELL), FoldColumn=(DIM,), StatusLine=(BOX, HOT), StatusLineNC=(DIM, WELL), TabLine=(DIM, BOX), TabLineSel=(BOX, HOT), TabLineFill=(None, BOX),
        WinSeparator=(FAINT,), Pmenu=(TEXT, WELL), PmenuSel=(BOX, PALE), PmenuSbar=(None, WELL), PmenuThumb=(None, DIM), NonText=(FAINT,), Whitespace=(FAINT,), EndOfBuffer=(FAINT,),
        Conceal=(DIM,), SpecialKey=(DIM,), ModeMsg=(PALE,), MoreMsg=(PALE,), Question=(PALE,), ErrorMsg=(BOX, HOT), WarningMsg=(YELLOW,), WildMenu=(BOX, PALE), QuickFixLine=(None, FAINT),
        DiffAdd=(None, mix(BOX, GREEN, .2)), DiffChange=(None, mix(BOX, YELLOW, .15)), DiffText=(None, mix(BOX, YELLOW, .35)), DiffDelete=(DIM, mix(BOX, BAD, .15)),
        Added=(GREEN,), Changed=(YELLOW,), Removed=(BAD,), DiagnosticError=(BAD,), DiagnosticWarn=(YELLOW,), DiagnosticInfo=(PALE,), DiagnosticHint=(CYAN,), DiagnosticOk=(GREEN,))
    links = {"@variable": "Identifier", "@variable.builtin": "Keyword", "@variable.parameter": "Identifier", "@property": "Identifier", "@constructor": "Function", "@module": "Type",
             "@type.builtin": "Type", "@function.builtin": "Function", "@function.macro": "PreProc", "@constant.builtin": "Constant", "@string.escape": "Special", "@tag": "Keyword",
             "@tag.attribute": "Type", "@punctuation": "Delimiter", "@markup.heading": "Title", "@markup.raw": "String", "@markup.link": "Delimiter"}
    lines = ["-- Made by art/theme.py.", 'vim.cmd("highlight clear")', 'vim.g.colors_name = "entropy"', "vim.o.termguicolors = true", "local hl = vim.api.nvim_set_hl"]
    for name, (fg, *bg) in plain.items():
        parts = ([f'fg = "{fg}"'] if fg else []) + ([f'bg = "{bg[0]}"'] if bg else []) + (["underline = true"] if name == "Error" else [])
        lines.append(f'hl(0, "{name}", {{ {", ".join(parts)} }})')
    lines += [f'hl(0, "{a}", {{ link = "{b}" }})' for a, b in links.items()]
    lines += [f'vim.g.terminal_color_{i} = "{c}"' for i, c in enumerate(ANSI)]
    put(out, "usr/share/nvim/site/colors/entropy.lua", "\n".join(lines) + "\n")

def others(orig, out):
    T = f"{THEME}/"
    put(out, T + "neovim.lua", 'return {\n  {\n    "LazyVim/LazyVim",\n    opts = {\n      colorscheme = "entropy",\n    },\n  },\n}\n')
    put(out, T + "helix.toml", render(orig, "helix.toml", muted=NOTE, magenta=PALE, blue=CODE["function"], yellow=MAGENTA, green=YELLOW, cyan=TEXT, lighter_background=WELL))
    claude = json.loads(render(orig, "claude.json", muted=DIM))
    claude["name"] = "Entropy"
    claude["overrides"].update({
        "claude": BAD, "claudeShimmer": TEXT, "text": TEXT, "inverseText": BOX, "inactive": NOTE, "inactiveShimmer": TEXT, "subtle": DIM, "suggestion": PALE, "permission": PALE,
        "permissionShimmer": "#ffffff", "remember": ORANGE, "success": GREEN, "error": BAD, "warning": YELLOW, "warningShimmer": "#ffc966", "merged": MAGENTA,
        "promptBorder": DIM, "promptBorderShimmer": TEXT, "planMode": CYAN, "autoAccept": ORANGE, "bashBorder": PALE, "ide": CYAN, "selectionBg": FAINT,
        "userMessageBackground": WELL, "userMessageBackgroundHover": WELL, "bashMessageBackgroundColor": WELL, "memoryBackgroundColor": WELL, "composerSidebarBackground": WELL,
        "rate_limit_fill": HOT, "rate_limit_empty": FAINT, "briefLabelYou": PALE, "briefLabelClaude": BAD})
    put(out, T + "claude.json", json.dumps(claude, indent=2) + "\n")
    for name in ("obsidian.css", "pi.json", "hermes.yaml", "herdr-app.json", "t3code.css", "t3code.json"):
        put(out, T + name, render(orig, name, muted=DIM if name != "obsidian.css" else NOTE))
    with (out / T / "obsidian.css").open("a") as f:
        f.write(f'\n/* Entropy: one font, square corners, no shadows. */\nbody {{ --font-interface-theme: "{FONT}"; --font-text-theme: "{FONT}"; --font-monospace-theme: "{FONT}";\n'
                "  --radius-s: 0px; --radius-m: 0px; --radius-l: 0px; --radius-xl: 0px; --shadow-s: none; --shadow-l: none; --input-shadow: none; --input-shadow-hover: none; }\n")
    put(out, T + "chromium.theme", triple(BOX) + "\n")
    put(out, T + "gum_env.lua", render(orig, "gum_env.lua", muted=DIM, accent=TEXT) + "".join(f'hl.env("{k}", "{v}")\n' for k, v in {
        "GUM_CHOOSE_CURSOR": "> ", "GUM_FILTER_INDICATOR": ">", "GUM_CHOOSE_SELECTED_PREFIX": "[x] ", "GUM_CHOOSE_UNSELECTED_PREFIX": "[ ] ", "GUM_CHOOSE_CURSOR_PREFIX": "[ ] ",
        "GUM_FILTER_SELECTED_PREFIX": "[x] ", "GUM_FILTER_UNSELECTED_PREFIX": "[ ] ", "GUM_SPIN_SPINNER": "line", "GUM_INPUT_PROMPT": "> ", "GUM_FILTER_PROMPT": "> "}.items()))
    # The screen-share picker: their classes, drawn as our boxes.
    put(out, T + "hyprland-preview-share-picker.css", f"""/* Made by art/theme.py. */
* {{ all: unset; font-family: "{FONT}"; font-size: 16px; color: {TEXT}; }}
.window {{ background: {BOX}; padding: 20px; }}
tabs {{ padding: 0 0 10px; }}
tabs > tab {{ margin-right: 10px; padding: 0 10px; min-height: 28px; }}
tabs > tab > .tab-label {{ color: {TEXT}; }}
tabs > tab:hover {{ box-shadow: inset 0 0 0 1px {PALE}; }}
tabs > tab:checked {{ background: {HOT}; }}
tabs > tab:checked > .tab-label {{ color: {BOX}; }}
tabs > tab:focus {{ background: {PALE}; }}
tabs > tab:focus > .tab-label {{ color: {BOX}; }}
.page {{ padding: 10px 0; }}
.image-label {{ padding: 4px; }}
flowboxchild > .card, button > .card {{ border: 2px solid {FAINT}; background-color: {BOX}; padding: 4px; }}
flowboxchild:hover > .card, button:hover > .card {{ border-color: {PALE}; }}
flowboxchild:focus > .card, flowboxchild:selected > .card, flowboxchild:active > .card, button:focus > .card, button:selected > .card, button:active > .card {{ border-color: {PALE}; background-color: {PALE}; }}
flowboxchild:focus .image-label, flowboxchild:selected .image-label, button:focus .image-label, button:selected .image-label {{ color: {BOX}; }}
.region-button {{ padding: 4px 20px; box-shadow: inset 0 0 0 1px {DIM}; }}
.region-button:hover {{ box-shadow: inset 0 0 0 1px {PALE}; }}
.region-button:focus {{ background: {PALE}; }}
.region-button:focus > label {{ color: {BOX}; }}
.region-button:disabled > label {{ color: {DIM}; }}
scrollbar slider {{ background: {FAINT}; min-width: 6px; min-height: 6px; }}
""")
    put(out, T + "btop.theme", "# Made by art/theme.py: frames stay dark, words are red, numbers pale.\n" + "".join(f'theme[{k}]="{v}"\n' for k, v in dict(
        main_bg=BOX, main_fg=TEXT, title=PALE, hi_fg=PALE, selected_bg=PALE, selected_fg=BOX, inactive_fg=DIM, graph_text=TEXT, meter_bg=WELL, proc_misc=PALE,
        cpu_box=DIM, mem_box=FAINT, net_box=FAINT, proc_box=FAINT, div_line=FAINT,
        **{f"{k}_{step}": c for k, three in {"temp": (DIM, ORANGE, BAD), "cpu": (DIM, TEXT, PALE), "free": (FAINT, DIM, TEXT), "cached": (FAINT, DIM, ORANGE), "available": (FAINT, DIM, TEXT),
            "used": (DIM, HOT, BAD), "download": (DIM, HOT, TEXT), "upload": (DIM, TEXT, PALE), "process": (PALE, TEXT, BAD)}.items() for step, c in zip(("start", "mid", "end"), three)},
        **{f"gradient_color_{i}": c for i, c in enumerate((BOX, WELL, FAINT, DIM, NOTE, TEXT, "#ffb0a0", PALE))}).items()))
    # The input method: its candidates as a box with the chosen one in reverse.
    panel = f"""[Metadata]
Name=Entropy
Version=1
Author=etonedemid
Description=Made by art/theme.py
ScaleWithDPI=False

[InputPanel]
NormalColor={TEXT}
HighlightCandidateColor={BOX}
HighlightColor={BOX}
HighlightBackgroundColor={PALE}

[InputPanel/Background]
Color={BOX}
BorderColor={FAINT}
BorderWidth=2

[InputPanel/Highlight]
Color={PALE}

[Menu]
NormalColor={TEXT}
HighlightCandidateColor={BOX}

[Menu/Background]
Color={BOX}
BorderColor={FAINT}
BorderWidth=2

[Menu/Highlight]
Color={PALE}

[Menu/Separator]
Color={FAINT}
""" + "".join(f"\n[{g}]\nLeft={x}\nRight={x}\nTop={y}\nBottom={y}\n" for g, x, y in (("InputPanel/TextMargin", 10, 4), ("InputPanel/ContentMargin", 4, 4), ("InputPanel/Highlight/Margin", 10, 4),
                                                                                  ("Menu/TextMargin", 10, 4), ("Menu/ContentMargin", 4, 4), ("Menu/Highlight/Margin", 10, 4)))
    put(out, T + "fcitx5-theme.conf", panel.replace("Name=Entropy", "Name=Entropy"))
    put(out, "usr/share/fcitx5/themes/entropy/theme.conf", panel)
    put(out, "etc/xdg/fcitx5/conf/classicui.conf", f'# Made by art/theme.py. Read unless the home has a classicui.conf of its own.\nTheme=entropy\nDarkTheme=entropy\nUseDarkTheme=False\nUseAccentColor=False\nFont="{FONT} 12"\nMenuFont="{FONT} 12"\nTrayFont="{FONT} 12"\n')

# ---- Kate, KWrite and whatever else is built on KTextEditor: without a theme of ours they show Breeze Dark, which is gray
def ktexteditor(out):
    editor = dict(BackgroundColor=BOX, CodeFolding=WELL, BracketMatching=FAINT, CurrentLine=WELL, IconBorder=BOX, IndentationLine=FAINT, LineNumbers=DIM,
                  CurrentLineNumber=PALE, MarkBookmark=FAINT, MarkBreakpointActive=HOT, MarkBreakpointDisabled=FAINT, MarkBreakpointReached=YELLOW, MarkError=BAD,
                  MarkExecution=FAINT, MarkWarning=YELLOW, ModifiedLines=ORANGE, ReplaceHighlight=FAINT, SavedLines=FAINT, SearchHighlight=FAINT, Separator=FAINT,
                  SpellChecking=BAD, TabMarker=FAINT, TemplateBackground=WELL, TemplateFocusedPlaceholder=FAINT, TemplatePlaceholder=FAINT,
                  TemplateReadOnlyPlaceholder=WELL, TextSelection=PALE, WordWrapMarker=FAINT)
    kinds = {PALE: "Keyword ControlFlow Alert", YELLOW: "String VerbatimString SpecialString Char", ORANGE: "DecVal BaseN Float Constant SpecialChar",
             MAGENTA: "DataType", "#ffb0a0": "Function", CYAN: "Preprocessor Import Extension Attribute Annotation", NOTE: "Comment Documentation CommentVar Information RegionMarker",
             TEXT: "Normal Variable Operator BuiltIn Others", YELLOW: "String VerbatimString SpecialString Char", BAD: "Error Warning"}
    styles = {name: {"text-color": color, "selected-text-color": BOX} for color, names in kinds.items() for name in names.split()}
    put(out, "usr/share/org.kde.syntax-highlighting/themes/entropy.theme",
        json.dumps({"metadata": {"name": "Entropy", "revision": 1}, "editor-colors": editor, "text-styles": styles}, indent=2) + "\n")
    for rc in ("katerc", "kwriterc"):
        put(out, f"etc/xdg/{rc}", "# Made by art/theme.py. The editor's own colors; [$i] keeps the choice in the shared home, made for the other system, out.\n"
                                  "[KTextEditor Renderer]\nAuto Color Theme Selection[$i]=false\nColor Theme[$i]=Entropy\n"
                                  "\n# The overview beside the text marks the page in view with a gray see-through bar. The plain scroll bar does not.\n[KTextEditor View]\nScroll Bar MiniMap=false\n")

def main(orig, out):
    orig, out = pathlib.Path(orig), pathlib.Path(out)
    for step in (terminals, vscode, neovim, sourceview, others): step(orig, out)
    marks(out); qt(out); ktexteditor(out)

if __name__ == "__main__":
    if len(sys.argv) != 3: sys.exit(__doc__)
    main(*sys.argv[1:])
