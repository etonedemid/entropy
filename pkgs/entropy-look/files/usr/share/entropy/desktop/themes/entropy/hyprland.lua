-- Square windows in a frame as thick as a letter's stroke: red on the active one, dark red on the rest.
local active, inactive = "rgb(e01414)", "rgb(3a0f12)"

hl.config({
  general = {
    border_size = 2,
    col = { active_border = active, inactive_border = inactive },
  },
  decoration = {
    rounding = 0,
    shadow = { enabled = false },
  },
  group = {
    col = { border_active = active, border_inactive = inactive },
    -- Tabs are name tags: black on pale for the one in front.
    groupbar = {
      font_family = "Entropy Mono",
      font_size = 20,
      height = 24,
      indicator_height = 0,
      text_color = "rgb(040202)",
      text_color_inactive = "rgb(ff6a60)",
      col = { active = "rgb(ffe8e0)", inactive = "rgb(040202)" },
      gradients = true,
      gradient_rounding = 0,
      rounding = 0,
      gaps_in = 0,
      gaps_out = 0,
    },
  },
  misc = { background_color = "rgb(040202)" },
})

-- Title bars, once their plugin is loaded (/usr/share/entropy/hypr/21-titlebars.lua).
if hl.plugin.entropy_windows then
  hl.config({
    plugin = {
      entropy_windows = {
        height = 28,
        font = "Entropy Mono",
        font_size = 20,
        col = {
          box = "rgb(040202)",
          text = "rgb(ff6a60)",
          pale = "rgb(ffe8e0)",
          dim = "rgb(a83c3a)",
          focus = "rgb(ffe8e0)",
          focus_text = "rgb(040202)",
          hot = "rgb(e01414)",
          hot_text = "rgb(040202)",
        },
      },
    },
  })
end

-- Other themes let the wallpaper through terminals; here they are solid, so text keeps its contrast. The transparency
-- hotkey still works: its rule has to come after ours.
o.window({ tag = "terminal" }, { opacity = "1.0 1.0" })
o.transparent_window({ tag = "transparent" })
