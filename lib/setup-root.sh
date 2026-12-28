#!/usr/bin/env bash
# Runs inside the new system (chroot), after every package is in place: language, accounts, services and
# the parts of the setup that belong to the desktop. /src is the project folder, read-only.
set -euo pipefail
export ENTROPY_PATH=/usr/share/entropy/desktop PATH=/usr/share/entropy/desktop/bin:$PATH
source /src/entropy.conf
export ENTROPY_INSTALL_USER=      # entropy-apply-lock: no account yet
t0=$SECONDS
# Runs one step strictly: any failing command inside it fails the step (an if around the call would switch that off).
step() {
  local s=$SECONDS out rc
  set +e; out=$(set -e; "$1" 2>&1); rc=$?; set -e
  if (( rc == 0 )); then printf '  %-16s ok  %ss\n' "$1" $((SECONDS - s))
  else printf '  %-16s FAILED (%s)\n%s\n' "$1" "$rc" "$(tail -25 <<<"$out")"; failed=1; fi
}
failed=0

language() {
  sed -i -E 's/^#(en_US\.UTF-8)/\1/' /etc/locale.gen
  locale-gen
  ln -sfn /usr/share/zoneinfo/UTC /etc/localtime
  printf 'LANG=en_US.UTF-8\n' > /etc/locale.conf
  printf 'KEYMAP=us\nXKBLAYOUT=us\nXKBOPTIONS=grp:alt_shift_toggle\n' > /etc/vconsole.conf
}

sources() {
  install -Dm644 /src/config/pacman.conf /etc/pacman.conf
  install -d -m755 /var/lib/entropy/repo
  if [[ -x /usr/lib/entropy/updates-source ]]; then      # the releases have the packages; the folder is for what is built there
    /usr/lib/entropy/updates-source on
    local k; for k in db files; do bsdtar --zstd -cf /var/lib/entropy/repo/entropy.$k.tar.zst -T /dev/null; ln -sf entropy.$k.tar.zst /var/lib/entropy/repo/entropy.$k; done
  else cp -f /src/build/repo/entropy.{db,files}* /src/build/repo/*.pkg.tar.zst /var/lib/entropy/repo/; fi
  # Arch ships its list of servers with every one of them commented out.
  grep -q '^Server' /etc/pacman.d/mirrorlist || sed -i '1i Server = https://geo.mirror.pkgbuild.com/$repo/os/$arch\nServer = https://fastly.mirror.pkgbuild.com/$repo/os/$arch\nServer = https://mirrors.kernel.org/archlinux/$repo/os/$arch\n' /etc/pacman.d/mirrorlist
  local r; for r in $(pacman-conf --repo-list); do pacman-conf -r "$r" Server | grep -q . || { echo "no server for [$r]" >&2; return 1; }; done
  rm -rf /etc/pacman.d/gnupg      # made on each machine at its first start, never shared through the image
}

desktop_parts() {
  local s
  for s in theme-system browser-policy increase-lockout-limit lockscreen-pam ssh-command-path ssh-keepalive ntsync; do
    bash -eE -c 'source "$1"' bash "$ENTROPY_PATH/setup/system/$s.sh"
  done
  entropy-theme-set-browser-policy 040202      # themes/entropy/chromium.theme
}

# Our versions of files that belong to other packages, and the system's name. The package hooks do this too; here it must be true before
# an account is made, because that copies /etc/skel and asks for the default theme.
look() {
  /usr/lib/entropy/identity
  local said; said=$(/usr/lib/entropy/overlay 2>&1)      # a file it could not lay means our copy is of an older original
  if grep "changed upstream" <<<"$said"; then
    echo "Look at those files. When ours still fit, run lib/overlay-sums PACKAGE with the package they are in, then ./forge root again." >&2; return 1
  fi
  glib-compile-schemas /usr/share/glib-2.0/schemas
  gtk-update-icon-cache -qf /usr/share/icons/hicolor
  local d; for d in /usr/share/icons/Entropy; do [[ ! -f $d/index.theme ]] || gtk-update-icon-cache -qf "$d"; done
  fc-cache -s
  dconf update
}

# Nothing comes in unless it is asked for: phone link (KDE Connect). The installer copies your own rules.
firewall() {
  ufw default deny incoming
  ufw default allow outgoing
  ufw allow 1714:1764/tcp comment 'KDE Connect'
  ufw allow 1714:1764/udp comment 'KDE Connect'
  sed -i 's/^ENABLED=.*/ENABLED=yes/' /etc/ufw/ufw.conf
}

services() {
  systemctl enable NetworkManager systemd-resolved systemd-timesyncd systemd-oomd bluetooth avahi-daemon.socket \
    power-profiles-daemon fstrim.timer snapper-cleanup.timer ufw greetd ananicy-cpp entropy-live
  # For everyone who logs in, not only for accounts that go through the desktop's own first run.
  systemctl --global enable entropyd.service entropy-sleep-lock.service entropy-recover-internal-monitor.service
  systemctl mask NetworkManager-wait-online.service systemd-networkd-wait-online.service
  systemctl set-default graphical.target
  ln -sfn /run/systemd/resolve/stub-resolv.conf /etc/resolv.conf 2>/dev/null || true
}

# A desktop for the live system, set up once here so that starting it only unpacks an archive.
live_home() {
  useradd -m -u 1000 -s /usr/bin/bash entropy
  runuser -u entropy -- env -i HOME=/home/entropy USER=entropy LOGNAME=entropy LANG=en_US.UTF-8 \
    PATH=/usr/share/entropy/desktop/bin:/usr/local/bin:/usr/bin TERM=dumb bash -c 'cd; /usr/lib/entropy/install/new-home'
  # What the live desktop opens with has to be ours: a wrong theme here means the look was not in place yet.
  grep -qx entropy /home/entropy/.local/state/entropy/current/theme.name 2>/dev/null || { echo "the live account's theme is '$(cat /home/entropy/.local/state/entropy/current/theme.name 2>/dev/null)', not entropy"; return 1; }
  install -d /usr/lib/entropy/live
  tar --zstd -C /home -cpf /usr/lib/entropy/live/home.tar.zst entropy
  userdel -r entropy
}

tidy() {
  rm -rf /var/cache/pacman/pkg/* /var/log/*.log /var/log/journal/* /root/.cache /etc/.pwd.lock
  : > /etc/machine-id
  rm -f /var/lib/systemd/random-seed /etc/ssh/ssh_host_*
  touch /etc/.updated /var/.updated   # nothing left for ldconfig and friends to redo at the first start
}

for s in language sources desktop_parts look firewall services live_home tidy; do step "$s"; done
printf 'system ready in %ss\n' $((SECONDS - t0))
exit $failed
