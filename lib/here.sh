# ./forge here: the new version of Entropy's packages onto this computer, and the way back.
#
#   ./forge here [PACKAGE...]   build what changed, keep what is installed now, install, restart what needs it
#   ./forge here --offer        build what changed and offer it in the updater, which installs it with the rest
#   ./forge here --back         undo the last install; again: the one before it
#   --yes                       do not ask
#   --playing                   also while a game runs: only when the owner says so
# ENTROPY_HERE_ROOT=FOLDER does all of it in a pacman root of one's own (tests/here): no sudo, nothing restarts.
#
# forge sources this file. It also runs it as root for the one step that needs it: lib/here.sh apply|back|offer.
# What keeps packages and packs them again is in the file below, which pacman uses too when it installs an offered one.
source "$(dirname "${BASH_SOURCE[0]}")/../pkgs/entropy-core/files/usr/lib/entropy/kept"

# What a package is made of, as one number. Installed packages carry it (stage-pkgs.sh puts it in), so "changed" needs no
# build and no memory of its own, and going back brings the old number with it. pkgrel is left out: forge raises it.
source_sum() {
  local pkgs=${PKGS:-$HERE/pkgs} skip=(\( -name __pycache__ -o -name '*.pyc' -o -name '*.o' -o -path ./src/build \) -prune -o)
  {
    (cd "$pkgs/$1"
      find . "${skip[@]}" \( -type f -o -type l \) ! -path ./PKGBUILD -printf '%y %m %p %l\n' | LC_ALL=C sort
      find . "${skip[@]}" -type f ! -path ./PKGBUILD -print0 | LC_ALL=C sort -z | xargs -0r sha256sum
      sed '/^pkgrel=/d' PKGBUILD | sha256sum)
    # The headers the programs share count for those that say so.
    ! grep -q 'pkgs/lib' "$pkgs/$1/PKGBUILD" || (cd "$pkgs/lib" && find . -type f -print0 | LC_ALL=C sort -z | xargs -0r sha256sum)
    ! grep -q 'entropy\.conf' "$pkgs/$1/PKGBUILD" || sha256sum <"$HERE/entropy.conf"
    cat "$HERE/LICENSE" "$HERE/CREDITS" "$HERE"/licenses/* | sha256sum
  } | sha256sum | cut -d' ' -f1
}

# An mtree on stdin as sorted lines "path type mode content", without times, owners and our own stamp.
mtree_lines() {
  awk '
    $1 == "/set" { for (i = 2; i <= NF; i++) { split($i, a, "="); set[a[1]] = a[2] } next }
    $1 == "/unset" { for (i = 2; i <= NF; i++) delete set[$i]; next }
    /^\.\// {
      path = substr($1, 3); if (path == ".BUILDINFO" || path == ".PKGINFO" || path ~ /^usr\/share\/entropy\/source\.d/) next
      split("", v); for (k in set) v[k] = set[k]
      for (i = 2; i <= NF; i++) { split($i, a, "="); v[a[1]] = a[2] }
      print path, v["type"], v["mode"], (v["type"] == "file" ? v["sha256digest"] : v["link"])
    }' | LC_ALL=C sort
}
listing_of_file() { bsdtar -xOf "$1" .MTREE | gzip -dc | mtree_lines; }
listing_of_installed() {
  local v; v=$(installed_version "$1") || return 0
  gzip -dc "$HERE_ROOT/var/lib/pacman/local/$1-$v/mtree" | mtree_lines
}
# The paths that differ between two listings.
changed_paths() { LC_ALL=C comm -3 <(printf '%s\n' "$1") <(printf '%s\n' "$2") | sed 's/^\t//' | cut -d' ' -f1 | LC_ALL=C sort -u | sed '/^$/d'; }

# ---- when not to ----------------------------------------------------------------------------------------------

screen_locked() {
  local d
  for d in "${XDG_RUNTIME_DIR:-/run/user/$UID}"/hypr/*/; do
    [[ -e $d.socket.sock ]] || continue
    d=${d%/}; hyprctl -i "${d##*/}" -j locked 2>/dev/null | jq -e '.locked == true' >/dev/null 2>&1 && return 0
  done
  return 1
}
in_desktop() { [[ -n ${WAYLAND_DISPLAY:-}${HYPRLAND_INSTANCE_SIGNATURE:-} ]]; }

# ---- as root ---------------------------------------------------------------------------------------------------

# repo_put FILE...: the packages' own source takes what was installed, so that the next `entropy update` sees the same versions.
# Its list is made anew: the installer leaves one without its second half (entropy.files), and repo-add stops at that.
repo_put() {
  local repo=$HERE_STATE/repo f name new
  mkdir -p "$repo" && rm -rf "$repo"/.new.* && new=$(mktemp -d "$repo/.new.XXXXXX") || return
  for f in "$@"; do
    install -m644 "$f" "$new/" && name=$(pac -Qp "$f") || return
    rm -f "$repo/${name%% *}"-[0-9]*.pkg.tar.zst && mv "$new/${f##*/}" "$repo/" || return
  done
  if compgen -G "$repo/*.pkg.tar.zst" >/dev/null; then repo-add -q "$new/entropy.db.tar.zst" "$repo"/*.pkg.tar.zst >/dev/null || return
  else for f in db files; do bsdtar --zstd -cf "$new/entropy.$f.tar.zst" -T /dev/null && ln -s "entropy.$f.tar.zst" "$new/entropy.$f" || return; done; fi       # pacman stops at a source without a list
  rm -f "$repo"/entropy.{db,files}* && find "$new" -mindepth 1 -exec mv -t "$repo" {} + && rmdir "$new"
}

# What is installed has no more to do there once the releases have it.
own_source() { [[ ! -x $HERE_ROOT/usr/lib/entropy/own-source ]] || "$HERE_ROOT/usr/lib/entropy/own-source" "$HERE_ROOT" || note "$HERE_STATE/repo was not cleared"; }

# What is different from the set in FOLDER: lines NAME NOW THEN FILE, - for not installed. All of it after an install that was
# cut off: pacman's notes may still name the old version when half of the files are the new one's.
since() {
  local name version file now half=
  ! cut_off "$1" || half=1
  while read -r name version file; do
    now=$(installed_version "$name") || now=-
    [[ $now == "$version" && -z $half ]] || echo "$name $now $version $file"
  done <"$1/list"
}

# ---- entropy-desktop takes the place of the two packages from before, or gives it back. In /etc are files that belong to no package and
# name theirs: they change over with them.

swaps() { [[ $1 == *entropy-desktop* ]] && { installed_version omarchy-settings >/dev/null || [[ $1 == *omarchy-settings* ]]; }; }
# What it does is in the package, for a computer that gets it by `entropy update`: other_names, greeter_names, carry, edited_settings.
source "$(dirname "${BASH_SOURCE[0]}")/../pkgs/entropy-desktop/files/usr/lib/entropy/change-over"
# While pacman works the login screen's settings name the plain prompt on the console, which comes with greetd: without that a power cut
# here would leave a computer that nobody can sign in to there.
greeter_meanwhile() {  # SET
  local conf; conf=$(behind "$HERE_ROOT/etc/greetd/config.toml")
  [[ -f $conf && -x $HERE_ROOT/usr/bin/agreety ]] || return 0
  [[ -s $1/greetd.toml ]] || { cp -a "$conf" "$1/greetd.toml.new"; sync "$1/greetd.toml.new"; mv "$1/greetd.toml.new" "$1/greetd.toml"; }
  # Who signs in there after a power cut reads what to do. greetd puts "exec" before it, which 3>&1 makes harmless.
  local say="echo; echo The change of the desktop is not finished. After a power cut this puts back what was there:; "
  [[ -z ${HERE:-} || $HERE == *[!A-Za-z0-9/._-]* ]] || say+="echo cd $HERE; "
  printf '[terminal]\nvt = 1\n\n[default_session]\ncommand = "agreety --cmd '\''3>&1; %secho ./forge here --back; echo; exec /bin/bash'\''"\nuser = "greeter"\n' "$say" >"$conf.new"; chmod 644 "$conf.new"; sync "$conf.new"; mv "$conf.new" "$conf"
}
greeter_again() {  # SET [TO]
  local conf; conf=$(behind "$HERE_ROOT/etc/greetd/config.toml")
  [[ -s $1/greetd.toml ]] || return 0
  cp -a "$1/greetd.toml" "$conf.new"; [[ -z ${2:-} ]] || other_names "$2" <"$1/greetd.toml" >"$conf.new"
  sync "$conf.new"; mv "$conf.new" "$conf"; rm "$1/greetd.toml"
}
# disk_room FILE...: is there room for these packages in place of what they replace? pacman asks this too, but only after the new
# packages are gone, and wants 20 MB more than it needs. BESIDE=1: what they replace stays until the next start, which pacman cannot know.
# Sets ROOM, the words for it.
disk_room() {
  local need free
  need=$(( ($(for f in "$@"; do bsdtar -xOf "$f" .PKGINFO; done | sed -n 's/^size = //p' | paste -sd+) + 0) - ($([[ -n ${BESIDE:-} ]] || for f in "$@"; do f=$(pac -Qp "$f"); f=${f%% *}
    awk '/^%SIZE%$/ { getline; print }' "$HERE_ROOT/var/lib/pacman/local/$f-$(installed_version "$f")/desc" 2>/dev/null; done | paste -sd+) + 0) ))
  free=$(df --output=avail -B1 "$HERE_ROOT/usr" | tail -n 1)
  need=$(( (need > 0 ? need : 0) + (64 << 20) )); ROOM="it needs $(( (need + 999999) / 1000000 )) MB, and $(( free / 1000000 )) MB are free"
  (( free >= need )) || return
  # btrfs keeps names and small files in a part of its own, and that can be full while the disk has room.
  [[ -n ${BESIDE:-} ]] || return 0
  read -r free need < <(btrfs filesystem usage -b "$HERE_ROOT/usr" 2>/dev/null | awk -F '[:, \t]+' '/unallocated:/ { u = $4 } /Global reserve:/ { r = $4 } /^Metadata,/ { m += $4 - $6 } END { if (m) print u, m - r }') || return 0
  ROOM="the file system has $(( need / 1000000 )) MB for names and small files, and needs 300"
  (( free >= 1 << 30 || need >= 300000000 ))
}
# What an earlier change left for the next start to take away belongs to a desktop that may come back now. hold no: nothing came of it.
hold() {
  local at=$HERE_ROOT/etc/tmpfiles.d f
  for f in entropy-old-names entropy-bridge; do
    if [[ $1 == yes ]]; then [[ ! -e $at/$f.conf ]] || mv "$at/$f.conf" "$at/$f.held"; elif [[ -e $at/$f.held ]]; then mv "$at/$f.held" "$at/$f.conf"; fi
  done
}
# Those files belong to no package, and the one that comes may have them: pacman may write over these and no others. Sets HELD.
held() { mapfile -t HELD < <(sed -nE 's|^r! "?/([^"]*)"?$|--overwrite\n\1|p; s|^R! /(.*)$|--overwrite\n\1/*|p' "$HERE_ROOT"/etc/tmpfiles.d/entropy-{old-names,bridge}.held 2>/dev/null); }
let_go() { rm -rf "$HERE_ROOT"/etc/tmpfiles.d/entropy-{old-names,bridge}.held "${HERE_STATE:?}/stay"; }
# Every home that has moved gets its old names back when that system starts, before anybody signs in. It is put there before pacman
# begins: after a power cut in the middle it is as needed.
homes_back() {
  local move=$HERE_ROOT/usr/lib/entropy/entropy-move-home
  [[ ! -x $move ]] || "$move" --into "${HERE_ROOT:-/}" || die "the homes could not be prepared for the way back; nothing was changed"
}
homes_stay() { local move=$HERE_ROOT/usr/lib/entropy/entropy-move-home; [[ ! -x $move ]] || "$move" --out-of "${HERE_ROOT:-/}" || true; }
# Settings in /etc that nobody has edited, of packages that change. pacman leaves such a file for the one that comes
# back, and puts that one's beside it.
delivered() {
  local name file; for name; do name=$HERE_ROOT/var/lib/pacman/local/$name-$(installed_version "$name")/files; awk -F'\t' '/^%/ { f = $0 == "%BACKUP%"; next } f && NF == 2 { print $2, $1 }' "$name"; done |
    while read -r name file; do file=$HERE_ROOT/$file; [[ ! -f $file || $(md5sum <"$file") != "$name "* ]] || printf '%s\n' "$file"; done
}

# here_root_apply LIST: lines "NAME FILE". Keeps first, installs second.
here_root_apply() {
  local name file files=() names=() swap= HELD=() unused
  export LC_ALL=C.UTF-8 ENTROPY_KEPT=1       # names of files, whatever sudo left of the language; and pacman's hook need not keep, too
  umask 022
  # Until pacman starts nothing is installed, whatever ends this: a full disk, Ctrl-C.
  trap '[[ ! -d $HERE_KEPT/new ]] || { rm -rf "$HERE_KEPT/new"; printf "%s\n" "nothing was installed" >&2; }' EXIT
  pacman_free
  while read -r name file; do names+=("$name"); files+=("$file"); done <"$1"
  keep_set <"$1"
  unused=$(pac -Qdtq) || true
  ! swaps "${names[*]}" || BESIDE=1 disk_room "${files[@]}" || { rm -rf "$SET"; die "the disk is too full: $ROOM; nothing was changed"; }
  ! swaps "${names[*]}" || { swap=1; unit_links omarchy >"$SET/links"; cat "$HERE_STATE/overlay.laid" >"$SET/laid" 2>/dev/null || true; hold yes; held; greeter_meanwhile "$SET"; stay_keep "$HERE_STATE/stay" $(cut -d' ' -f1 "$SET/list"); watched_stay; }
  # --ask 4: where one of them takes the place of another package, that one goes. keep_set has it.
  if ! pac -U --noconfirm --ask 4 "${HELD[@]}" "${files[@]}"; then
    ! cut_off "$SET" || die "pacman stopped halfway: ./forge here --back puts back what was there"
    hold no; watched_go; greeter_again "$SET"; rm -rf "$SET" "$HERE_STATE/stay"; die "pacman did not install them; nothing was changed"
  fi
  if [[ -n $swap ]]; then
    carry entropy; edited_settings "$SET/laid" "$SET/edits" "$SET/began"; stay_put "$HERE_STATE/stay"; new_sign_ins; let_go; greeter_again "$SET" entropy; homes_stay
  fi
  # What only a package that went has needed is offered for removal from now on. The way back needs it again, perhaps without a network.
  while IFS= read -r name; do
    ! grep -qxF "$name" <<<"$unused" || continue
    file=$(installed_version "$name") && (pack "$name" "$file" "$SET") && echo "$name $file $(basename "$SET/$name-$file"-*.pkg.tar.zst)" | tee -a "$SET/unused" >>"$SET/list" || note "$name is not kept for the way back"
  done < <(pac -Qdtq)
  sync -f "$HERE_ROOT/var"        # or a power cut half a minute later takes all of it back, unseen
  rm "$SET/began"
  while read -r name _; do installed_version "$name" >/dev/null || rm -f "$HERE_STATE/repo/$name"-[0-9]*.pkg.tar.zst; done <"$SET/list"
  repo_put "${files[@]}" || note "the packages' own source ($HERE_STATE/repo) did not take them: the next entropy update may offer older ones"
  own_source
  not_offered "${names[@]}"
  forget_old_sets
  sync -f "$HERE_ROOT/var"        # else the note is back after a power cut now, and a whole install counts as half
}

# here_root_offer LIST: the packages into this computer's own source and no further. The updater finds them there.
here_root_offer() {
  local name file files=() names=()
  export LC_ALL=C.UTF-8
  umask 022
  pacman_free
  while read -r name file; do names+=("$name"); files+=("$file"); done <"$1"
  repo_put "${files[@]}" || die "$HERE_STATE/repo did not take them; nothing is offered"
  # One of this version may lie in pacman's cache, from an offer that was taken back: other files under the same name.
  for file in "${files[@]}"; do rm -f "$HERE_ROOT/var/cache/pacman/pkg/${file##*/}"; done
  not_offered "${names[@]}"
  for file in "${files[@]}"; do pac -Qp "$file"; done >>"$HERE_OFFERED"
  sync -f "$HERE_ROOT/var"
}

