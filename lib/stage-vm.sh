# Kernel and start-up image for the test machines (tests/vm), kept outside the system image.
stage_vm() {
  local out=$BUILD/vmboot kver
  kver=$(cd "$ROOTFS/usr/lib/modules" && ls -d *-cachyos | grep -v lts | sort -V | tail -1)
  mkdir -p "$out"
  if [[ -s $out/initramfs && $(cat "$out/kver" 2>/dev/null) == "$kver" && $out/initramfs -nt $HERE/config/vm-initcpio.conf ]]; then note "test kernel $kver is current"; return; fi
  say "Preparing the test machines' kernel ($kver)"
  in_root "$ROOTFS" --bind "$HERE:/src:ro" --bind "$out:/out" -- mkinitcpio -c /src/config/vm-initcpio.conf -k "$kver" -g /out/initramfs >"$BUILD/vmboot.log" 2>&1 || { tail -20 "$BUILD/vmboot.log"; die "the test start-up image failed"; }
  sudo -n cp "$ROOTFS/usr/lib/modules/$kver/vmlinuz" "$out/vmlinuz"
  sudo -n chown "$(id -u):$(id -g)" "$out"/{vmlinuz,initramfs}; chmod 644 "$out"/{vmlinuz,initramfs}
  echo "$kver" > "$out/kver"
}
