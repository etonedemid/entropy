#!/bin/bash
# Makes the font files.   build.sh OUT [FONTS]   FONTS: a /usr/share/fonts with terminus, JetBrainsMono Nerd and Noto in it.
set -eu
here=$(dirname -- "$(realpath -- "$0")"); out=$1 fonts=${2:-/usr/share/fonts}
nerd=$(find "$fonts" -name JetBrainsMonoNerdFont-Regular.ttf -print -quit)
python3 "$here/entropy_mono.py" "$fonts/misc" "$nerd" "$here/entropy.ttf" "$here/icons20.txt" "$out" \
  "$fonts"/noto/NotoSansSymbols2-Regular.ttf "$fonts"/noto/NotoSansSymbols-Regular.ttf "$fonts"/noto/NotoSansMath-Regular.ttf
