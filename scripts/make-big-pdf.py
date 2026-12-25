#!/usr/bin/env python3
"""Writes a large test PDF: N pages, each with a title, some lines of searchable Latin text
(standard Helvetica) and an image of about `kb` KB, plus a bookmark tree (one bookmark every
`every` pages, each with `kids` children, some of them nested 4 levels deep) and a sticky note
every `annots` pages. Used to measure opening, viewing and editing big files.

Images are stored compressed (/FlateDecode, zlib level 1) like the images of a real file, so
saving the document copies them instead of compressing them again; `--images raw` writes the
uncompressed images of the 0.4 generator. Only the Python standard library (3.9+) is used;
the same options and --seed give the same file (with the same zlib version).

  make-big-pdf.py big-0.5.pdf --pages 5000 --kb 106 --every 1 --kids 3 --annots 10
    -> 5000 pages, 20 200 bookmarks, a note every 10 pages, 545.4 MB (520 MiB)
"""
import argparse, os, random, zlib

WORDS = ("account adjust annual answer balance budget calendar capital change chapter claim "
         "client contract cost credit customer data delivery design detail document draft "
         "editor effort estimate figure file forecast growth import index invoice issue item "
         "january ledger license margin market measure meeting method model network notice "
         "number office order output owner page payment period plan policy price process "
         "product profit project quality quarter range rate record report request result "
         "review revenue sample schedule section service share signature source standard "
         "status summary supply system table target term total update value version volume "
         "warranty window year").split()


