#!/usr/bin/env python3
"""SAMPLELIB (from WEBSHRUB): rewrite <top>/SHA256SUMS to list every file in the release folder (README, licence and guide too)."""
import hashlib, os, sys
top = sys.argv[1]
out = []
for root, dirs, files in os.walk(top):
    dirs.sort()
    for f in sorted(files):
        full = os.path.join(root, f)
        rel = os.path.relpath(full, top)
        if rel == "SHA256SUMS" or os.path.islink(full):
            continue
        h = hashlib.sha256()
        with open(full, "rb") as fh:
            for b in iter(lambda: fh.read(1 << 20), b""):
                h.update(b)
        out.append(h.hexdigest() + "  " + rel)
open(os.path.join(top, "SHA256SUMS"), "w").write("\n".join(out) + "\n")
print("SHA256SUMS: %d files" % len(out))
