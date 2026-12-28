# The prompt of this system: "$ folder branch", and a failed command says so like the start-up log.
# A fish_prompt of one's own in ~/.config/fish comes first.
function fish_prompt
    set -l last $status
    if test $last -ne 0
        echo (set_color brred)"[FAILED] $last"(set_color normal)
    end
    test -n "$SSH_CONNECTION"; and echo -n (set_color red)$USER@(prompt_hostname)" "
    echo -n (set_color red)'$ '(prompt_pwd --full-length-dirs 2)' '
    set -l branch (command git branch --show-current 2>/dev/null)
    test -n "$branch"; and echo -n (set_color brblack)"$branch "
    set_color normal
end