def text_lines(rng, page, count):
    lines = []
    for k in range(count):
        n = rng.randint(9, 13)
        words = [rng.choice(WORDS) for _ in range(n)]
        if k == 0:
            words[0] = words[0].capitalize()
        if k == 1:  # a token unique to the page, for search tests ("ref-00042")
            words.insert(3, "ref-%05d" % (page + 1))
        lines.append(" ".join(words) + ".")
    return lines


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("out")
    ap.add_argument("--pages", type=int, default=5000)
    ap.add_argument("--kb", type=int, default=100, help="image bytes per page as stored, in KB (0 = none)")
    ap.add_argument("--images", choices=("flate", "raw"), default="flate",
                    help="flate: compressed like a real file (default); raw: uncompressed (0.4)")
    ap.add_argument("--lines", type=int, default=16, help="lines of text per page")
    ap.add_argument("--every", type=int, default=1, help="a top-level bookmark every N pages")
    ap.add_argument("--kids", type=int, default=3, help="children per top-level bookmark")
    ap.add_argument("--annots", type=int, default=0, help="a sticky note every N pages (0 = none)")
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--mixed", action="store_true",
                    help="mixed page sizes: every 7th page landscape, every 11th A4")
    a = ap.parse_args()
    out = open(a.out, "wb")
    out.write(b"%PDF-1.7\n%\xe2\xe3\xcf\xd3\n")
    offsets = {}

    def put(num, body):
        offsets[num] = out.tell()
        out.write(b"%d 0 obj\n" % num)
        out.write(body)
        out.write(b"\nendobj\n")

    def stream(num, dict_body, data):
        put(num, b"<< %s /Length %d >>\nstream\n" % (dict_body, len(data)) + data + b"\nendstream")

    # Image source: rows of grain (5 random bits) over a vertical gradient. zlib level 1 stores
    # it at about 0.7 of its raw size; the side is chosen so the stored image is about `kb` KB.
    grain = [bytes(min(255, base + (v & 31)) for v in range(256)) for base in range(40, 224, 3)]
    flate = a.images == "flate"
    rng = random.Random(a.seed)
    ratio = 1.0
    if flate and a.kb:
        sample = b"".join(rng.randbytes(600).translate(grain[(y * len(grain)) // 200]) for y in range(200))
        ratio = len(zlib.compress(sample, 1)) / len(sample)
    side = int((a.kb * 1024 / 3 / ratio) ** 0.5) if a.kb else 0

    n = a.pages
    # 1 catalog, 2 pages, 3 font, 4 outlines root; page i: 10+4i page, +1 content, +2 image, +3 annot
    first = 10
    for i in range(n):
        p = first + 4 * i
        annot = b""
        if a.annots and i % a.annots == 0:
            put(p + 3, b"<< /Type /Annot /Subtype /Text /Rect [72 700 90 718] /C [1 0.82 0.2] "
                       b"/T (Reviewer) /Contents (Note %d: check the figures on this page) >>" % (i + 1))
            annot = b" /Annots [%d 0 R]" % (p + 3)
        box = (b"792 612" if i % 7 == 6 else b"595 842" if i % 11 == 10 else b"612 792") \
            if a.mixed else b"612 792"
        xobj = b" /XObject << /Im1 %d 0 R >>" % (p + 2) if side else b""
        put(p, b"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 %s] /Contents %d 0 R "
               b"/Resources << /Font << /F1 3 0 R >>%s >>%s >>" % (box, p + 1, xobj, annot))
        lines = text_lines(rng, i, a.lines)
        above, below = (lines[:6], lines[6:]) if side else (lines, [])
        cs = [b"BT /F1 24 Tf 72 740 Td (Page %d) Tj ET" % (i + 1)]
        cs.append(b"BT /F1 10 Tf 13 TL 72 712 Td")
        cs += [b"(%s) Tj T*" % l.encode() for l in above]
        cs.append(b"ET")
        if below:
            cs.append(b"BT /F1 10 Tf 13 TL 72 184 Td")
            cs += [b"(%s) Tj T*" % l.encode() for l in below]
            cs.append(b"ET")
        if side:
            cs.append(b"q 400 0 0 400 106 200 cm /Im1 Do Q")
        data = b"\n".join(cs)
        if flate:
            stream(p + 1, b"/Filter /FlateDecode", zlib.compress(data, 6))
        else:
            stream(p + 1, b"", data)
        if side:
            # A tint per page through /Decode: the same grey grain turns into a coloured picture.
            r, g, b = rng.random(), rng.random(), rng.random()
            decode = b"/Decode [%.2f 1 %.2f 1 %.2f 1]" % (r * 0.5, g * 0.5, b * 0.5)
            rows = len(grain)
            img = b"".join(rng.randbytes(side * 3).translate(grain[(y * rows) // side]) for y in range(side))
            head = b"/Type /XObject /Subtype /Image /Width %d /Height %d /ColorSpace /DeviceRGB " \
                   b"/BitsPerComponent 8 %s" % (side, side, decode)
            if flate:
                stream(p + 2, head + b" /Filter /FlateDecode", zlib.compress(img, 1))
            else:
                stream(p + 2, head, rng.randbytes(side * side * 3))
    kids = b" ".join(b"%d 0 R" % (first + 4 * i) for i in range(n))
    put(2, b"<< /Type /Pages /Count %d /Kids [%s] >>" % (n, kids))
    put(3, b"<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica /Encoding /WinAnsiEncoding >>")

    # Bookmarks: build a tree of (title, page, children) then number the objects.
    nextnum = [first + 4 * n]
    tops = []
    for i in range(0, n, a.every):
        ch = []
        for k in range(a.kids):
            sub = []
            if k == 0 and i % (50 * a.every) == 0:  # some deep branches
                sub = [("Level 3", i, [("Level 4", i, [])])]
            ch.append(("Section %d.%d" % (i + 1, k + 1), i, sub))
        tops.append(("Chapter %d" % (i + 1), i, ch))

    def number(nodes):
        res = []
        for t, pg, ch in nodes:
            num = nextnum[0]
            nextnum[0] += 1
            res.append((num, t, pg, number(ch)))
        return res

    tree = number(tops)

    def write(nodes, parent):
        total = 0
        for idx, (num, t, pg, ch) in enumerate(nodes):
            sub = write(ch, num)
            d = b"<< /Title (%s) /Parent %d 0 R /Dest [%d 0 R /XYZ 0 792 0]" % (t.encode(), parent, first + 4 * pg)
            if idx > 0: d += b" /Prev %d 0 R" % nodes[idx - 1][0]
            if idx + 1 < len(nodes): d += b" /Next %d 0 R" % nodes[idx + 1][0]
            if ch: d += b" /First %d 0 R /Last %d 0 R /Count -%d" % (ch[0][0], ch[-1][0], len(ch))
            put(num, d + b" >>")
            total += 1 + sub
        return total

    total = write(tree, 4)
    if tree:
        put(4, b"<< /Type /Outlines /First %d 0 R /Last %d 0 R /Count %d >>" % (tree[0][0], tree[-1][0], len(tree)))
    else:
        put(4, b"<< /Type /Outlines /Count 0 >>")
    put(1, b"<< /Type /Catalog /Pages 2 0 R /Outlines 4 0 R /PageMode /UseOutlines >>")
    size = nextnum[0]
    xref = out.tell()
    out.write(b"xref\n0 %d\n" % size)
    out.write(b"0000000000 65535 f \n")
    for i in range(1, size):
        if i in offsets: out.write(b"%010d 00000 n \n" % offsets[i])
        else: out.write(b"0000000000 65535 f \n")
    out.write(b"trailer\n<< /Size %d /Root 1 0 R >>\nstartxref\n%d\n%%%%EOF\n" % (size, xref))
    out.close()
    sz = os.path.getsize(a.out)
    print("%s: %d pages, %d bookmarks, %s, %d bytes (%.1f MB)" % (
        a.out, n, total, "notes every %d pages" % a.annots if a.annots else "no notes", sz, sz / 1e6))


if __name__ == "__main__":
    main()
