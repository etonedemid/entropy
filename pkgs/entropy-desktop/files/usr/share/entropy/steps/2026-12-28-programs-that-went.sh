# Some programs left the menu on 28 December 2026. Where a home had chosen one of them, the usual one comes back.
defaults=${XDG_CONFIG_HOME:-$HOME/.config}/entropy/defaults
for one in dictation:superwhisper agent:local agent:openclaw; do
  file=$defaults/${one%%:*}
  [[ ! -f $file || $(<"$file") != "${one#*:}" ]] || rm -- "$file"
done
rm -f -- "$defaults/local-model"
