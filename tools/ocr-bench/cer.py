#!/usr/bin/env python3
"""Character error rate of OCR output against ground truth. Whitespace is
ignored and both sides are NFKC-normalised (full-width punctuation -> ASCII).
usage: cer.py truth.txt hyp.txt  -> prints "cer errors refchars"."""
import sys, unicodedata


def norm(s):
    s = unicodedata.normalize("NFKC", s)
    return "".join(ch for ch in s if not ch.isspace())


def lev(a, b):
    prev = list(range(len(b) + 1))
    for i, ca in enumerate(a, 1):
        cur = [i] + [0] * len(b)
        for j, cb in enumerate(b, 1):
            cur[j] = min(prev[j] + 1, cur[j - 1] + 1, prev[j - 1] + (ca != cb))
        prev = cur
    return prev[-1]


def cer(ref, hyp):
    r, h = norm(ref), norm(hyp)
    e = lev(r, h)
    return e / max(1, len(r)), e, len(r)


if __name__ == "__main__":
    ref = open(sys.argv[1], encoding="utf-8").read()
    hyp = open(sys.argv[2], encoding="utf-8").read()
    c, e, n = cer(ref, hyp)
    print(f"{c:.4f} {e} {n}")
