#!/usr/bin/env python3
"""Writes a large test PDF: N pages, each with a text line and an image of `kb` KB, plus a
bookmark tree (one bookmark per `every` pages, each with `kids` children, the first `deep` of
them nested 4 levels). Used to measure opening big files.

  make-big-pdf.py out.pdf --pages 5000 --kb 100 --every 1 --kids 3
"""
import argparse, os, random


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("out")
    ap.add_argument("--pages", type=int, default=5000)
    ap.add_argument("--kb", type=int, default=100, help="image bytes per page, in KB")
    ap.add_argument("--every", type=int, default=1, help="a top-level bookmark every N pages")
    ap.add_argument("--kids", type=int, default=3, help="children per top-level bookmark")
    ap.add_argument("--annots", type=int, default=0, help="a sticky note every N pages (0 = none)")
    a = ap.parse_args()
    rnd = random.Random(1)
    objs = {}  # num -> bytes (written in order)
    out = open(a.out, "wb")
    out.write(b"%PDF-1.7\n%\xe2\xe3\xcf\xd3\n")
    offsets = {}

    def put(num, body):
        offsets[num] = out.tell()
        out.write(b"%d 0 obj\n" % num)
        out.write(body)
        out.write(b"\nendobj\n")

    n = a.pages
    # 1 catalog, 2 pages, 3 font, 4 outlines root; page i: 10+4i page, +1 content, +2 image, +3 annot
    first = 10
    side = int((a.kb * 1024 / 3) ** 0.5)
    for i in range(n):
        p = first + 4 * i
        annot = b""
        if a.annots and i % a.annots == 0:
            put(p + 3, b"<< /Type /Annot /Subtype /Text /Rect [72 700 90 718] /Contents (Note %d) >>" % (i + 1))
            annot = b" /Annots [%d 0 R]" % (p + 3)
        put(p, b"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Contents %d 0 R "
               b"/Resources << /Font << /F1 3 0 R >> /XObject << /Im1 %d 0 R >> >>%s >>"
            % (p + 1, p + 2, annot))
        cs = b"BT /F1 24 Tf 72 740 Td (Page %d) Tj ET q 400 0 0 400 106 200 cm /Im1 Do Q" % (i + 1)
        put(p + 1, b"<< /Length %d >>\nstream\n%s\nendstream" % (len(cs), cs))
        img = os.urandom(side * side * 3)
        put(p + 2, b"<< /Type /XObject /Subtype /Image /Width %d /Height %d /ColorSpace /DeviceRGB "
                   b"/BitsPerComponent 8 /Length %d >>\nstream\n" % (side, side, len(img)) + img +
            b"\nendstream")
    kids = b" ".join(b"%d 0 R" % (first + 4 * i) for i in range(n))
    put(2, b"<< /Type /Pages /Count %d /Kids [%s] >>" % (n, kids))
    put(3, b"<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>")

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
    count = [0]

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
    print("%s: %d pages, %d bookmarks, %.1f MB" % (a.out, n, total, os.path.getsize(a.out) / 1e6))


if __name__ == "__main__":
    main()
