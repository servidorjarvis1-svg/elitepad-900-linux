#!/bin/sh
# Builds a small initramfs that mounts root= and starts the system on it.
# Contents: static busybox, ./init and the WiFi files the built-in ath6kl driver
# asks for in the first second of boot. No SSH server, no keys, no network setup.
#
# Run on Debian/Ubuntu: sh build-initramfs.sh [output.gz]
# It downloads three Debian packages (busybox-static i386 needs
# `dpkg --add-architecture i386 && apt-get update`), or set DEBS= to a directory
# that already has them.
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
OUT=$(realpath -m "${1:-initramfs-elitepad-generic.gz}")
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
DEBS=${DEBS:-}
if [ -z "$DEBS" ]; then
  DEBS=$T/debs; mkdir "$DEBS"
  (cd "$DEBS" && apt-get download busybox-static:i386 firmware-atheros wireless-regdb)
fi
for p in busybox-static firmware-atheros wireless-regdb; do
  dpkg-deb -x "$(ls "$DEBS"/${p}_*.deb | head -1)" "$T/x"
done
R=$T/root
mkdir -p "$R/bin" "$R/sbin" "$R/usr/bin" "$R/usr/sbin" "$R/proc" "$R/sys" "$R/dev" "$R/run" \
  "$R/newroot" "$R/usr/share/doc" "$R/lib/firmware/ath6k/AR6004/hw1.3"
install -m755 "$(find "$T/x" -name busybox -type f -perm -100 | head -1)" "$R/bin/busybox"
ln -s busybox "$R/bin/sh"
install -m755 "$HERE/init" "$R/init"
FW=$(dirname "$(find "$T/x" -path '*firmware/ath6k' -type d)")
cp "$FW"/ath6k/AR6004/hw1.3/bdata.bin "$FW"/ath6k/AR6004/hw1.3/fw-3.bin "$R/lib/firmware/ath6k/AR6004/hw1.3/"
# a mainline kernel only trusts the upstream signature, not Debian's
cp "$FW/regulatory.db-upstream" "$R/lib/firmware/regulatory.db"
cp "$FW/regulatory.db.p7s-upstream" "$R/lib/firmware/regulatory.db.p7s"
for p in busybox-static firmware-atheros wireless-regdb; do
  mkdir -p "$R/usr/share/doc/$p"; cp "$T/x/usr/share/doc/$p/copyright" "$R/usr/share/doc/$p/"
done
find "$R" -exec touch -h -d @0 {} +
cd "$R" && find . | LC_ALL=C sort | cpio -o -H newc -R 0:0 --quiet --reproducible | gzip -9n > "$OUT"
ls -l "$OUT"
