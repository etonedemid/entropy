#!/bin/bash
# Compiles the shell's shaders, and reads every version back with a strict compiler: Mesa lets things pass that NVIDIA's
# driver refuses, and then icons or whole panels are missing on that card only.   build.sh OUT
set -eu
cd -- "$(dirname -- "$(realpath -- "$0")")"; mkdir -p "$1"; one=$(mktemp -d); trap 'rm -rf "$one"' EXIT
for f in *.frag; do
  /usr/lib/qt6/bin/qsb --glsl "100 es,120,150" -o "$1/$f.qsb" "$f"
  for v in "100 es" 120 150; do
    /usr/lib/qt6/bin/qsb -x "glsl,$v" -o "$one/x.frag" "$1/$f.qsb" >/dev/null
    glslangValidator "$one/x.frag" >"$one/said" || { echo "$f as GLSL $v:" >&2; cat "$one/said" >&2; exit 1; }
  done
done
# The moving wallpapers want more of the card; where it cannot, the still picture stays. NAME.frag and NAME.vert are sky-NAME.
for f in sky/*.frag sky/*.vert; do
  o=$1/sky-${f##*/}.qsb; /usr/lib/qt6/bin/qsb --glsl "300 es,150" -o "$o" "$f"
  for v in "300 es" 150; do
    /usr/lib/qt6/bin/qsb -x "glsl,$v" -o "$one/x.${f##*.}" "$o" >/dev/null
    glslangValidator "$one/x.${f##*.}" >"$one/said" || { echo "$f as GLSL $v:" >&2; cat "$one/said" >&2; exit 1; }
  done
done
