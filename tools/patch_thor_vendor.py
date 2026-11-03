#!/usr/bin/env python3
"""Apply one verified pong-equivalent patch to a NEW thor PE/COFF file.

Usage:
  python patch_thor_vendor.py tz INPUT.efi NEW_OUTPUT.efi [--dry-run]
  python patch_thor_vendor.py clock INPUT.efi NEW_OUTPUT.efi [--dry-run]
  python patch_thor_vendor.py ufs INPUT.efi NEW_OUTPUT.efi [--dry-run]
  python patch_thor_vendor.py usb INPUT.efi NEW_OUTPUT.efi [--dry-run]

Output must be inside this script's analysis directory. Never overwrites a
file. No PE checksum update: these input files and pong references use zero.
No build, flashing, source changes, or in-place vendor binary modification.
"""
import argparse
import hashlib
from pathlib import Path
import struct

ANALYSIS_DIR = Path(__file__).resolve().parent
PATCHES = {
    "tz": {
        "size": 69632,
        "sha256": "7c7281b15b64a47ec9e112ee3a397fca8dc45d74714f51ebc81edc357c47bbd9",
        "offset": 0xF55C,
        "old": bytes.fromhex("00"),
        "new": bytes.fromhex("01"),
        "output_sha256": "c263642672ee0c287bc7caf5f3dcae99a6d422ef799d02320683e7271e441b08",
    },
    "clock": {
        "size": 200704,
        "sha256": "f855406a63e4254695c0178036f5be5780aa78df52a7fb69fff6e9bf88ffb732",
        "offset": 0xBFFC,
        "old": bytes.fromhex("37 e7 ff 97"),  # BL RVA 0x5CD8
        "new": bytes.fromhex("1f 20 03 d5"),  # NOP, exactly as in pong
        "output_sha256": "a45d32e7a5a3e5f07d6002eaf6f3fac8ad18796154fb3df5daf3ebcbcdb51cb8",
    },
    "ufs": {
        "size": 131072,
        "sha256": "c76d6f7522dcf69c6c7e8e6c5a978abbaf8bafca7dfddec115e43b3929029df6",
        "offset": 0x9A80,
        "old": bytes.fromhex("18 05 00 94 80 fd ff 35"),
        "new": bytes.fromhex("21 00 80 52 64 05 00 94"),  # MOV W1,#1; BL RVA 0xB014
        "output_sha256": "d9531c679e818a5d59a88de73443d663292010c433328bc7f5e96fec7bcde786",
    },
    "usb": {
        "size": 106496,
        "sha256": "2c90173448c379e87da5b551701c3d9bb2ff51acdedd94db13479eb29233c3e6",
        "offset": 0x5348,
        "old": bytes.fromhex("c8 01 00 34"),  # CBZ W8,RVA 0x5380
        "new": bytes.fromhex("0e 00 00 14"),  # B RVA 0x5380: skip USB0 IOMMU detach
        "output_sha256": "6b4ea2b59346fae043814289dbb9cbf505130da54ea9ec9781415e57f9e6556c",
    },
}


def patch_bytes(kind, data):
    """Validate the complete input before constructing output in memory."""
    spec = PATCHES[kind]
    digest = hashlib.sha256(data).hexdigest()
    if digest != spec["sha256"]:
        raise ValueError(f"SHA-256 mismatch: got {digest}; expected {spec['sha256']}")
    if len(data) != spec["size"]:
        raise ValueError("Unexpected file size")
    offset, old, new = spec["offset"], spec["old"], spec["new"]
    if data[offset:offset + len(old)] != old:
        raise ValueError(f"Old bytes mismatch at file offset 0x{offset:X}")
    if len(old) != len(new):
        raise ValueError("Patch must preserve file size")
    if data[:2] != b"MZ":
        raise ValueError("Not a DOS/PE image")
    pe = struct.unpack_from("<I", data, 0x3C)[0]
    if data[pe:pe + 4] != b"PE\0\0":
        raise ValueError("Missing PE signature")
    checksum_offset = pe + 24 + 64
    if checksum_offset != 0xEB0 or struct.unpack_from("<I", data, checksum_offset)[0] != 0:
        raise ValueError("Unexpected PE checksum field")
    patched = data[:offset] + new + data[offset + len(old):]
    if hashlib.sha256(patched).hexdigest() != spec["output_sha256"]:
        raise ValueError("Unexpected output SHA-256")
    return patched


def checked_output(source, output):
    source, output = source.resolve(), output.resolve()
    try:
        output.relative_to(ANALYSIS_DIR)
    except ValueError:
        raise ValueError(f"Output must be under {ANALYSIS_DIR}") from None
    if source == output:
        raise ValueError("In-place patching is forbidden")
    if output.exists():
        raise ValueError("Output already exists; refusing to overwrite")
    return output


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("kind", choices=PATCHES)
    parser.add_argument("input", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--dry-run", action="store_true", help="Validate; do not write any file")
    args = parser.parse_args()
    try:
        output = checked_output(args.input, args.output)
        patched = patch_bytes(args.kind, args.input.read_bytes())
        spec = PATCHES[args.kind]
        print(f"Verified input SHA-256: {spec['sha256']}")
        print(f"File offset 0x{spec['offset']:X}: {spec['old'].hex(' ')} -> {spec['new'].hex(' ')}")
        print(f"Output SHA-256: {spec['output_sha256']}")
        print("PE checksum: retained as 0 at file offset 0xEB0")
        if args.dry_run:
            print("DRY RUN: no file written")
            return
        output.parent.mkdir(parents=True, exist_ok=True)
        with output.open("xb") as stream:
            stream.write(patched)
        print(f"Created: {output}")
    except (OSError, ValueError, struct.error) as exc:
        parser.exit(1, f"ERROR: {exc}\n")


if __name__ == "__main__":
    main()
