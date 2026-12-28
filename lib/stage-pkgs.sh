# All of Entropy's packages by name. Telegram compiles for hours: only when it is named. The one with the key begins with ./forge publish key.
own_packages() {
  local p pkgs=${PKGS:-$HERE/pkgs}
  for p in "$pkgs"/*/PKGBUILD; do
    p=${p%/PKGBUILD}; p=${p##*/}
    [[ $p == entropy-telegram || $p == entropy-keyring && ! -s $pkgs/$p/files/usr/share/pacman/keyrings/entropy.gpg ]] || echo "$p"
  done
}

# FILE goes to the repository in the place of older ones: pacman takes only one of a name.
ready_one() {
  local f=${1##*/} name old kept=; [[ -f $1 ]] || return 0
  name=${f%-*-*-*}
  for old in "$REPO/$name"-[0-9]*.pkg.tar.zst; do
    [[ -f $old ]] || continue
    if (( $(vercmp "${f#"$name"-}" "${old#"$REPO/$name"-}") > 0 )); then rm -f "$old"; else kept=1; fi
  done
  [[ -n $kept ]] || cp "$1" "$REPO/"
}

# Is it a program whose source is fetched? Those take a while and change seldom, so what was built is kept in build/ready.
from_elsewhere() { [[ $1 != entropy-telegram ]] && grep -q '^source=' "${PKGS:-$HERE/pkgs}/$1/PKGBUILD"; }
# Is such a program kept there, made of what its folder has now and for the Qt of the tools?
ready() {
  local file ver built for_qt
  from_elsewhere "$1" || return 1
  ver=$(bash -c 'source "$1"; echo "$pkgver-$pkgrel"' _ "${PKGS:-$HERE/pkgs}/$1/PKGBUILD"); file=$BUILD/ready/$1-$ver-x86_64.pkg.tar.zst
  [[ -f $file ]] || file=$BUILD/ready/$1-$ver-any.pkg.tar.zst
  [[ -f $file && $(bsdtar -xOf "$file" "usr/share/entropy/source.d/$1" 2>/dev/null) == "$(source_sum "$1")" ]] || return 1
  for_qt=$(bsdtar -xOf "$file" "usr/share/entropy/rebuild/$1/qt" 2>/dev/null) || return 0
  built=$(readlink "$BUILDER/usr/lib/libQt6Core.so.6"); [[ $built == *.so."$for_qt" ]]
}

# How many MB a build may take: what is free, and what the memory limits above this shell leave.
room() {
  local free dir max used
  free=$(awk '/^MemAvailable/ { print int($2 / 1024) }' /proc/meminfo); dir=/sys/fs/cgroup$(sed -n 's/^0:://p' /proc/self/cgroup)
  while [[ $dir == /sys/fs/cgroup/* ]]; do
    max=$(cat "$dir/memory.max" 2>/dev/null) || max=max
    if [[ $max != max ]]; then
      used=$(awk '$1 == "anon" || $1 == "shmem" { n += $2 } END { print int(n / 1048576) }' "$dir/memory.stat")
      (( max / 1048576 - used >= free )) || free=$((max / 1048576 - used))
    fi
    dir=${dir%/*}
  done
  echo "$free"
}

# Entropy's own packages, built as an ordinary user inside the tools' root folder.
stage_pkgs() {
  mkdir -p "$BUILD"; exec {pkg_lock}>"$BUILD/pkgs.lock"; flock -w 300 "$pkg_lock" || die "another package build has been running for five minutes"
  stage_tools
  local names=("$@") p o
  (( ${#names[@]} )) || while read -r p; do names+=("$p"); done < <(own_packages)
  for p in "${names[@]}"; do [[ -f ${PKGS:-$HERE/pkgs}/$p/PKGBUILD ]] || die "there is no package $p"; done
  mkdir -p "$REPO" "$PKGWORK" "$BUILD/ready" "$CACHE/source"
  local kept=() rest=(); for p in "${names[@]}"; do if ready "$p"; then kept+=("$p"); else rest+=("$p"); fi; done; names=("${rest[@]}")
  (( ! ${#kept[@]} )) || note "built already: ${kept[*]}"
  (( ! ${#names[@]} )) || say "Building ${#names[@]} package(s): ${names[*]}"
  # Built once and kept: Telegram, and the programs that come from elsewhere.
  for p in "$BUILD"/ready/entropy-*.pkg.tar.zst; do
    o=${p##*/}; o=${o%-*-*-*}; [[ " ${names[*]} " == *" $o "* ]] || ready_one "$p"
  done

  # The big ones first, one by one, then a few at once. A compiler takes up to 700 MB.
  local big=() small=() cores free; for p in "${names[@]}"; do if from_elsewhere "$p"; then big+=("$p"); else small+=("$p"); fi; done
  cores=$(nproc) free=$(room); cores_for() { local n=$((free / 700 / $1)); (( n > 1 )) || n=1; (( n < cores )) || n=$cores; echo "$n"; }

  # Each package carries the sum of what it was made of, for forge here (lib/here.sh).
  for p in "${names[@]}"; do source_sum "$p" >"$PKGWORK/$p.source"; done
  in_root "$BUILDER" --bind "${PKGS:-$HERE/pkgs}:/src/pkgs:ro" --bind "$HERE/entropy.conf:/src/entropy.conf:ro" \
    --bind "$HERE/LICENSE:/src/LICENSE:ro" --bind "$HERE/CREDITS:/src/CREDITS:ro" --bind "$HERE/licenses:/src/licenses:ro" \
    --bind "$HERE/config:/src/config:ro" --bind "$REPO:/repo" --bind "$PKGWORK:/work" --bind "$CACHE/source:/sources" -- bash -c '
    set -e
    build_one() {
      p=$1; rm -rf "/work/$p"; cp -a "/src/pkgs/$p" "/work/$p"; install -Dm644 -t "/work/$p/files/usr/share/licenses/$p" /src/LICENSE /src/CREDITS /src/licenses/LICENSE.*; install -Dm644 "/work/$p.source" "/work/$p/files/usr/share/entropy/source.d/$p"; chown -R forge: "/work/$p"; cd "/work/$p"
      sources=/sources; skip=; [[ $p != entropy-telegram ]] || { sources=/work/$p; skip=--skipinteg; }
      runuser -u forge -- env PKGDEST="/work/$p" SRCDEST="$sources" MAKEFLAGS="-j$2" CMAKE_BUILD_PARALLEL_LEVEL="$2" NINJAFLAGS="-j$2" PACKAGER="$packager" PKGEXT=.pkg.tar.zst \
        COMPRESSZST="zstd -c -T0 -3 -" makepkg -f --nodeps --noconfirm $skip >"/work/$p.log" 2>&1 ||
        { echo "✗ $p"; tail -25 "/work/$p.log"; return 1; }
      rm -f "/repo/$p"-[0-9]*.pkg.tar.zst; cp "/work/$p"/*.pkg.tar.zst /repo/; echo "  $p"; touch "/work/$p.done"
    }
    alone=$1 shared=$2 big=$3; packager=$4 owner=$5; shift 5; rm -f /work/*.done
    for p in "${@:1:big}"; do build_one "$p" "$alone" & wait $! || true; done
    for p in "${@:big+1}"; do
      while (( $(jobs -rp | wc -l) >= 4 )); do wait -n || true; done
      build_one "$p" "$shared" &
    done
    wait; for p in "$@"; do [[ -e /work/$p.done ]]; done
    cd /repo; rm -f entropy.db* entropy.files*
    repo-add -q entropy.db.tar.zst *.pkg.tar.zst >/dev/null
    chown -R "$owner" /repo' _ "$(cores_for 1)" "$(cores_for 4)" "${#big[@]}" "${PACKAGER:-$(git -C "$HERE" config user.name || id -un)}" "$(id -u):$(id -g)" "${big[@]}" "${small[@]}"
  for p in "${names[@]}"; do ! from_elsewhere "$p" || { rm -f "$BUILD/ready/$p"-[0-9]*.pkg.tar.zst; cp "$REPO/$p"-[0-9]*.pkg.tar.zst "$BUILD/ready/"; }; done
}
