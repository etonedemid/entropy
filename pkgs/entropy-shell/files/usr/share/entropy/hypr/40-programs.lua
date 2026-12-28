-- How programs look. All of it hangs on variables of this session, so the other system on this home sees none of it.
-- docs/programs.md says what reads what, and how to switch it off.
local function first_line(path)
  local f = io.open(path)
  if not f then return nil end
  local line = f:read("l")
  f:close()
  return line
end
local theme = os.getenv("HOME") .. "/.local/state/entropy/current/theme/"

-- The third argument tells systemd and D-Bus too, for what they start.
hl.env("DCONF_PROFILE", "entropy", true)

-- Our program files in the colors of the theme in use (entropy-theme), before the packaged ones, which are in
-- the colors of the entropy theme. Made again here because an update may have brought new ones.
local look = os.getenv("HOME") .. "/.local/state/entropy/look"
local data = os.getenv("XDG_DATA_DIRS")
if not data or data == "" then data = "/usr/local/share:/usr/share" end
if not data:find(look, 1, true) then hl.env("XDG_DATA_DIRS", look .. "/share:" .. data, true) end
hl.on("hyprland.start", function() hl.exec_cmd("entropy-theme programs") end)

-- With this set, libadwaita leaves its own style sheet out.
hl.env("GTK_THEME", first_line(theme .. "gtk.theme") or "Entropy", true)

-- Qt: qtengine reads our settings instead of the home's.
hl.env("QTENGINE_CONFIG", "/etc/xdg/qtengine/config.json", true)

-- KDE programs take colors from kdeglobals before the scheme, and the one in the home belongs to the other system's
-- desktop: ours stands first, written from the theme in use. [$i] keeps the home out of these groups.
local scheme = io.open(theme .. "qtengine.colors")
if scheme then
  local groups, inside = {}, false
  for line in scheme:lines() do
    if line:match("^%[") then
      inside = line:match("^%[Colors:") or line:match("^%[WM%]")
    end
    if inside then groups[#groups + 1] = line:match("^%[") and line .. "[$i]" or line end
  end
  scheme:close()
  local state = os.getenv("HOME") .. "/.local/state/entropy/xdg"
  local out = io.open(state .. "/kdeglobals", "w")
  if not out then
    os.execute("mkdir -p '" .. state .. "'")
    out = io.open(state .. "/kdeglobals", "w")
  end
  if out then
    out:write(table.concat(groups, "\n"), "\n")
    out:close()
    local dirs = os.getenv("XDG_CONFIG_DIRS") or "/etc/xdg"
    if not dirs:find(state, 1, true) then hl.env("XDG_CONFIG_DIRS", state .. ":" .. dirs, true) end
  end
end

-- The processor's own graphics draw the desktop (/usr/share/uwsm/env-hyprland.d/30-entropy-cards): then programs go there too,
-- and the NVIDIA card only does what asks for it (Vulkan games, CUDA, prime-run).
if os.getenv("ENTROPY_DRAWS_ON") == "intel" then
  hl.env("__GLX_VENDOR_LIBRARY_NAME", "mesa", true)
  hl.env("LIBVA_DRIVER_NAME", "iHD", true)
end

-- What command line programs color by. Terminal color numbers, so they follow the theme: 7 is pale, 8 dim, plain is red.
hl.env("LS_COLORS", "di=37:ln=36:so=35:pi=33:ex=32:bd=33:cd=33:or=30;41:mi=30;41:su=30;41:sg=30;43:tw=37:ow=37:st=37:"
  .. "*.tar=33:*.gz=33:*.zst=33:*.xz=33:*.zip=33:*.7z=33:*.png=35:*.jpg=35:*.jpeg=35:*.gif=35:*.webp=35:*.svg=35:*.mp3=36:*.flac=36:*.ogg=36:*.mp4=36:*.mkv=36", true)
hl.env("EZA_COLORS", "ur=90:uw=90:ux=90:ue=90:gr=90:gw=90:gx=90:tr=90:tw=90:tx=90:su=33:sf=33:xa=90:xx=90:"
  .. "sn=37:sb=90:df=37:ds=90:uu=90:uR=31:un=33:gu=90:gn=33:da=90:hd=37;4:di=37:ex=32:ln=36", true)
hl.env("FZF_DEFAULT_OPTS", "--no-bold --no-unicode --border=none --info=inline --prompt='> ' --pointer='>' --marker='x' "
  .. "--color=fg:-1,bg:-1,hl:15,fg+:0,bg+:7,hl+:0,gutter:-1,info:8,prompt:-1,pointer:0,marker:0,spinner:8,header:8,border:8,separator:8,query:7", true)
hl.env("BAT_THEME", "ansi", true)

-- The prompt of bash, unless the home has a starship.toml of its own. zsh and fish bring theirs from /etc.
local own = io.open(os.getenv("HOME") .. "/.config/starship.toml")
if own then own:close() else hl.env("STARSHIP_CONFIG", "/etc/xdg/entropy/starship.toml", true) end

-- lazygit reads these in turn; it fails on a file that is not there.
local lazygit = first_line(look .. "/lazygit.yml") and look .. "/lazygit.yml" or "/etc/xdg/entropy/lazygit.yml"
local mine = io.open(os.getenv("HOME") .. "/.config/lazygit/config.yml")
if mine then
  mine:close()
  lazygit = lazygit .. "," .. os.getenv("HOME") .. "/.config/lazygit/config.yml"
end
hl.env("LG_CONFIG_FILE", lazygit, true)
