#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Make the bench stick image of gate G3 and print what a correct read of it must show.

  usb-g3-stick.py make <file>      writes a new 80 MiB raw image (refuses to overwrite): deterministic content (SHA-256 counter
                                   stream from the seed 0x57415241), 0x55AA at the end of block 0, block 2048 all 0x55
  usb-g3-stick.py expect <file>    prints b0=<sha256 of block 0>, b0crc=<crc32>, region=<sha256 of the first 64 MiB>,
                                   regioncrc=<crc32>, all=<sha256 of the whole file> (to show the run wrote nothing)
The same `expect` works on any image or on a copy of a real stick's first 64 MiB.
"""
import hashlib
import sys
import zlib

SIZE = 80 * 1024 * 1024
REGION = 64 * 1024 * 1024
SEED = bytes.fromhex("57415241")


def make(path):
    with open(path, "xb") as f:
        data = bytearray()
        for i in range(SIZE // 32):
            data += hashlib.sha256(SEED + i.to_bytes(8, "little")).digest()
        data[510:512] = b"\x55\xaa"
        data[2048 * 512:2049 * 512] = b"\x55" * 512
        f.write(data)


def expect(path):
    with open(path, "rb") as f:
        data = f.read()
    region = data[:REGION]
    print("b0=%s" % hashlib.sha256(data[:512]).hexdigest())
    print("b0crc=%08x" % zlib.crc32(data[:512]))
    print("region=%s" % hashlib.sha256(region).hexdigest())
    print("regioncrc=%08x" % zlib.crc32(region))
    print("all=%s" % hashlib.sha256(data).hexdigest())


if __name__ == "__main__":
    if len(sys.argv) != 3 or sys.argv[1] not in ("make", "expect"):
        sys.exit(__doc__)
    (make if sys.argv[1] == "make" else expect)(sys.argv[2])
