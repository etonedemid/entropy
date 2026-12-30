# The system. build/base holds every repository package; build/root is a snapshot of it with
# Entropy's own packages and settings on top, so a change to those takes seconds to rebuild.
BASE=${ENTROPY_BASE:-$BUILD/base}

# pacman inside the tools' folder, working on a target root mounted at /target.
target_pacman() {
  local target=$1; shift; sudo -n mkdir -p "$target/etc/pacman.d/hooks"
  in_root "$BUILDER" --target "$target" --bind "$REPO:/var/lib/entropy/repo:ro" --bind "$CACHE:/var/cache/pacman/pkg" \
    --bind "$HOSTCACHE:/hostcache:ro" --bind "$HERE/lib/masks:/masks:ro" --bind "$BUILD/target-pacman.conf:/etc/pacman-target.conf:ro" -- \
    pacman -r /target --config /etc/pacman-target.conf --cachedir /var/cache/pacman/pkg --cachedir /hostcache \
      --hookdir /target/etc/pacman.d/hooks --hookdir /masks --noconfirm "$@"
}

base_layer() {
  [[ ! -L $BASE ]] || die "$BASE belongs to another tree: ./forge root layer, or a base of your own"
  if [[ ! -e $BASE/usr/bin/pacman ]]; then
    say "Installing the base system"
    new_root "$BASE"
    sudo -n mkdir -p "$BASE"/{var/lib/pacman,var/cache/pacman/pkg,etc/pacman.d/hooks}
    # ENTROPY_DBS=FOLDER with ENTROPY_SYNC=-Su: the package versions another base was made of, not today's.
    [[ -z ${ENTROPY_DBS:-} ]] || sudo -n cp -aT "$ENTROPY_DBS" "$BASE/var/lib/pacman/sync"
    # Settings some install scripts read.
    printf 'LANG=en_US.UTF-8\n' | sudo -n tee "$BASE/etc/locale.conf" >/dev/null
    printf 'KEYMAP=us\nXKBLAYOUT=us\nFONT=ter-v18n\n' | sudo -n tee "$BASE/etc/vconsole.conf" >/dev/null
  else
    say "Refreshing the base system"
  fi
  # Repository order decides where each package comes from: our own first, then CachyOS, Arch and devkitPro.
  # The compositor comes from CachyOS, rebuilt there whenever a library moves; Quickshell is ours, built for the Qt there is.
  local list; mapfile -t list < <(packages "$HERE"/config/packages/*.list)
  target_pacman "$BASE" ${ENTROPY_SYNC:--Syu} --needed entropy-boot "${list[@]}"
}

stage_root() {
  sed '/^DownloadUser/d; /^CheckSpace/d; /^IgnorePkg/d' "$HERE/config/pacman.conf" > "$BUILD/target-pacman.conf"
  [[ ${1:-} == layer ]] || { stage_tools; base_layer; }
  say "Layering Entropy on top"
  drop_root "$ROOTFS"
  sudo -n btrfs subvolume snapshot "$(realpath "$BASE")" "$ROOTFS" >/dev/null
  local own not=(); mapfile -t own < <(cd "$REPO" && ls entropy-*.pkg.tar.zst)
  # ENTROPY_PUBLIC=1: an image for everybody has nothing that others may not hand on.
  if [[ -n ${ENTROPY_PUBLIC:-} ]]; then
    mapfile -t not < <(packages "$HERE/config/not-public.txt")
    local n; for n in "${not[@]}"; do mapfile -t own < <(printf '%s\n' "${own[@]}" | grep -v "^$n-[0-9]"); done
  fi
  # --ask 4: where one of ours takes the place of another package, that one goes.
  target_pacman "$ROOTFS" -U --ask 4 "${own[@]/#//var/lib/entropy/repo/}"
  mapfile -t not < <(for n in "${not[@]}"; do [[ ! -d $(echo "$ROOTFS/var/lib/pacman/local/$n"-[0-9]*) ]] || echo "$n"; done)
  (( ! ${#not[@]} )) || target_pacman "$ROOTFS" -Rns "${not[@]}"
  # What came in for a package that has since dropped it would be the first thing `entropy update` offers to remove.
  local idle; mapfile -t idle < <(in_root "$ROOTFS" -- pacman -Qdtq 2>/dev/null)
  (( ${#idle[@]} == 0 )) || target_pacman "$ROOTFS" -Rns "${idle[@]}"
  in_root "$ROOTFS" --bind "$HERE:/src:ro" -- bash /src/lib/setup-root.sh
}
