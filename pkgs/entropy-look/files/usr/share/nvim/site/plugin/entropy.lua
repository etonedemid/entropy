-- Neovim in this system: a configuration that picks a color scheme keeps it.
vim.api.nvim_create_autocmd("VimEnter", { nested = true, callback = function()
  if vim.g.colors_name then return end
  pcall(vim.cmd.colorscheme, "entropy")
  vim.opt.guicursor:append("a:blinkwait530-blinkon530-blinkoff530")
end })
