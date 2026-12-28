# What one types, in the terminal's own colors: commands pale, the rest red. Named to come after a theme saved in the home,
# whose blues belong to the other system's terminal; nothing there is changed.
status is-interactive; or return
set -q fish_greeting; or set -g fish_greeting
set -g fish_color_normal normal
set -g fish_color_command white
set -g fish_color_keyword white
set -g fish_color_param normal
set -g fish_color_option normal
set -g fish_color_quote yellow
set -g fish_color_redirection normal
set -g fish_color_end normal
set -g fish_color_operator normal
set -g fish_color_escape cyan
set -g fish_color_comment brblack
set -g fish_color_autosuggestion brblack
set -g fish_color_error brred --underline
set -g fish_color_status brred
set -g fish_color_cwd red
set -g fish_color_cwd_root brred
set -g fish_color_user red
set -g fish_color_host red
set -g fish_color_host_remote white
set -g fish_color_valid_path --underline
set -g fish_color_selection --reverse
set -g fish_color_search_match --reverse
set -g fish_color_cancel --reverse
set -g fish_color_history_current --underline
set -g fish_pager_color_completion normal
set -g fish_pager_color_prefix white --underline
set -g fish_pager_color_description brblack
set -g fish_pager_color_progress brblack
set -g fish_pager_color_selected_background --background=white
set -g fish_pager_color_selected_completion black
set -g fish_pager_color_selected_prefix black --underline
set -g fish_pager_color_selected_description black
