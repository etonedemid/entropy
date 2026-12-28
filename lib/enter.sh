#!/usr/bin/env bash
# Run a command inside a root folder, in private mount, PID, IPC and UTS namespaces.
# Every mount dies with the namespace, so nothing here leaks onto the host.
# forge calls it as: sudo unshare -mpiuf --propagation private bash lib/enter.sh ROOT [options] -- CMD...
#   --target DIR        mount another root folder at /target, with its own /proc, /sys and /dev
#   --bind SRC:DST[:ro] mount a host file or folder inside
# ENTER_OUTSIDE=1 runs a host program against the mounted root: the first install, before it has a pacman.
set -euo pipefail
root=$(realpath "$1"); shift
[[ $root != / && -d $root ]] || { echo "enter.sh: refusing to enter '$root'" >&2; exit 1; }
binds=() target=
while [[ ${1:-} == --* && $1 != -- ]]; do
  case $1 in
    --bind)   binds+=("$2"); shift 2 ;;
    --target) target=$(realpath "$2"); shift 2 ;;
    *) echo "enter.sh: unknown option $1" >&2; exit 1 ;;
  esac
done
[[ ${1:-} == -- ]] && shift

# A private /dev with only harmless nodes: never the host's devtmpfs.
prepare() {
  local r=$1 name major minor
  mkdir -p "$r"/{proc,sys,dev,run,tmp,etc}
  mount -t proc  -o nosuid,noexec,nodev    proc "$r/proc"
  mount -t sysfs -o nosuid,noexec,nodev,ro sys  "$r/sys"
  mount -t tmpfs -o mode=0755,nosuid,size=16m dev "$r/dev"
  while read -r name major minor; do
    mknod -m 666 "$r/dev/$name" c "$major" "$minor"
  done <<<$'null 1 3\nzero 1 5\nfull 1 7\nrandom 1 8\nurandom 1 9\ntty 5 0'
  mkdir -p "$r"/dev/{pts,shm}
  mount -t devpts -o newinstance,ptmxmode=0666,mode=0620,gid=5 devpts "$r/dev/pts"
  mount -t tmpfs  -o mode=1777,nosuid,nodev shm "$r/dev/shm"
  ln -s pts/ptmx "$r/dev/ptmx"
  ln -s /proc/self/fd "$r/dev/fd"
  ln -s /proc/self/fd/0 "$r/dev/stdin"
  ln -s /proc/self/fd/1 "$r/dev/stdout"
  ln -s /proc/self/fd/2 "$r/dev/stderr"
  mount -t tmpfs -o mode=0755,nosuid,nodev run "$r/run"
  mount -t tmpfs -o mode=1777,nosuid,nodev,size=12g tmp "$r/tmp"
  mkdir -p "$r/run/lock" "$r/run/systemd/resolve"
  cat /etc/resolv.conf > "$r/run/systemd/resolve/stub-resolv.conf"
  if [[ -f $r/etc/resolv.conf && ! -L $r/etc/resolv.conf ]]; then
    mount --bind "$r/run/systemd/resolve/stub-resolv.conf" "$r/etc/resolv.conf"
  fi
}

mount --bind "$root" "$root"
prepare "$root"
if [[ -n $target ]]; then
  mkdir -p "$root/target"
  mount --bind "$target" "$root/target"
  prepare "$root/target"
fi
for b in "${binds[@]}"; do
  IFS=: read -r src dst mode <<<"$b"
  if [[ -d $src ]]; then mkdir -p "$root$dst"; else mkdir -p "$(dirname "$root$dst")"; touch "$root$dst"; fi
  mount --bind "$src" "$root$dst"
  [[ ${mode:-} != ro ]] || mount -o remount,bind,ro "$root$dst"
done
hostname forge
if [[ ${ENTER_OUTSIDE:-} == 1 ]]; then exec "$@"; fi
envs=(HOME=/root TERM="${TERM:-dumb}" LANG=C.UTF-8 PATH=/usr/local/sbin:/usr/local/bin:/usr/bin)
[[ -z ${SOURCE_DATE_EPOCH:-} ]] || envs+=(SOURCE_DATE_EPOCH="$SOURCE_DATE_EPOCH")
exec chroot "$root" /usr/bin/env -i "${envs[@]}" "$@"
