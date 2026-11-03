#!/usr/bin/env bash
# Build only; never invokes adb/fastboot or writes a phone partition.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
output=${1:?Usage: build-thor.sh NEW_OUTPUT_DIRECTORY}
kernel=${2:?Usage: build-thor.sh NEW_OUTPUT_DIRECTORY REVIEWED_KERNEL}
mkdir "$output"
output=$(realpath "$output")
kernel=$(realpath "$kernel")
cd "$here"
# This bring-up uses an open, static PID 1 and no Apple identity or user space.
bash mkidentity.sh --placeholder
ramdisk=${THOR_RAMDISK:-}
if [ -z "$ramdisk" ]; then
  source ../xnu-env.sh
  xnu-clang -arch arm64 -Os -static -nostdlib -ffreestanding -fno-stack-protector -fno-builtin \
    -Wall -Wextra -Werror -Wl,-e,_start -Wl,-pagezero_size,0x100000000 \
    -o "$output/thor-init" ../devices/thor/user-init.c
  ramdisk="$output/thor-init"
fi
clang --target=aarch64-unknown-windows -ffreestanding -fno-builtin -fno-stack-protector -fshort-wchar \
  -mgeneral-regs-only -O1 -Wall -Wextra -Werror -Wno-unused-parameter ${THOR_CFLAGS:-} \
  -c thor_loader.c -o "$output/thor-loader.obj"
lld-link /subsystem:efi_application /entry:efi_main /nodefaultlib /base:0xAA000000 \
  /out:"$output/thor-loader.efi" "$output/thor-loader.obj"
checkpoint=$(awk '/^#define THOR_BRINGUP_CHECKPOINT / {print $3}' thor_boot.h)
# The command line is checked byte for byte on both sides, so take exactly what the C code
# will see: run the same header through the preprocessor instead of matching text by hand.
command=$(printf '#include "thor_boot.h"\nTHOR_BOOT_COMMAND\n' | \
  clang -E -P -x c - | grep -v '^[[:space:]]*$' | tail -n 1 | sed 's/^[[:space:]]*"//; s/"[[:space:]]*$//')
[ -n "$command" ] || { echo "build-thor.sh: no THOR_BOOT_COMMAND for checkpoint $checkpoint in thor_boot.h" >&2; exit 1; }
python3 mkpayload.py --no-version --checkpoint "$checkpoint" --cmdline "$command" \
  -o "$output/thor-payload.bin" "kernel=$kernel" "ramdisk=$ramdisk"
python3 compress-thor-payload.py "$output/thor-payload.bin" "$output/thor-payload.guided"
cp thor_boot.h "$output/ThorBoot.h"
sha256sum "$output/thor-loader.efi" "$output/thor-payload.bin"
