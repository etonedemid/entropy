-- The standing picture comes and goes at once: fading out, its dark and its frame would be in the first pictures of a film.
hl.layer_rule({ match = { namespace = "^entropy-capture$" }, no_anim = true, animation = "none" })

-- A picture and an editor for it, as Print is a picture alone. Spectacle makes its window small, whatever the picture, so it opens
-- maximized; its dialogs do not.
o.bind("SHIFT + PRINT", "Edit a screenshot", "entropy-capture-screenshot edit")
hl.on("window.open", function(window)
  if window.class == "spectacle" and window.title:find("%.png.* Spectacle$") and entropy and entropy.windows then
    entropy.windows.maximize(window, true)
  end
end)
