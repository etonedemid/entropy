-- Notices, the password dialog and the preview of the lock stand there at once: the shell draws how they come, so no fade.
hl.layer_rule({ match = { namespace = "^(entropy-notifications|entropy-polkit|entropy-lock-preview)$" }, no_anim = true, animation = "none" })

-- The few words Hyprland writes itself: a mistake in its settings, a lock screen that stopped.
hl.config({ misc = { font_family = "Entropy Mono" } })
