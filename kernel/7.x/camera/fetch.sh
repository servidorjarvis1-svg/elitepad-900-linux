#!/bin/sh
# Bring the CSS 1.5 code that Intel published (GPL, in the kernel of the ASUS
# ZenFone A500CG) and apply css.patch. Run it in this directory.
set -e
URL=https://github.com/shakalaca/ASUS_ZenFone_A500CG_A600CG.git
REV=517a6110c54213967b459ab9d0d68f11de3ee2a9
P=linux/modules/camera/drivers/media/pci/atomisp2
[ ! -e css ] || { echo "css/ is already here"; exit 1; }
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
git -C "$T" init -q
git -C "$T" remote add origin "$URL"
git -C "$T" sparse-checkout set --no-cone "/$P/css2300/" "/$P/atomisp_driver_css15/hrt/"
git -C "$T" fetch -q --depth 1 --filter=blob:none origin "$REV"
git -C "$T" checkout -q FETCH_HEAD
cp -r "$T/$P/css2300" css
cp "$T/$P/atomisp_driver_css15/hrt/device_access.c" clv-access.c
patch -p1 < css.patch
