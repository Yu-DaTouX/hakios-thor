#!/usr/bin/env python3
"""Store a bounded LZMA GUIDed section inside a RAW FFS file.

The BDS decodes it directly into its reserved payload RAM, avoiding full-sized
ReadSection copies in the UEFI heap. No phone access or downloads.
"""
from pathlib import Path
import lzma
import struct
import sys
import uuid


def capacity():
    """The payload RAM size the loader reserves, from the one header both sides share."""
    import re
    text = (Path(__file__).resolve().parent / "thor_boot.h").read_text()
    found = re.search(r"^#define THOR_PAYLOAD_CAPACITY (0x[0-9A-Fa-f]+)ULL$", text, re.M)
    if not found:
        raise ValueError("thor_boot.h has no THOR_PAYLOAD_CAPACITY")
    return int(found[1], 16)


def main(source, output):
    data = source.read_bytes()
    limit = capacity() - 0x100000          # the last MiB is the panic log region
    if not 32 <= len(data) <= limit:
        raise ValueError(f"Payload {len(data)} exceeds reserved destination {limit}")
    stream = lzma.compress(data, format=lzma.FORMAT_ALONE, preset=6)
    # EDK2 requires the standalone header's decoded size, not the unknown-size marker.
    stream = stream[:5] + struct.pack("<Q", len(data)) + stream[13:]
    if lzma.decompress(stream, format=lzma.FORMAT_ALONE) != data:
        raise ValueError("Compressed payload round trip failed")
    size = 24 + len(stream)
    if size >= 0xFFFFFF:
        raise ValueError("Unexpected extended-section size")
    header = struct.pack("<I", size)[:3] + b"\x02"
    header += uuid.UUID("ee4e5898-3914-4259-9d6e-dc7bd79403cf").bytes_le
    header += struct.pack("<HH", 24, 1)
    with output.open("xb") as file:
        file.write(header + stream)
    if output.read_bytes()[24:] != stream:
        raise ValueError("Output verification failed")
    print(f"Direct-decode payload: {len(data)} -> {size} bytes; standalone/header round trip verified")


if __name__ == "__main__":
    main(Path(sys.argv[1]), Path(sys.argv[2]))
