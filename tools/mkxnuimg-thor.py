#!/usr/bin/env python3
"""
thor (Xiaomi 12S Ultra): pack the Silicium UEFI built with the phone's own drivers (thorPkg, HakiOS boot manager) and
an optional "XNUP" payload into an Android boot image (header v4) for `fastboot boot`. Nothing is flashed.

  kernel = ThorXnuShim + SILICIUM_UEFI.fd + [payload]      (uncompressed; text_offset 0, flags 0xA, as ABL accepted)

The shim copies the FD to 0xAA000000 and the payload to 0xB4000000 (the top of ABL's "Kernel" region; 0xF0000000,
the address on redwood, is TrustZone's here), and resets the phone instead if a copy would overlap the image.

usage (in WSL): mkxnuimg-thor.py [-p payload.bin] [-o out.img]
"""
import argparse, gzip, os, struct, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
MU = os.environ.get('MU', os.path.expanduser('~/hk/Mu-Silicium'))
SHIM_SRC = os.environ.get('THOR_SHIM', '/mnt/e/IOS/thor-uefi-full/ThorXnuShim.S')
FD_BASE, FD_SIZE = 0xAA000000, 0x300000
PAYLOAD_BASE, PAYLOAD_MAX = 0xB4000000, 0x04000000

ap = argparse.ArgumentParser()
ap.add_argument('-p', '--payload')
ap.add_argument('-o', '--output', default=os.path.join(HERE, 'xnu-thor.img'))
ap.add_argument('--mode', default='RELEASE')
args = ap.parse_args()

fd = open(os.path.join(MU, f'Build/thorPkg/{args.mode}_CLANGPDB/FV/SILICIUM_UEFI.fd'), 'rb').read()
assert len(fd) == FD_SIZE and fd[40:44] == b'_FVH', 'not the thor FD'

with tempfile.TemporaryDirectory() as t:
    obj, binf = os.path.join(t, 'shim.o'), os.path.join(t, 'shim.bin')
    subprocess.check_call(['clang', '--target=aarch64-linux-gnu', '-c', SHIM_SRC, '-o', obj,
                           f'-DFD_BASE={FD_BASE:#x}', f'-DFD_SIZE={FD_SIZE:#x}', f'-DPAYLOAD_BASE={PAYLOAD_BASE:#x}'])
    subprocess.check_call(['llvm-objcopy', '-O', 'binary', obj, binf])
    shim = open(binf, 'rb').read()
assert shim[56:60] == b'ARM\x64' and len(shim) % 16 == 0 and len(shim) <= 4096, 'bad shim'

blob = bytearray(shim + fd)
if args.payload:
    data = open(args.payload, 'rb').read()
    assert data[:4] == b'XNUP', 'not a payload'
    size = struct.unpack_from('<I', data, 4)[0]
    assert size + 8 <= len(data) and size + 8 + 15 <= PAYLOAD_MAX - 0x100000, 'bad or oversized payload'
    blob += data
    blob += b'\0' * (-len(blob) % 16)
    print(f'payload: {len(data)} bytes')
struct.pack_into('<Q', blob, 16, len(blob))
assert struct.unpack_from('<QQQ', blob, 8) == (0, len(blob), 0xA)

name = b'TRAILER!!!\0'
fields = [0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, len(name), 0]
cpio = b'070701' + b''.join(f'{v:08x}'.encode() for v in fields) + name
cpio += b'\0' * (-len(cpio) % 4)
with tempfile.TemporaryDirectory() as t:
    k, r = os.path.join(t, 'kernel'), os.path.join(t, 'ramdisk')
    open(k, 'wb').write(blob)
    open(r, 'wb').write(gzip.compress(cpio, mtime=0))
    subprocess.check_call([sys.executable, os.path.join(MU, 'Resources/Scripts/mkbootimg.py'), '--header_version', '4',
                           '--kernel', k, '--ramdisk', r, '-o', args.output])
img = open(args.output, 'rb').read()
assert img[:8] == b'ANDROID!' and struct.unpack_from('<I', img, 40)[0] == 4
assert img[4096:4096 + len(blob)] == bytes(blob)
assert len(img) < 768 * 1024 * 1024
print(f'{args.output}: {len(img)} bytes (shim {len(shim)}, kernel {len(blob)})')
