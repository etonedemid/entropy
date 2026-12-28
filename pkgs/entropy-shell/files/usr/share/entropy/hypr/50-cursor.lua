-- The pointer: ours, made by art/cursor. capitaine-cursors stays installed as the one to fall back to. 32 is 16 cells of 2 pixels, the size of the wallpaper's and the letters'.
hl.env("XCURSOR_THEME", "Entropy")
hl.env("XCURSOR_SIZE", "32")
hl.env("HYPRCURSOR_THEME", "Entropy")
hl.env("HYPRCURSOR_SIZE", "32")
o.exec_on_start("hyprctl setcursor Entropy 32")