# takes_a_place NAME LIST: does the installed NAME clash with a package that LIST brings back?
takes_a_place() {
  local other version _
  while read -r other version _; do
    [[ $version == - ]] || ! awk '/^%CONFLICTS%$/ { f = 1; next } /^$/ { f = 0 } f' "$HERE_ROOT/var/lib/pacman/local/$1-$(installed_version "$1")/desc" | sed 's/[<>=].*//' | grep -qxF "$other" || return 0
  done <"$2"
  return 1
}

# here_root_back NUMBER: back to the state before that install.
here_root_back() {
  local name now version file files=() remove=() names=() over=() half= set=$HERE_KEPT/$1 later HELD=()
  export LC_ALL=C.UTF-8 ENTROPY_KEPT=1
  umask 022
  cut_off "$set" || pacman_free
  while read -r name now version file; do [[ $version == - ]] || files+=("$set/$file"); done < <(since "$set")
  # Half a change goes back also when it is close.
  ! grep -q '^omarchy-settings ' "$set/list" || cut_off "$set" || local BESIDE=1
  (( ! ${#files[@]} )) || disk_room "${files[@]}" || die "the disk is too full to go back: $ROOM; nothing was changed"
  files=()
  # After a cut the new files lie there without an owner, and a note that pacman had not finished stops its next transaction.
  if cut_off "$set"; then
    half=1 over=(--overwrite '*')
    pgrep -u 0 -x pacman >/dev/null || rm -f "$HERE_ROOT/var/lib/pacman/db.lck"
    while read -r name _; do
      for file in "$HERE_ROOT/var/lib/pacman/local/$name"-[0-9]*/; do [[ ! -d $file || ( -s $file/desc && -s $file/files ) ]] || rm -r "$file"; done
    done <"$set/list"
    # A power cut leaves new files with nothing in them, and pacman would take such a setting for the owner's own: it comes out of the
    # kept package again. One that the owner had emptied is empty there, too.
    cut -f1 "$set"/*.settings 2>/dev/null | LC_ALL=C sort -u | while IFS= read -r file; do
      grep -sqxF "$file"$'\t'"$(sha256sum </dev/null | cut -d' ' -f1)" "$set"/*.edited || [[ ! -f $HERE_ROOT/$file || -s $HERE_ROOT/$file ]] || rm -f -- "$HERE_ROOT/$file"
    done
  fi
  # Going back can be cut off too, and leaves the same note.
  [[ -n $half ]] || { begun >"$set/began"; sync -f "$set"; trap 'cut_off "$set" || rm -f "$set/began"' EXIT; }
  while read -r name now version file; do
    if [[ $version != - ]]; then names+=("$name-$version"); files+=("$set/$file")
    elif [[ $now != - ]]; then remove+=("$name"); fi
  done < <(since "$set")
  # What was new goes first: a file may have moved into it from a package that comes back. Others may need it by then, for the
  # moment until they go back too. But one that took the place of a package goes when that comes back, in one step with it.
  local swap=; ! grep -q '^omarchy-settings ' "$set/list" || { swap=1; homes_back; hold yes; held; greeter_meanwhile "$set"; stay_keep "$HERE_STATE/stay" $(cut -d' ' -f1 "$set/list"); watched_stay; over=(--overwrite "$([[ -n $half ]] && echo '*' || echo 'usr/*')" "${HELD[@]}"); }     # an overlay may have left a file of theirs
  local alone=() plain laid=; for name in "${remove[@]}"; do takes_a_place "$name" "$set/list" || alone+=("$name"); done
  plain=$(delivered $(since "$set" | awk '$2 != "-" { print $1 }') 2>/dev/null) || true        # half gone after a cut
  for name in "${remove[@]}"; do rm -f "$HERE_STATE/repo/$name"-[0-9]*.pkg.tar.zst; done
  remove=("${alone[@]}")
  (( ! ${#remove[@]} )) || pac -Rdd --noconfirm "${remove[@]}" || die "pacman did not remove ${remove[*]}"
  # --ask 4: an older package may conflict with what the newer one brought in, and then it is the newer one that goes.
  (( ! ${#files[@]} )) || pac -U --noconfirm --ask 4 "${over[@]}" "${files[@]}" || {
    [[ -z $swap ]] || cut_off "$set" || { hold no; watched_go; homes_stay; greeter_again "$set"; }        # refused, nothing touched: the login screen too stays as it was
    die "pacman did not put the kept set back; ./forge here --back tries it again"
  }
  [[ ! -s $set/unused ]] || pac -D --asdeps $(cut -d' ' -f1 "$set/unused") >/dev/null || true
  # After a cut the set has the settings from before it: they are the older names' already.
  [[ -z $swap ]] || { carry omarchy "$set/links"; edited_away "$set/edits"; stay_put "$HERE_STATE/stay"; let_go; greeter_again "$set" omarchy; }
  # The kept copies hold the owner's settings. pacman would now take those for the delivered ones and replace them at the next
  # upgrade, so its notes get the delivered sums back.
  for name in "${names[@]}"; do
    [[ -s $set/${name%-*-*}.settings ]] || continue
    now=$HERE_ROOT/var/lib/pacman/local/$name/files
    awk -F'\t' 'NR == FNR { was[$1] = $2; next } /^%/ { f = $0 == "%BACKUP%" } f && ($1 in was) { $0 = $1 "\t" was[$1] } 1' "$set/${name%-*-*}.settings" "$now" >"$now.new"
    mv "$now.new" "$now"
    # The other package's file still lay there, so pacman put this one's beside it. An edit made since stays, with that beside it.
    [[ -z $swap ]] || while IFS=$'\t' read -r file _; do
      now=$file file=$HERE_ROOT/$file; [[ -f $file.pacnew ]] || continue
      if cmp -s "$file" "$file.pacnew" || grep -sqxF "$now"$'\t'"$(sha256sum <"$file")" "$set/${name%-*-*}.edited"; then rm -- "$file.pacnew"
      elif [[ -n $half ]] || grep -qxF "$file" <<<"$plain"; then mv -- "$file.pacnew" "$file"; laid=1; fi
    done <"$set/${name%-*-*}.settings"
    # What pacman put aside when the package went is the owner's: back in its place.
    [[ ! -s $set/${name%-*-*}.edited ]] || while IFS=$'\t' read -r file now; do
      file=$HERE_ROOT/$file
      [[ ! -f $file.pacsave || $(sha256sum <"$file.pacsave") != "$now" ]] || mv -- "$file.pacsave" "$file"
    done <"$set/${name%-*-*}.edited"
  done
  [[ -z $half ]] || LC_ALL=C comm -23 <(LC_ALL=C sort -u "$set/files") <(pac -Qlq | cut -c$((${#HERE_ROOT} + 2))- | LC_ALL=C sort) | tac |
    while IFS= read -r file; do if [[ $file == */ ]]; then rmdir -- "$HERE_ROOT/$file" 2>/dev/null || true; else rm -f -- "$HERE_ROOT/$file"; fi; done
  # Settings that pacman had put aside before the cut: they are back in their place, and this is the same once more. What it put aside of
  # those that go is empty where the power took it.
  [[ -z $half ]] || cat "$set"/*.settings 2>/dev/null | cut -f1 | while IFS= read -r file; do
    file=$HERE_ROOT/$file; ! cmp -s "$file" "$file.pacsave" || rm -f "$file.pacsave"
  done
  [[ -z $half ]] || { grep '^etc/.*[^/]$' "$set/files" || true; } | while IFS= read -r file; do file=$HERE_ROOT/$file.pacsave; [[ ! -f $file || -s $file ]] || rm -f -- "$file"; done
  # Ours lies over some of those.
  [[ -z $laid || -n $HERE_ROOT || ! -x /usr/lib/entropy/overlay ]] || /usr/lib/entropy/overlay || note "Entropy's look is not back over the desktop: run /usr/lib/entropy/overlay"
  # What came from elsewhere stays out of our source: a later version from there would never be seen.
  local ours=(); for file in "${files[@]}"; do [[ ${file##*/} != @(entropy-*|omarchy-[0-9]*|omarchy-settings-*) ]] || ours+=("$file"); done
  repo_put "${ours[@]}" || note "the packages' own source ($HERE_STATE/repo) did not take them: the next entropy update may offer newer ones"
  not_offered $(cut -d' ' -f1 "$set/list")
  sync -f "$HERE_ROOT/var"
  kept_sets | while IFS= read -r later; do [[ $later < "$set" ]] || rm -rf "$later"; done
  sync -f "$HERE_ROOT/var"
  trap - EXIT
}

