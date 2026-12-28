# entropy: the command itself knows what can come next (docs/command.md), and what each word means.
function __entropy_offers
    set -l typed (commandline -opc)
    entropy --complete $typed[2..] (commandline -ct) 2>/dev/null
    # 3: the name of a file goes here.
    test $status -eq 3; and __fish_complete_path (commandline -ct)
end

complete -c entropy -f
complete -c entropy -s h -l help -d 'explain it'
complete -c entropy -k -a '(__entropy_offers)'
