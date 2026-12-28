-- Discord (Discord Phoenix with Sunbird). Its look lies in a Sunbird folder of our session, see docs/discord.md.
-- Sunbird takes its folder from PHOENIX_HOME, a link that /usr/lib/entropy/discord/prepare points at ours, or at the
-- person's own when the look is off.
local state = (os.getenv("XDG_STATE_HOME") or (os.getenv("HOME") .. "/.local/state")) .. "/entropy/discord"

-- prepare starts some twenty programs, so not on every reload: when the session starts, before anything in it can start
-- Discord, and at a reload that brings another theme. An update of entropy-discord runs it from a pacman hook.
local function first_line(path)
  local f = io.open(path)
  if not f then return "" end
  local line = f:read("l")
  f:close()
  return line or ""
end
local theme = os.getenv("HOME") .. "/.local/state/entropy/current/theme"
local now = (os.getenv("HYPRLAND_INSTANCE_SIGNATURE") or "") .. " " .. first_line(theme .. ".name") .. " " .. first_line(theme .. ".generation")
local runtime = os.getenv("XDG_RUNTIME_DIR")
local stamp = runtime and runtime .. "/entropy-discord"
local function there(path)                      -- a link that leads nowhere is not there
  local f = io.open(path)
  if f then f:close() end
  return f ~= nil
end
if not stamp or first_line(stamp) ~= now or not there(state .. "/home") then
  -- Hyprland collects the children of its Lua itself, so os.execute never learns how one ended. A word does.
  local run = io.popen("/usr/lib/entropy/discord/prepare >/dev/null 2>&1 && echo made")
  local made = run and run:read("l") == "made"
  if run then run:close() end
  if made and stamp then
    local out = io.open(stamp, "w")
    if out then
      out:write(now, "\n")
      out:close()
    end
  end
end
hl.env("PHOENIX_HOME", state .. "/home", true)

-- Our title bar over it. Should the client ever draw window buttons of its own there, this keeps ours as well.
o.window("^com\\.discord\\.libdiscord$", { tag = "+entropy-bar" })
