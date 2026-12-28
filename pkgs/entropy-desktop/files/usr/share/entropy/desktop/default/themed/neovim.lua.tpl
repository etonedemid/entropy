return {
  {
    "LazyVim/LazyVim",
    opts = {
      -- From the package entropy-look.
      colorscheme = function()
        require("entropy.theme").set({
          background = "{{ background }}",
          dark_background = "{{ dark_background }}",
          darker_background = "{{ darker_background }}",
          lighter_background = "{{ lighter_background }}",
          foreground = "{{ foreground }}",
          dark_foreground = "{{ dark_foreground }}",
          light_foreground = "{{ light_foreground }}",
          bright_foreground = "{{ bright_foreground }}",
          muted = "{{ muted }}",
          red = "{{ red }}",
          yellow = "{{ yellow }}",
          orange = "{{ orange }}",
          green = "{{ green }}",
          cyan = "{{ cyan }}",
          blue = "{{ blue }}",
          magenta = "{{ magenta }}",
          brown = "{{ brown }}",
          bright_red = "{{ bright_red }}",
          bright_yellow = "{{ bright_yellow }}",
          bright_green = "{{ bright_green }}",
          bright_cyan = "{{ bright_cyan }}",
          bright_blue = "{{ bright_blue }}",
          bright_magenta = "{{ bright_magenta }}",
          accent = "{{ accent }}",
          selection = "{{ selection }}",
          selection_foreground = "{{ selection_foreground }}",
          selection_background = "{{ selection_background }}",
        })
      end,
    },
  },
}
