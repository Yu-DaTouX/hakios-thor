#!/bin/bash
# The "xl enter" image for thor: Silicium UEFI + a payload that only carries the loader in USB mode.
set -e
OUT=${1:?output dir}
cp /mnt/e/IOS/hakios-thor/mkxnuimg-thor.py ~/hakios-thor/
cd ~/hakios-thor
mkdir -p "$OUT"
python3 xnuloader/mkpayload.py -o "$OUT/usb-payload.bin" loader.efi=xnuloader/loader-thor.efi --usb
python3 mkxnuimg-thor.py --mode ${MODE:-RELEASE} -p "$OUT/usb-payload.bin" -o "$OUT/xnu-thor-usb.img"
cp xnuloader/loader-thor.efi ~/hk/Mu-Silicium/Build/thorPkg/${MODE:-RELEASE}_CLANGPDB/FV/SILICIUM_UEFI.fd "$OUT/"
cd "$OUT" && sha256sum * | tee SHA256SUMS
