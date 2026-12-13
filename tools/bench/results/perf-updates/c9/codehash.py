#!/usr/bin/env python3
#-------------------------------------------------------------------------------------------------------
# Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
# Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
#-------------------------------------------------------------------------------------------------------
"""sha256 over the sections of a Mach-O file that have file bytes, in file order.

Two links of the same objects have the same code hash and different file hashes:
the LC_UUID load command and the code signature in __LINKEDIT change at every
link. Usage: python3 codehash.py FILE..."""
import hashlib, subprocess, sys

def sections(path):
    out = subprocess.run(["otool", "-l", path], capture_output=True, text=True).stdout
    lines = out.split("\n"); res = []
    for i, l in enumerate(lines):
        if l.strip() != "Section":
            continue
        name = lines[i + 1].split()[-1]; seg = lines[i + 2].split()[-1]; size = int(lines[i + 4].split()[-1], 16)
        off = 0
        for j in range(i + 5, i + 10):
            if lines[j].strip().startswith("offset"):
                off = int(lines[j].split()[-1]); break
        if size and off:   # zero-fill sections have no file bytes (otool prints offset 0)
            res.append((off, size, seg, name))
    return sorted(res)

for path in sys.argv[1:]:
    data = open(path, "rb").read(); h = hashlib.sha256(); n = 0; secs = sections(path)
    for off, size, seg, name in secs:
        h.update(data[off:off + size]); n += size
    print("%-52s sections %2d  bytes %9d  code-sha256 %s  file-sha256 %s" % (path, len(secs), n, h.hexdigest()[:16], hashlib.sha256(data).hexdigest()[:16]))
