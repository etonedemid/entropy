# The tools' root folder: pacstrap, makepkg, mksquashfs, xorriso and friends, kept off the host.
TOOLS=(base base-devel archlinux-keyring cachyos-keyring arch-install-scripts squashfs-tools erofs-utils libisoburn dosfstools mtools
       mkinitcpio mkinitcpio-archiso limine git python python-pillow python-numpy jq rsync btrfs-progs
       sbsigntools librsvg imagemagick qt6-shadertools qt6-declarative terminus-font fastfetch wayland wayland-protocols wlr-protocols python-fonttools
       noto-fonts hyprland ccache
       cli11 cmake ninja spirv-tools vulkan-headers jemalloc libpipewire polkit qt6-svg qt6-wayland rust scdoc extra-cmake-modules kcolorscheme kconfig kiconthemes
       gtk4 gtk4-layer-shell)

# The icons for our font are cut from this one, the same file as in pkgs/entropy-fonts.
nerd_font() {
  local v=3.5.1 at=$BUILDER/usr/share/fonts/TTF file; file=$CACHE/source/JetBrainsMono-$v.tar.xz
  [[ ! -f $at/JetBrainsMonoNerdFont-Regular.ttf ]] || return 0
  say "JetBrains Mono with icons"
  mkdir -p "$CACHE/source"; [[ -f $file ]] || curl -fsSL -o "$file" "https://github.com/ryanoasis/nerd-fonts/releases/download/v$v/JetBrainsMono.tar.xz"
  echo "04d5e8f903693f9dd13e16f867e994834e681eb3c72c0d337a770dcda09010cf  $file" | sha256sum -c --quiet || die "$file is not the font we know."
  sudo -n mkdir -p "$at"; bsdtar -xOf "$file" JetBrainsMonoNerdFont-Regular.ttf | sudo -n tee "$at/JetBrainsMonoNerdFont-Regular.ttf" >/dev/null
}

# Terminus as it comes draws the Russian letters д в и й in their cursive forms, which read as g, ß and u. Its own alternates
# are the printed ones, so our fonts are made from those.
upright_terminus() {
  local v=4.49.1 mark=$BUILDER/usr/share/fonts/misc/.upright file; file=$CACHE/terminus-font-$v.tar.gz
  [[ ! -f $mark || $(<"$mark") != "$v" ]] || return 0
  say "Terminus with printed Russian letters"
  [[ -f $file ]] || curl -fsSL -o "$file" "https://downloads.sourceforge.net/project/terminus-font/terminus-font-${v%.*}/terminus-font-$v.tar.gz"
  echo "d961c1b781627bf417f9b340693d64fc219e0113ad3a3af1a3424c7aa373ef79  $file" | sha256sum -c --quiet || die "$file is not the Terminus we know."
  in_root "$BUILDER" --bind "$file:/terminus.tar.gz:ro" -- bash -c '
    set -e; cd "$(mktemp -d)"; bsdtar -xf /terminus.tar.gz --strip-components 1
    for d in dv1 ij1; do patch -s -p1 -i alt/$d.diff; done
    ./configure --prefix=/usr --otbdir=/usr/share/fonts/misc >/dev/null; make -s -j8 otb; install -m644 ./*.otb /usr/share/fonts/misc/; echo '"$v"' >/usr/share/fonts/misc/.upright'
}

# The tools come from CachyOS and Arch alone.
tools_conf() { sed -E '/^(DownloadUser|CheckSpace)/d; /^\[(entropy|entropy-local|dkp-libs|dkp-linux)\]/,/^$/d' "$HERE/config/pacman.conf" > "$BUILD/bootstrap.conf"; }

# What the list has gained since the folder was made.
more_tools() {
  local gone; mapfile -t gone < <(pacman -r "$BUILDER" -b "$BUILDER/var/lib/pacman" -T "${TOOLS[@]}" 2>/dev/null)
  (( ${#gone[@]} )) || return 0
  say "More tools: ${gone[*]}"; tools_conf
  in_root "$BUILDER" --bind "$BUILD/bootstrap.conf:/tools.conf:ro" --bind "$CACHE:/var/cache/pacman/pkg" -- pacman --config /tools.conf -S --noconfirm --needed "${gone[@]}"
}

stage_tools() {
  if [[ -x $BUILDER/usr/bin/pacstrap && -f $BUILDER/.ready && ${1:-} != again ]]; then more_tools; nerd_font; upright_terminus; note "tools are ready"; return; fi
  say "Making the tools' root folder"
  mkdir -p "$BUILD" "$CACHE" "$REPO" "$OUT"
  # A half-made folder with a working pacman carries on from where it stopped.
  [[ -x $BUILDER/usr/bin/pacman && ${1:-} != again ]] || new_root "$BUILDER"
  sudo -n mkdir -p "$BUILDER"/{var/lib/pacman,var/cache/pacman/pkg,etc/pacman.d}
  sudo -n cp /etc/pacman.d/{mirrorlist,cachyos-mirrorlist,cachyos-v3-mirrorlist} "$BUILDER/etc/pacman.d/"
  # First install: this computer's pacman and keyring fetch Arch's and CachyOS's signed packages.
  tools_conf
  gentle sudo -n env ENTER_OUTSIDE=1 unshare --mount --pid --ipc --uts --fork --propagation private \
    bash "$HERE/lib/enter.sh" "$BUILDER" -- \
    pacman -r "$BUILDER" --config "$BUILD/bootstrap.conf" --cachedir "$CACHE" --cachedir "$HOSTCACHE" \
           -Sy --noconfirm --needed "${TOOLS[@]}"
  # From here the tools' own pacman works, with its own keyring.
  sudo -n cp "$HERE"/config/keyrings/* "$BUILDER/usr/share/pacman/keyrings/"
  in_root "$BUILDER" -- bash -c '
    set -e
    rm -rf /etc/pacman.d/gnupg; pacman-key --init; pacman-key --populate archlinux cachyos devkitpro
    echo "en_US.UTF-8 UTF-8" > /etc/locale.gen; locale-gen >/dev/null
    id forge >/dev/null 2>&1 || useradd -m -u 1000 forge
    echo "forge ALL=(ALL) NOPASSWD: ALL" > /etc/sudoers.d/forge'
  nerd_font; upright_terminus
  sudo -n touch "$BUILDER/.ready"
  say "Tools ready"
}
