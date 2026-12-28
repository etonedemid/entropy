-- Entropy: after a crash Hyprland is started anew without these settings (recoverycfg.lua), and its start is over when its "Load config"
-- brings them. What waits for the start then comes at once, one time: "begun" is there from then on.
local folder = (os.getenv("XDG_RUNTIME_DIR") or "") .. "/hypr/" .. (os.getenv("HYPRLAND_INSTANCE_SIGNATURE") or "") .. "/"
local function there(name)
  local file = io.open(folder .. name)
  if file then file:close() end
  return file ~= nil
end
local late = there("recoverycfg.lua") and not there("begun")
if late then
  local on, first = hl.on, nil
  hl.on = function(event, what, ...)
    if event == "hyprland.start" then
      hl.timer(function()
        if first == nil then
          first = not there("begun")
          local mark = io.open(folder .. "begun", "w")
          if mark then mark:close() end
        end
        if first then what() end
      end, { type = "oneshot", timeout = 200 })
    end
    return on(event, what, ...)
  end
end

-- Entropy: one program does what was seven commands here, in the right order (docs/start.md). entropy-session.service watches the screens
-- and the drives. Should the program not start at all, a script does it.
hl.on("hyprland.start", function()
  local how = late and " --late" or ""
  os.remove((os.getenv("HOME") or "") .. "/.local/state/entropy/starting")        -- the login came to something (splash/login-session)
  hl.exec_cmd("entropy-start login" .. how .. " || exec /usr/lib/entropy/start/entropy-login" .. how)
end)
