#!/bin/bash
# build.sh OUT: the QML module Entropy.Pictures.   CXX and CXXFLAGS as given
set -eu
here=$(dirname -- "$(realpath -- "$0")") out=$(realpath -m -- "$1")/Entropy/Pictures; mkdir -p "$out"; work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
read -ra from < <(pkg-config --cflags Qt6Quick | sed 's/-I/-isystem /g'); read -ra with < <(pkg-config --libs Qt6Quick)
read -ra flags <<<"${CXXFLAGS:--O2}"; read -ra link <<<"${LDFLAGS:-}"
/usr/lib/qt6/moc "${from[@]//-isystem/-I}" -o "$work/pictures.moc" "$here/pictures.cpp"
"${CXX:-g++}" "${flags[@]}" -std=c++23 -fPIC -shared -fvisibility=hidden -Wall -Wextra -Wconversion -Wshadow -Wnon-virtual-dtor -Werror \
  "${from[@]}" -I"$work" -o "$out/libentropy-pictures.so" "$here/pictures.cpp" "${link[@]}" "${with[@]}"
cp "$here/qmldir" "$out/"
