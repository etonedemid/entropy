# The image: one file that starts from a USB stick without installing anything, and that the installer unpacks.
# It starts the way the installed system does: the firmware runs the kernel itself, with no menu in between.
#
#   ./forge iso            for keeping: packed tight
#   ./forge iso quick      for testing: packed fast, bigger
stage_iso() {
  local quick="" kver iso work=${ENTROPY_OUT:-$BUILD}/iso size level=(-comp zstd -Xcompression-level 15 -b 1M)
  [[ ${1:-} != quick ]] || { quick=1; level=(-comp zstd -Xcompression-level 1 -b 512K); }
  source "$HERE/entropy.conf"
  [[ -e $ROOTFS/usr/lib/entropy/live/home.tar.zst ]] || die "there is no finished system in build/root yet: run ./forge root first"
  kver=$(cd "$ROOTFS/usr/lib/modules" && ls -d *-cachyos | grep -v lts | sort -V | tail -1)
  iso=$OUT/entropyos-$OS_VERSION-x86_64${quick:+-quick}.iso
  [[ -z ${ENTROPY_PUBLIC:-} ]] || { [[ -z ${ENTROPY_SIGN:-} ]] || die "an image for everybody is not signed with this computer's keys"; iso=$OUT/entropyos-$OS_VERSION-$(date -u +%Y%m%d)-x86_64${quick:+-quick}.iso; }
  mkdir -p "$OUT" "$work"/{tree/entropyos/x86_64,esp}; rm -f "$work"/tree/entropyos/x86_64/* "$work"/esp/*

  # The kernel line: the live system's own part, then the same log and system settings the installed one gets.
  { echo "archisobasedir=entropyos archisolabel=$ISO_LABEL cow_spacesize=60% copytoram=n entropy.live"
    grep -hv '^\s*#' "$HERE"/pkgs/entropy-boot/files/usr/lib/entropy/boot/cmdline.d/*.conf | sed 's/^rw //'; } | tr '\n' ' ' >"$work/cmdline"

  say "Making the live start-up image and packing the system"
  ( in_root "$ROOTFS" --bind "$HERE:/src:ro" --bind "$work:/out" -- mkinitcpio -c /src/lib/iso-initcpio.conf -k "$kver" \
      --kernelimage "/usr/lib/modules/$kver/vmlinuz" --cmdline /out/cmdline --osrelease /usr/lib/os-release --no-ukify \
      -g /out/esp/live.initrd -U /out/esp/BOOTX64.EFI >"$work/initcpio.log" 2>&1
    [[ -s $work/esp/BOOTX64.EFI ]] || { tail -20 "$work/initcpio.log"; exit 1; } ) & local a=$!
  # What a system collects while it is made has no place in the image.
  ( in_root "$BUILDER" --bind "$ROOTFS:/root-tree:ro" --bind "$work:/out" -- mksquashfs /root-tree /out/tree/entropyos/x86_64/airootfs.sfs \
      -mem 4G -noappend -no-progress -quiet "${level[@]}" -processors "$(nproc)" -wildcards \
      -e 'var/cache/pacman/pkg/*' 'var/log/*' 'var/tmp/*' 'tmp/*' 'run/*' 'proc/*' 'sys/*' 'dev/*' 'boot/*' 'root/.*_history' '.snapshots' >"$work/squash.log" 2>&1 ||
    { tail -20 "$work/squash.log"; exit 1; } ) & local b=$!
  wait $a || die "the live start-up image failed"
  wait $b || die "packing the system failed"

  # With this computer's own Secure Boot keys the stick also starts while Secure Boot is on. Only the signature goes in.
  if [[ -n ${ENTROPY_SIGN:-} ]]; then sudo -n sbctl sign "$work/esp/BOOTX64.EFI" >/dev/null || die "signing the start-up image failed"; note "signed for this computer's Secure Boot"; fi

  say "Writing the image"
  in_root "$BUILDER" --bind "$work:/out" --bind "$OUT:/iso" --bind "$HERE:/src:ro" -- env LABEL="$ISO_LABEL" NAME="${iso##*/}" bash -c '
    set -e
    cd /out/tree/entropyos/x86_64 && sha512sum airootfs.sfs >airootfs.sha512
    cd /out; [[ ! -f /src/config/on-the-stick.txt ]] || cp /src/config/on-the-stick.txt tree/READ-ME.txt
    install -m755 /src/pkgs/entropy-install/files/usr/lib/entropy/install/from-iso tree/install.sh
    mb=$(( ($(stat -c %s esp/BOOTX64.EFI) / 1048576) + 12 )); rm -f esp.img; mkfs.vfat -C -F 32 -n ENTROPY_EFI esp.img $(( (mb < 40 ? 40 : mb) * 1024 )) >/dev/null
    mmd -i esp.img ::/EFI ::/EFI/BOOT; mcopy -i esp.img esp/BOOTX64.EFI ::/EFI/BOOT/BOOTX64.EFI
    xorriso -no_rc -as mkisofs -quiet -iso-level 3 -full-iso9660-filenames -joliet -joliet-long -rational-rock -volid "$LABEL" -appid Entropy \
      -partition_offset 16 -append_partition 2 C12A7328-F81F-11D2-BA4B-00A0C93EC93B esp.img -appended_part_as_gpt \
      -eltorito-alt-boot -e --interval:appended_partition_2:all:: -no-emul-boot -output "/iso/$NAME.new" tree 2>xorriso.log || { tail xorriso.log; exit 1; }
    mv -f "/iso/$NAME.new" "/iso/$NAME"; chown 1000:1000 "/iso/$NAME"'
  size=$(stat -c %s "$iso"); say "Ready: ${iso#"$HERE/"}  $(( size / 1048576 )) MB"
}
