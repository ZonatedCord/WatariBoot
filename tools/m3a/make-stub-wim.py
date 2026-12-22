#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Write a tiny, valid, uncompressed WIM with one empty image (only our own content).

Layout from the public "Windows Imaging File Format" description: 208-byte header, one metadata resource (empty security
data, a root directory with no children), the lookup table, the UTF-16LE XML. No Microsoft data is read or copied.

Usage:  make-stub-wim.py <out.wim>      (refuses an existing output)
        make-stub-wim.py --selftest
"""
import hashlib
import struct
import sys
import uuid

HEADER_SIZE = 208
FLAG_METADATA = 0x02
BUILD = 26300          # build of the ISO the RAM image comes from


def reshdr(size, flags, offset, original):
    """RESHDR_DISK_SHORT: 7 bytes size + 1 byte flags, u64 offset, u64 original size."""
    return struct.pack("<QQQ", size | (flags << 56), offset, original)


def metadata():
    security = struct.pack("<II", 8, 0)                       # total length 8, no descriptors
    root_off = len(security)
    root_len = 104                                            # 102 fixed bytes, padded to 8
    sub_off = root_off + root_len + 8                         # children list: after the root list's terminator
    root = struct.pack("<QIiQQQQQQ20sIQHHH", root_len, 0x10, -1, sub_off, 0, 0, 0, 0, 0, b"\0" * 20, 0, 0, 0, 0, 0)
    root += b"\0" * (root_len - len(root))
    return security + root + b"\0" * 8 + b"\0" * 8


def xml():
    return ("<WIM><TOTALBYTES>0</TOTALBYTES><IMAGE INDEX=\"1\">"
            "<DIRCOUNT>0</DIRCOUNT><FILECOUNT>0</FILECOUNT><TOTALBYTES>0</TOTALBYTES><HARDLINKBYTES>0</HARDLINKBYTES>"
            "<WINDOWS><ARCH>12</ARCH><PRODUCTNAME>Microsoft® Windows® Operating System</PRODUCTNAME>"
            "<EDITIONID>Professional</EDITIONID><INSTALLATIONTYPE>Client</INSTALLATIONTYPE>"
            "<PRODUCTTYPE>WinNT</PRODUCTTYPE><PRODUCTSUITE>Terminal Server</PRODUCTSUITE>"
            "<LANGUAGES><LANGUAGE>it-IT</LANGUAGE><DEFAULT>it-IT</DEFAULT></LANGUAGES>"
            "<VERSION><MAJOR>10</MAJOR><MINOR>0</MINOR><BUILD>%d</BUILD><SPBUILD>0</SPBUILD><SPLEVEL>0</SPLEVEL></VERSION>"
            "<SYSTEMROOT>WINDOWS</SYSTEMROOT></WINDOWS>"
            "<NAME>Windows 11 Pro</NAME><DESCRIPTION>Windows 11 Pro</DESCRIPTION><FLAGS>Professional</FLAGS>"
            "<DISPLAYNAME>Windows 11 Pro</DISPLAYNAME><DISPLAYDESCRIPTION>Windows 11 Pro</DISPLAYDESCRIPTION>"
            "</IMAGE></WIM>" % BUILD)


def build():
    meta = metadata()
    meta_off = HEADER_SIZE
    table_off = meta_off + len(meta)
    table = reshdr(len(meta), FLAG_METADATA, meta_off, len(meta)) + struct.pack("<HI", 1, 1) + hashlib.sha1(meta).digest()
    xml_off = table_off + len(table)
    x = b"\xff\xfe" + xml().encode("utf-16-le")
    hdr = (b"MSWIM\0\0\0" + struct.pack("<IIII", HEADER_SIZE, 0x10d00, 0, 0)
           + uuid.uuid5(uuid.NAMESPACE_URL, "watari-boot/stub-wim").bytes + struct.pack("<HHI", 1, 1, 1)
           + reshdr(len(table), 0, table_off, len(table)) + reshdr(len(x), 0, xml_off, len(x))
           + reshdr(0, 0, 0, 0) + struct.pack("<I", 0) + reshdr(0, 0, 0, 0))
    hdr += b"\0" * (HEADER_SIZE - len(hdr))
    return hdr + meta + table + x


def _selftest():
    w = build()
    assert w[:8] == b"MSWIM\0\0\0" and len(build()) == len(w)
    tsize, toff, _ = struct.unpack_from("<QQQ", w, 48)
    assert tsize & (1 << 56) - 1 == 50
    msize, moff, _ = struct.unpack_from("<QQQ", w, toff)
    assert msize >> 56 == FLAG_METADATA
    msize &= (1 << 56) - 1
    assert hashlib.sha1(w[moff:moff + msize]).digest() == w[toff + 30:toff + 50]
    xsize, xoff, _ = struct.unpack_from("<QQQ", w, 72)
    assert w[xoff:xoff + xsize].decode("utf-16").endswith("</WIM>") and xoff + xsize == len(w)
    print("OK %d bytes" % len(w))


if __name__ == "__main__":
    if sys.argv[1:] == ["--selftest"]:
        _selftest()
    elif len(sys.argv) == 2:
        with open(sys.argv[1], "xb") as f:
            f.write(build())
    else:
        sys.exit(__doc__)
