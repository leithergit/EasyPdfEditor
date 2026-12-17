#!/usr/bin/env python3
"""Pack the EasyPdf Editor icon PNGs into easypdf.ico and easypdf.icns.

    python3 tools/make-icons/pack_icons.py [assets/icon]

Reads easypdf-<N>.png (written by make-icons) from the icon directory and
writes, next to them:
  easypdf.ico   PNG-compressed entries 16, 24, 32, 48, 64, 128, 256
  easypdf.icns  icp4 16, icp5 32, icp6 64, ic07 128, ic08 256, ic09 512,
                ic10 1024, ic11 32 (16@2x), ic12 64 (32@2x),
                ic13 256 (128@2x), ic14 512 (256@2x)
Both files are read back and checked before the script exits.
Python standard library only.
"""
import os
import struct
import sys

PNG_SIG = b"\x89PNG\r\n\x1a\n"
ICO_SIZES = [16, 24, 32, 48, 64, 128, 256]
ICNS_TYPES = [  # (OSType, pixel size of the PNG stored in it)
    (b"icp4", 16), (b"icp5", 32), (b"icp6", 64), (b"ic07", 128),
    (b"ic08", 256), (b"ic09", 512), (b"ic10", 1024), (b"ic11", 32),
    (b"ic12", 64), (b"ic13", 256), (b"ic14", 512),
]


def png_size(data):
    """(width, height) from a PNG's IHDR; raises if it is not a PNG."""
    if data[:8] != PNG_SIG or data[12:16] != b"IHDR":
        raise ValueError("not a PNG")
    return struct.unpack(">II", data[16:24])


def load(icon_dir, n):
    path = os.path.join(icon_dir, "easypdf-%d.png" % n)
    with open(path, "rb") as f:
        data = f.read()
    if png_size(data) != (n, n):
        raise ValueError("%s is %dx%d, expected %dx%d" % ((path,) + png_size(data) + (n, n)))
    return data


def build_ico(pngs):
    header = struct.pack("<HHH", 0, 1, len(pngs))
    offset = len(header) + 16 * len(pngs)
    entries, blobs = b"", b""
    for n, data in pngs:
        dim = 0 if n >= 256 else n  # 0 means 256 in an ICONDIRENTRY
        entries += struct.pack("<BBBBHHII", dim, dim, 0, 0, 1, 32, len(data), offset)
        blobs += data
        offset += len(data)
    return header + entries + blobs


def check_ico(blob):
    reserved, kind, count = struct.unpack_from("<HHH", blob, 0)
    assert reserved == 0 and kind == 1, "bad ICO header"
    found = []
    for i in range(count):
        w, h, _, _, planes, bpp, size, off = struct.unpack_from("<BBBBHHII", blob, 6 + 16 * i)
        w, h = w or 256, h or 256
        assert planes == 1 and bpp == 32, "bad ICO entry %d" % i
        assert off + size <= len(blob), "ICO entry %d out of range" % i
        assert png_size(blob[off:off + size]) == (w, h), "ICO entry %d size mismatch" % i
        found.append(w)
    return found


def build_icns(by_size):
    body = b""
    for ostype, n in ICNS_TYPES:
        data = by_size[n]
        body += ostype + struct.pack(">I", 8 + len(data)) + data
    return b"icns" + struct.pack(">I", 8 + len(body)) + body


def check_icns(blob):
    assert blob[:4] == b"icns", "bad ICNS magic"
    total = struct.unpack_from(">I", blob, 4)[0]
    assert total == len(blob), "ICNS length mismatch"
    pos, found = 8, []
    while pos < total:
        ostype = blob[pos:pos + 4]
        length = struct.unpack_from(">I", blob, pos + 4)[0]
        assert length >= 8 and pos + length <= total, "bad ICNS element at %d" % pos
        w, h = png_size(blob[pos + 8:pos + length])
        assert w == h, "non-square ICNS element"
        found.append((ostype, w))
        pos += length
    return found


def main():
    icon_dir = sys.argv[1] if len(sys.argv) > 1 else os.path.join(
        os.path.dirname(os.path.abspath(__file__)), "..", "..", "assets", "icon")
    sizes = sorted(set(ICO_SIZES) | {n for _, n in ICNS_TYPES})
    by_size = {n: load(icon_dir, n) for n in sizes}

    ico = build_ico([(n, by_size[n]) for n in ICO_SIZES])
    ico_path = os.path.join(icon_dir, "easypdf.ico")
    with open(ico_path, "wb") as f:
        f.write(ico)
    with open(ico_path, "rb") as f:
        got = check_ico(f.read())
    assert got == ICO_SIZES, got
    print("%s: %d bytes, entries %s" % (ico_path, len(ico), got))

    icns = build_icns(by_size)
    icns_path = os.path.join(icon_dir, "easypdf.icns")
    with open(icns_path, "wb") as f:
        f.write(icns)
    with open(icns_path, "rb") as f:
        got = check_icns(f.read())
    assert got == [(t, n) for t, n in ICNS_TYPES], got
    print("%s: %d bytes, elements %s" % (
        icns_path, len(icns), " ".join("%s=%d" % (t.decode(), n) for t, n in got)))


if __name__ == "__main__":
    main()
