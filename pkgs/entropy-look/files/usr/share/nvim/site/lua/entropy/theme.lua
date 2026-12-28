-- Author: etonedemid
-- A theme's colors for Neovim. A theme without a color scheme of its own calls this with its colors (default/themed/neovim.lua.tpl).
local M = {}

local function mix(a, b, part)      -- PART of A over B, both "#rrggbb"
  local out = "#"
  for i = 2, 6, 2 do
    local x, y = tonumber(a:sub(i, i + 1), 16), tonumber(b:sub(i, i + 1), 16)
    out = out .. string.format("%02x", math.floor(x * part + y * (1 - part) + 0.5))
  end
  return out
end

function M.set(c)
  vim.cmd("highlight clear")
  vim.g.colors_name = "entropy-theme"
  vim.o.termguicolors = true
  local bg, raised, chosen = c.background, c.lighter_background, { fg = c.selection_foreground, bg = c.selection_background }
  local groups = {
    Normal = { fg = c.foreground, bg = bg }, NormalFloat = { fg = c.foreground, bg = c.dark_background }, FloatBorder = { fg = c.selection, bg = c.dark_background },
    Comment = { fg = c.muted, italic = true }, Constant = { fg = c.orange }, String = { fg = c.green }, Character = { fg = c.green },
    Number = { fg = c.orange }, Boolean = { fg = c.orange }, Identifier = { fg = c.foreground }, Function = { fg = c.blue },
    Statement = { fg = c.magenta }, Keyword = { fg = c.magenta }, Operator = { fg = c.cyan }, PreProc = { fg = c.cyan },
    Type = { fg = c.yellow }, Special = { fg = c.bright_cyan }, Delimiter = { fg = c.light_foreground }, Underlined = { underline = true },
    Error = { fg = c.red, underline = true }, Todo = { fg = bg, bg = c.yellow }, Title = { fg = c.accent, bold = true }, Directory = { fg = c.blue },
    Cursor = { fg = bg, bg = c.bright_foreground }, Visual = chosen, Search = { fg = bg, bg = c.yellow }, CurSearch = { fg = bg, bg = c.accent },
    IncSearch = { fg = bg, bg = c.accent }, MatchParen = { fg = c.bright_foreground, bg = c.selection, bold = true },
    LineNr = { fg = c.muted }, CursorLineNr = { fg = c.bright_foreground }, CursorLine = { bg = raised }, CursorColumn = { bg = raised },
    ColorColumn = { bg = raised }, SignColumn = { bg = bg }, Folded = { fg = c.muted, bg = raised }, FoldColumn = { fg = c.muted },
    StatusLine = { fg = bg, bg = c.accent }, StatusLineNC = { fg = c.dark_foreground, bg = raised }, TabLine = { fg = c.dark_foreground, bg = bg },
    TabLineSel = { fg = bg, bg = c.accent }, TabLineFill = { bg = bg }, WinSeparator = { fg = c.selection },
    Pmenu = { fg = c.foreground, bg = raised }, PmenuSel = chosen, PmenuSbar = { bg = raised }, PmenuThumb = { bg = c.muted },
    NonText = { fg = c.selection }, Whitespace = { fg = c.selection }, EndOfBuffer = { fg = c.selection }, Conceal = { fg = c.muted }, SpecialKey = { fg = c.muted },
    ModeMsg = { fg = c.bright_foreground }, MoreMsg = { fg = c.bright_foreground }, Question = { fg = c.bright_foreground },
    ErrorMsg = { fg = c.red }, WarningMsg = { fg = c.yellow }, WildMenu = chosen, QuickFixLine = { bg = c.selection },
    DiffAdd = { bg = mix(c.green, bg, 0.2) }, DiffChange = { bg = mix(c.yellow, bg, 0.15) }, DiffText = { bg = mix(c.yellow, bg, 0.35) },
    DiffDelete = { fg = c.red, bg = mix(c.red, bg, 0.2) }, Added = { fg = c.green }, Changed = { fg = c.yellow }, Removed = { fg = c.red },
    DiagnosticError = { fg = c.red }, DiagnosticWarn = { fg = c.yellow }, DiagnosticInfo = { fg = c.blue }, DiagnosticHint = { fg = c.cyan }, DiagnosticOk = { fg = c.green },
  }
  for name, of in pairs({ ["@variable"] = "Identifier", ["@variable.builtin"] = "Keyword", ["@variable.parameter"] = "Identifier", ["@property"] = "Identifier",
    ["@constructor"] = "Function", ["@module"] = "Type", ["@type.builtin"] = "Type", ["@function.builtin"] = "Function", ["@function.macro"] = "PreProc",
    ["@constant.builtin"] = "Constant", ["@string.escape"] = "Special", ["@tag"] = "Keyword", ["@tag.attribute"] = "Type", ["@punctuation"] = "Delimiter",
    ["@markup.heading"] = "Title" }) do groups[name] = { link = of } end
  for name, look in pairs(groups) do vim.api.nvim_set_hl(0, name, look) end
  for i, color in ipairs({ c.darker_background, c.red, c.green, c.yellow, c.blue, c.magenta, c.cyan, c.foreground,
    c.muted, c.bright_red, c.bright_green, c.bright_yellow, c.bright_blue, c.bright_magenta, c.bright_cyan, c.bright_foreground }) do
    vim.g["terminal_color_" .. (i - 1)] = color
  end
end

return M
