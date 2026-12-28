#!/bin/bash
# Makes what files/ does not hold: the library, and the theme from the names, the map and the rules.   build.sh OUT
set -eu
cd -- "$(dirname -- "$0")"; out=$1; mkdir -p "$out/usr/lib/entropy/discord" "$out/usr/share/entropy/discord"
gcc -O2 -Wall -Wextra -shared -fPIC -fexceptions -Wl,-z,nodelete ${CFLAGS_EXTRA:-} -I/usr/include/freetype2 -o "$out/usr/lib/entropy/discord/look.so" look.c -ldl -lm
install -m644 ink.wgsl "$out/usr/lib/entropy/discord/ink.wgsl"
{ echo ":root {"; awk '
    FNR == NR { if ($0 !~ /^#/ && NF) for (i = 2; i <= NF; i++) { p = $i; gsub(/\*/, ".*", p); role[++n] = $1; pat[n] = "^" p "$" } next }
    { r = "text"; for (i = 1; i <= n; i++) if ($1 ~ pat[i]) r = role[i]; print "  --" $1 ": var(--e-" r ");" }' colors.map colors.names; echo "}"; cat rules.css; } > "$out/usr/share/entropy/discord/theme.css"
# What stays on the theme's end until look.so has found where letters are drawn: nothing pale or red may lie under them.
{ echo "/* entropy: until the black letters are there */"; echo ":root {"
  awk '/^  --.*(background|-bg)[^:]*: var\(--e-pale\);/ { sub(/var\(--e-pale\)/, "var(--e-faint)"); print }' "$out/usr/share/entropy/discord/theme.css"
  echo "}"; cat safe.css; } > "$out/usr/share/entropy/discord/safe.css"
