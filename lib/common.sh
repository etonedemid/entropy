# Shared by forge and its stages. Source it; don't run it.
set -euo pipefail
HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
source "$HERE/entropy.conf"
BUILD=$HERE/build
BUILDER=$BUILD/builder      # the tools' root folder
ROOTFS=${ENTROPY_ROOT:-$BUILD/root}          # the system being made
REPO=${ENTROPY_OUT:+$ENTROPY_OUT/repo}; REPO=${REPO:-$BUILD/repo}            # Entropy's own packages; ENTROPY_OUT=FOLDER builds them apart
PKGWORK=${ENTROPY_OUT:+$ENTROPY_OUT/work}; PKGWORK=${PKGWORK:-$BUILD/pkgwork}
CACHE=$BUILD/cache          # packages downloaded for the build
HOSTCACHE=/var/cache/pacman/pkg
OUT=$BUILD/out

c_dim=$'\e[2m'; c_vio=$'\e[38;2;224;20;20m'; c_red=$'\e[31m'; c_off=$'\e[0m'
[[ -t 1 ]] || { c_dim=; c_vio=; c_red=; c_off=; }
say()  { printf '%s▚ %s%s\n' "$c_vio" "$*" "$c_off"; }
note() { printf '%s  %s%s\n' "$c_dim" "$*" "$c_off"; }
die()  { printf '%s✗ %s%s\n' "$c_red" "$*" "$c_off" >&2; exit 1; }

# Does a game run? The warden knows, and what it wrote counts while it lives: then it holds the lock on its number.
game_runs() {
  local run=${XDG_RUNTIME_DIR:-/run/user/$UID}/entropy
  [[ -r $run/gpu.json && -e $run/entropyd.pid ]] && ! flock -ns "$run/entropyd.pid" true && jq -e '.game.running == true' "$run/gpu.json" >/dev/null 2>&1
}

# Heavy work yields to it: idle CPU and disk priority.
gentle() {
  if game_runs; then chrt --idle 0 ionice -c3 nice -n19 "$@"; else nice -n10 "$@"; fi
}

# Root for the steps that need it: asks once, and keeps what sudo remembers for as long as the build takes.
keep_sudo() {
  sudo -n true 2>/dev/null || sudo -v || die "this needs your password"
  (
    for fd in /proc/"$BASHPID"/fd/*; do fd=${fd##*/}; (( fd < 3 )) || exec {fd}>&-; done        # the locks end with the build, not with this
    while sleep 50 && kill -0 $$ 2>/dev/null; do sudo -n -v || exit 0; done
  ) </dev/null >/dev/null 2>&1 & disown
}

# in_root ROOT [--bind SRC:DST[:ro]]... -- CMD...
in_root() { gentle sudo -n unshare --mount --pid --ipc --uts --fork --propagation private bash "$HERE/lib/enter.sh" "$@"; }

# Read package lists, dropping comments and blank lines.
packages() { sed -E 's/#.*//; s/[[:space:]]+/\n/g' "$@" | sed '/^$/d' | sort -u; }

# Make (or remake) a btrfs subvolume where possible, so stages can be snapshotted and dropped at once.
new_root() {
  drop_root "$1"
  sudo -n btrfs subvolume create "$1" >/dev/null 2>&1 || sudo -n mkdir -p "$1"
}
drop_root() {
  [[ $1 == "$BUILD"/* ]] || die "drop_root only touches the build folder, not '$1'"
  [[ -e $1 ]] || return 0
  if findmnt -R -n "$1" >/dev/null 2>&1; then die "$1 still has mounts"; fi
  sudo -n btrfs subvolume delete "$1" >/dev/null 2>&1 || sudo -n rm -rf --one-file-system "$1"
}
