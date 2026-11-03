#!/bin/bash
# The XNU loader for thor under its Silicium UEFI (devices/thor: thorPkg with the phone's own drivers).
# Same loader.c as every phone; what differs: the payload address the boot shim copies to (the top 64 MiB of
# ABL's "Kernel" region; 0xF0000000 is TrustZone's on this phone) and no log written to any partition.
set -e
cd "$(dirname "$0")"
[ -f identity.h ] || ./mkidentity.sh
if grep -q placeholder identity.h; then
	echo "build-thor-uefi.sh: identity.h is the placeholder: Darwin will not start (xnuloader/mkidentity.sh)" >&2
fi
clang --target=aarch64-unknown-windows -ffreestanding -fno-builtin -fno-stack-protector -fshort-wchar \
  -mgeneral-regs-only -O1 -Wall -Wextra -Wno-unused-parameter \
  -DPAYLOAD_BASE=0xB4000000ULL -DNO_LOG_PARTITION -c loader.c -o loader-thor.obj
lld-link /subsystem:efi_application /entry:efi_main /nodefaultlib /base:0xA1000000 /out:loader-thor.efi loader-thor.obj
ls -la loader-thor.efi
