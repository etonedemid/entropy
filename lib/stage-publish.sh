# ./forge publish: Entropy's packages to the releases on GitHub that every computer with Entropy updates from (ARCHITECTURE.md).
#
#   ./forge publish             build what changed, sign it, upload it, and show the new list when all of it is there
#   --dry-run                   everything but the upload; what would go lies in build/publish/new and build/publish/out
#   --to FOLDER                 a folder with the same paths as the site instead of GitHub (tests/publish)
#   --from TAG                  go on from TAG, the list that computers see now, when it is an earlier one or the key that signed it is refused
#                               now; none: start without one
#   ./forge publish key         make the key the releases are signed with, once, and the package with its public half
#   ./forge publish key next    make the one after it, which the next release brings to computers
#   ./forge publish key switch  from now on the next one signs, and the one of before is refused. Two weeks after the next one went out;
#                               --now does it at once
#
# Two kinds of releases are there. `packages` has every package. Each publishing makes one more with the list alone, a draft until its files are
# complete; pacman reads the latest. So a list never names what is not there, and nobody sees half of one. lib/publish.py does the work.
NOT_PUBLISHED=" entropy-telegram "        # its program id is somebody's own. source.py in entropy-core knows it too

stage_publish() {
  local qt p names=() build=()
  qt=$(readlink "$BUILDER/usr/lib/libQt6Core.so.6" 2>/dev/null) || qt=; qt=${qt##*.so.}
  export HERE REPO OS_UPDATES OS_SOURCE QT=$qt PKGS=${PKGS:-$HERE/pkgs} PUBLISH=${ENTROPY_OUT:-$BUILD}/publish SOURCES=$CACHE/source
  publisher() { python3 -IS "$HERE/lib/publish.py" "$@"; }
  mkdir -p "$(dirname "$PUBLISH")"; exec {publish_lock}>"$PUBLISH.lock"; flock -n "$publish_lock" || die "another publishing is running"
  if [[ ${1:-} == key ]]; then publisher "$@"; return; fi
  rm -rf "$PUBLISH"; mkdir -p "$PUBLISH"
  mapfile -t names < <(own_packages | while read -r p; do [[ $NOT_PUBLISHED == *" $p "* ]] || echo "$p"; done)
  keep_sudo
  "$HERE/lib/overlay-sums" "${names[@]}" >/dev/null
  for p in "${names[@]}"; do
    printf '%s\t%s\t%s\t%s\t%s\n' "$p" "$(source_sum "$p")" "$(sed -n 's/^pkgver=//p' "$PKGS/$p/PKGBUILD")" "$(sed -n 's/^pkgrel=//p' "$PKGS/$p/PKGBUILD")" "$(from_elsewhere "$p" && echo 1 || echo 0)"
  done >"$PUBLISH/packages"
  publisher plan "$@" <"$PUBLISH/packages"
  mapfile -t build <"$PUBLISH/build"
  (( ! ${#build[@]} )) || stage_pkgs "${build[@]}"
  publisher go "$@"
}
