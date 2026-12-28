;;; entropy.el --- the desktop's colors and font in Emacs  -*- lexical-binding: t -*-
;; ~/.config/emacs/init.el loads this file. The colors change with the theme as soon as a window of Emacs is used again.
(defvar desktop-colors (expand-file-name "~/.local/state/entropy/current/theme/emacs.el"))
(defvar desktop-colors-read nil "When the colors that show were written.")
(defun desktop-follow-theme ()
  "Read the colors of the desktop's theme if they are new."
  (let ((written (file-attribute-modification-time (file-attributes (file-truename desktop-colors)))))
    (when (and written (not (equal written desktop-colors-read)))
      (setq desktop-colors-read written)
      (load desktop-colors t t t))))
(set-face-attribute 'default nil :family "monospace" :height 100)
(setq inhibit-startup-screen t)
(menu-bar-mode -1)
(when (fboundp 'tool-bar-mode) (tool-bar-mode -1))
(when (fboundp 'scroll-bar-mode) (scroll-bar-mode -1))
(desktop-follow-theme)
(add-function :after after-focus-change-function #'desktop-follow-theme)
(add-hook 'server-after-make-frame-hook #'desktop-follow-theme)
