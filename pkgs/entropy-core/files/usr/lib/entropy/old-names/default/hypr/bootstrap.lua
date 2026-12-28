-- Author: etonedemid
-- Settings that still have the names of before load through this file, for as long as entropy-move-home could not change them:
-- the login sets OMARCHY_PATH to this folder then (splash/login-session), and so does the check of an update (check-system).
dofile((os.getenv("ENTROPY_PATH") or "/usr/share/entropy/desktop") .. "/default/hypr/bootstrap.lua")
package.preload["default.hypr.omarchy"] = function()
  for _, name in ipairs({ "preinstalled_bindings", "default_gestures", "default_bindings", "monitor_panel_settings", "hooks" }) do
    local was = rawget(_G, "omarchy_" .. name)
    if was ~= nil then rawset(_G, "entropy_" .. name, was) end
  end
  return require("default.hypr.entropy")
end
