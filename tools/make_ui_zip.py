#!/usr/bin/env python3
"""Create the embedded UI zip with paths relative to the UI directory."""
import os
import sys
import zipfile

src, dst = sys.argv[1], sys.argv[2]
with zipfile.ZipFile(dst, "w", zipfile.ZIP_DEFLATED) as archive:
    for root, _dirs, files in os.walk(src):
        for name in sorted(files):
            if name in ("fonts-raw.css", "wavetables.bin"):
                continue
            full = os.path.join(root, name)
            rel = os.path.relpath(full, src).replace(os.sep, "/")
            archive.write(full, rel)
print(f"UI zip: {dst}")