# The version of a package that is offered and not installed yet.
offered_version() { [[ ! -r $HERE_OFFERED ]] || awk -v n="$1" '$1 == n { v = $2 } END { print v }' "$HERE_OFFERED"; }

# ---- as yourself -----------------------------------------------------------------------------------------------

as_owner_of_root() {
  if [[ -n $HERE_ROOT ]]; then unshare --user --map-root-user env ENTROPY_HERE_ROOT="$HERE_ROOT" bash "$HERE/lib/here.sh" "$@"
  else sudo bash "$HERE/lib/here.sh" "$@"; fi
}

ask() {
  [[ $1 != 1 ]] || return 0
  [[ -t 0 ]] || die "there is nobody to ask; --yes answers for the owner"
  local a; read -rp "$2 [y/N] " a; [[ $a == [yY]* ]] || die "nothing changed"
}

# The watchers that entropy-session replaced, started as autostart.lua does it.
start_watchers() {
  local w
  for w in entropy-hyprland-monitor-watch entropy-drive-automount; do setsid uwsm-app -- "$w" >/dev/null 2>&1 </dev/null & done
}

# after PATHS: what the changed files need, said or done.
after() {
  local paths=$1 does=() later=() gone=() d
  grep -qE '^usr/lib/systemd/user/' <<<"$paths" && does+=("systemctl --user daemon-reload")
  # A helper whose unit went with the change still runs, and nothing ties it to the desktop any more: it would outlive the logout
  # and run beside the next one's. It is stopped before the shell starts anew, which takes over what it held.
  while read -r d; do
    [[ -z $d || -e $HERE_ROOT/usr/lib/systemd/user/$d ]] || { [[ -z $HERE_ROOT ]] && ! systemctl --user is-active -q "$d"; } || gone+=("$d")
  done < <(sed -nE 's#^usr/lib/systemd/user/([^/]+\.(service|socket))$#\1#p' <<<"$paths" | sort -u)
  (( ! ${#gone[@]} )) || does+=("systemctl --user stop ${gone[*]}")
  # The lock before sleep goes back to its script, and the screens and drives are not left unwatched until the next login.
  [[ " ${gone[*]} " != *" entropy-session.service "* ]] || does+=("systemctl --user try-restart entropy-sleep-lock.service" start_watchers)
  grep -qE '^usr/lib/(entropy/entropyd$|systemd/user/entropyd\.service)' <<<"$paths" && does+=("systemctl --user try-restart entropyd.service")
  grep -qE 'share/entropy/(desktop/default/)?hypr/' <<<"$paths" && does+=("reload the desktop's settings")
  grep -qE 'usr/share/entropy/(desktop/shell|interface)/|^usr/lib/qt6/qml/Entropy/|^usr/bin/quickshell$' <<<"$paths" && does+=("entropy-restart-shell")
  # Steps in the home from one version to the next, as the updater takes them. They talk to the shell.
  grep -qE '^usr/share/entropy/steps/' <<<"$paths" && does+=(entropy-migrate)
  grep -qE '^usr/lib/entropy/windows/entropy-windows\.so$' <<<"$paths" && later+=("title bars: at the next login")
  grep -qE '^usr/bin/greetd$' <<<"$paths" && later+=("the login prompt: at the next start")
  grep -qE '^usr/lib/libqt6engine' <<<"$paths" && later+=("the theme in Qt programs: at their next start")
  grep -qE '^usr/(lib/entropy/boot|lib/mkinitcpio|lib/initcpio)/' <<<"$paths" && later+=("the start: at the next boot")
  grep -qE '(entropy|lib/entropy)/(discord|steam|telegram)/' <<<"$paths" && later+=("Discord, Steam, Telegram: at their next start")
  d=$(sed -nE 's|^usr/lib/systemd/user/([^/]+)\.service$|\1|p' <<<"$paths" | sed '/^entropyd$/d' | sort -u | paste -sd' ')
  [[ -z $d ]] || later+=("$d: at the next login")
  for d in "${does[@]}"; do
    if [[ -n $HERE_ROOT ]]; then note "would run: $d"; continue; fi
    if ! in_desktop && [[ $d != systemctl* ]]; then note "at the next login: $d"; continue; fi
    note "$d"
    case $d in
      "reload the desktop's settings")
        if Hyprland --verify-config >/dev/null 2>&1; then hyprctl reload >/dev/null; hyprctl configerrors | sed '/^$/d'
        else note "the desktop's settings have a mistake (Hyprland --verify-config): not reloaded"; fi ;;
      *) $d || note "that did not work" ;;
    esac
  done
  for d in "${later[@]}"; do note "$d"; done
}

# Two desktops lie on the disk until then. Asked last, so that nobody's work is lost by it.
restart_now() {  # YES
  local a
  [[ -z $HERE_ROOT ]] || return 0
  [[ -t 0 && $1 != 1 ]] || { note "restart the computer when it suits you"; return 0; }
  read -rp "Restart now? Close what you work on first. [y/N] " a; [[ $a != [yY]* ]] || systemctl reboot
}

here_back() {
  local yes=$1 s set="" differs="" name now version file paths="" said=()
  while IFS= read -r s; do
    set=$s; differs=$(since "$s"); [[ -z $differs ]] || break
  done < <(kept_sets)
  [[ -n $set ]] || die "nothing is kept: no install of ./forge here is left to take back"
  [[ -n $differs ]] || die "nothing changed: what is kept is what is installed"
  while read -r name now version file; do
    said+=("$name $now -> ${version/#-/removed}")
    paths+=$(changed_paths "$(listing_of_installed "$name")" "$([[ $version == - ]] || listing_of_file "$set/$file")")$'\n'
  done <<<"$differs"
  say "Going back to before the install of $(LC_ALL=C date -r "$set/list" '+%B %-d, %H:%M')$(! cut_off "$set" || echo ', which was cut off')"; for name in "${said[@]}"; do note "$name"; done
  ask "$yes" "Put these back?"
  local swap=; grep -q '^omarchy-settings ' "$set/list" && swap=1
  as_owner_of_root back "${set##*/}"
  exec {here_lock}>&-
  if [[ -n $swap ]]; then say "Done. The next start brings the earlier desktop, and the homes get their old names back then."; restart_now "$yes"; return; fi
  after "$paths"
  say "Done."
}

stage_here() {
  local back=0 yes=0 offer=0 playing=0 names=() a p i
  for a in "$@"; do
    case $a in
      --back) back=1 ;;
      --offer) offer=1 ;;
      -y|--yes) yes=1 ;;
      --playing) playing=1 ;;
      -h|--help) sed -n '3,8s/^# *//p' "$HERE/lib/here.sh"; return ;;
      -*) die "forge here takes no $a" ;;
      *) a=${a%/}; a=${a##*/}; [[ " ${names[*]} " == *" $a "* ]] || names+=("$a") ;;       # also as the shell completes it: pkgs/NAME/
    esac
  done
  local pkgs=${PKGS:-$HERE/pkgs} out=${ENTROPY_OUT:-$BUILD/here}
  mkdir -p "$out"; exec {here_lock}>"$out/here.lock"; flock -n "$here_lock" || die "another ./forge here is running, or waits for an answer"
  (( playing )) || ! game_runs || die "a game is running; not now"
  # From a text console the way back stays open: a lock screen that broke is a reason to take it.
  (( ! (back && offer) )) || die "either --offer or --back"
  if (( ! offer )) && screen_locked && { (( ! back )) || in_desktop; }; then die "the screen is locked; unlock it first"; fi
  if (( back )); then (( ! ${#names[@]} )) || die "--back takes no package names: it puts back the whole kept set"; here_back "$yes"; return; fi

  IFS= read -r p < <(kept_sets) || true
  [[ -z $p ]] || ! cut_off "$p" || die "the last install was cut off in the middle: ./forge here --back first"
  if (( ! ${#names[@]} )); then
    for p in "$pkgs"/*/PKGBUILD; do
      p=${p%/PKGBUILD}; p=${p##*/}
      [[ $p != entropy-telegram ]] || continue
      ! installed_version "$p" >/dev/null || names+=("$p")
    done
    # What one of them newly needs comes along; the loop also sees what it adds. The rest waits to be named.
    for ((i = 0; i < ${#names[@]}; i++)); do
      for a in $(set +eu; startdir=$pkgs/${names[i]}; source "$startdir/PKGBUILD"; echo "${depends[@]}"); do
        a=${a%%[<>=]*}
        [[ -f $pkgs/$a/PKGBUILD && $a != entropy-telegram && " ${names[*]} " != *" $a "* ]] || continue
        names+=("$a"); note "$a is new: ${names[i]} needs it"
      done
    done
    for p in "$pkgs"/*/PKGBUILD; do
      p=${p%/PKGBUILD}; p=${p##*/}
      [[ $p != entropy-telegram && " ${names[*]} " != *" $p "* ]] || continue
      # One that takes the place of an installed package of before comes, too.
      for a in $(set +eu; startdir=$pkgs/$p; source "$startdir/PKGBUILD"; echo "${replaces[@]}"); do
        installed_version "${a%%[<>=]*}" >/dev/null || continue
        names+=("$p"); note "$p comes in place of ${a%%[<>=]*}"; continue 2
      done
      [[ $p == entropy-keyring && ! -s $pkgs/$p/files/usr/share/pacman/keyrings/entropy.gpg ]] || note "$p is not installed; name it to add it"
    done
  fi
  (( ${#names[@]} )) || die "none of Entropy's packages is installed"
  for p in "${names[@]}"; do
    [[ -f $pkgs/$p/PKGBUILD ]] || die "there is no package $p"
    [[ $p != entropy-telegram ]] || die "Telegram takes hours and is not built here: ./forge pkgs entropy-telegram, then sudo pacman -U build/ready/entropy-telegram-*.pkg.tar.zst"
  done
  # The build and the sums of the overlay take root by sudo -n, which does not ask: without it the sums would come out empty.
  keep_sudo
  PKGS=$pkgs "$HERE/lib/overlay-sums" "${names[@]}" >/dev/null

  local build=() version ver rel stamp have sum
  for p in "${names[@]}"; do
    stamp=$HERE_ROOT/usr/share/entropy/source.d/$p       # a package from before the sums has none, and counts as changed once
    sum=$(source_sum "$p"); version=$(installed_version "$p") || version=""
    [[ -z $version || ! -r $stamp || $(<"$stamp") != "$sum" ]] || continue
    have=$(offered_version "$p")
    if [[ -n $have ]] && (( offer )) && [[ $(bsdtar -xOf "$HERE_STATE/repo/$p-$have"-*.pkg.tar.zst "usr/share/entropy/source.d/$p" 2>/dev/null) == "$sum" ]]; then continue; fi
    # What is installed or offered under a version stays the only one with it: a changed package gets a new pkgrel, in pkgs/ too.
    ver=$(sed -n 's/^pkgver=//p' "$pkgs/$p/PKGBUILD"); rel=$(sed -n 's/^pkgrel=//p' "$pkgs/$p/PKGBUILD") have="$version $have"
    for a in $have; do
      [[ $a != *-*.* || ${a##*-} != *.* ]] || a=${a%.*}         # 3.1 is 3, built once more on this computer for another Qt
      if [[ $ver == "${a%-*}" ]] && (( rel <= ${a##*-} )); then
        sed -i "s/^pkgrel=.*/pkgrel=$((${a##*-} + 1))/" "$pkgs/$p/PKGBUILD"
        note "$p: pkgrel $rel -> $((${a##*-} + 1))"
        rel=$((${a##*-} + 1))
      fi
    done
    build+=("$p")
  done
  # The two packages from before go when entropy-desktop comes in their place.
  local gone=() o
  for o in omarchy omarchy-settings; do
    [[ " ${build[*]} " != *" entropy-desktop "* ]] || ! installed_version "$o" >/dev/null || gone+=("$o")
  done
  (( ! offer || ! ${#gone[@]} )) || die "entropy-desktop takes the place of ${gone[*]}: ./forge here brings it to this computer, entropy update to others"
  (( ${#build[@]} )) || die "nothing changed$( (( ! offer )) || [[ ! -s $HERE_OFFERED ]] || echo ': the updater offers all of it already')"
  ENTROPY_OUT=$out "$HERE/forge" pkgs "${build[@]}"

  local list=$out/install.list paths="" changed said=() file
  : >"$list"
  for p in "${gone[@]}"; do said+=("$p  $(installed_version "$p") -> removed"); done
  for p in "${build[@]}"; do
    file=$(echo "$out/repo/$p"-[0-9]*.pkg.tar.zst)
    [[ -f $file ]] || die "$p was not built"
    changed=$(changed_paths "$(listing_of_installed "$p")" "$(listing_of_file "$file")")
    paths+=$changed$'\n'
    version=$(installed_version "$p") || { version="not installed"; (( ! offer )) || note "$p is not installed: the updater brings it only when another one needs it"; }
    said+=("$p  $version -> $(pac -Qp "$file" | cut -d' ' -f2)  ($(grep -c . <<<"$changed" || true) files)")
    echo "$p $file" >>"$list"
  done
  say "To $( (( offer )) && echo offer || echo install)"; for a in "${said[@]}"; do note "$a"; done
  if (( offer )); then
    ask "$yes" "Offer these in the updater?"
    as_owner_of_root offer "$list"
    exec {here_lock}>&-
    [[ -n $HERE_ROOT ]] || /usr/lib/entropy/entropy-updater look >/dev/null 2>&1 || true        # so that the bar shows them now
    say "Done. The updater installs them; ./forge here --back works as after an install here."
    return
  fi
  ask "$yes" "Install these? What is installed now is kept for ./forge here --back."
  (( playing )) || ! game_runs || die "a game is running now; nothing changed"      # the build takes a while
  ! screen_locked || die "the screen is locked now; nothing changed"
  as_owner_of_root apply "$list"
  exec {here_lock}>&-         # what is started now outlives this
  if (( ${#gone[@]} )); then
    p=$HERE_ROOT/usr/lib/entropy/check-system
    [[ ! -r $p ]] || while IFS=$'\t' read -r _ a file; do note "$a: $file. Go back before the next start: ./forge here --back"; done < <(bash "$p" --login "$HERE_ROOT")
    file=$(still_named entropy); [[ -z $file ]] || { note "These still name commands or files of before, and are yours to change:"; while read -r p; do note "  $p"; done <<<"$file"; }
    say "Done. The next start brings the new desktop, and the settings in your home move to their new folders then. ./forge here --back puts the earlier packages back."
    restart_now "$yes"; return
  fi
  after "$paths"
  say "Done. ./forge here --back puts the earlier packages back."
}

if [[ ${BASH_SOURCE[0]} == "$0" ]]; then
  source "$(dirname "$(readlink -f "$0")")/common.sh"
  [[ $EUID -eq 0 && ${1:-} == @(apply|back|offer) ]] || die "lib/here.sh is run by ./forge here"
  step=$1; shift; "here_root_$step" "$@"
fi
