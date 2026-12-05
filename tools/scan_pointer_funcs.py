#!/usr/bin/env python3
"""Find functions reachable only through data pointers (vtables, callbacks).
usage: scan_pointer_funcs.py <basefile.exe | section dump folder> <generated_dir> > candidates.txt"""
# Adapted from darkuni/outrun-arcade-recomp tools/scan_pointer_funcs.py (MIT licence):
#   Copyright (c) 2026 darkuni
#   Permission is hereby granted, free of charge, to any person obtaining a copy
#   of this software and associated documentation files (the "Software"), to deal
#   in the Software without restriction, including without limitation the rights
#   to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
#   copies of the Software, and to permit persons to whom the Software is
#   furnished to do so, subject to the following conditions:
#   The above copyright notice and this permission notice shall be included in all
#   copies or substantial portions of the Software.
#   THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
#   IMPLIED. See packaging/licenses/LICENSE-darkuni-outrun-arcade-recomp.txt.
# Change for this project: the image can also be the section dump written by
# tools/menu_image_probe.cpp (a folder with sections.tsv), so no XEX unpacker
# or Python cryptography package is needed.
import struct, sys, glob, re
B = 0x82000000

def load_image(path):
    """Return (image bytes based at 0x82000000, [(name, va, size, executable)])."""
    import os
    if os.path.isdir(path):
        rows = [l.rstrip(chr(10)).split(chr(9)) for l in open(os.path.join(path, 'sections.tsv'))][1:]
        secs = [(r[0], int(r[1], 16), int(r[2], 16), r[3] == '1', r[4]) for r in rows if r and r[0]]
        img = bytearray(max(va + sz for _, va, sz, _, _ in secs) - B)
        for _, va, sz, _, fn in secs:
            data = open(os.path.join(path, fn), 'rb').read()
            img[va - B:va - B + len(data)] = data
        return bytes(img), [(n, va, sz, x) for n, va, sz, x, _ in secs]
    b = open(path, 'rb').read()
    e = struct.unpack('<I', b[0x3c:0x40])[0]; ns = struct.unpack('<H', b[e+6:e+8])[0]; oh = struct.unpack('<H', b[e+20:e+22])[0]
    secs = []
    for i in range(ns):
        s = b[e+24+oh+i*40:e+24+oh+i*40+40]; name = s[:8].rstrip(b'\0').decode(); vs, va = struct.unpack('<II', s[8:16])
        secs.append((name, B+va, vs, bool(struct.unpack('<I', s[36:40])[0] & 0x20)))
    return b, secs

b, secs = load_image(sys.argv[1])
def w(a): return struct.unpack('>I', b[a-B:a-B+4])[0]
text = [(a, a+sz) for n, a, sz, x in secs if x]
data = [(a, sz) for n, a, sz, x in secs if n in ('.rdata', '.data')]
funcs, labels = set(), set()
for f in glob.glob(sys.argv[2] + '/*.cpp'):
    t = open(f).read()
    funcs |= {int(x, 16) for x in re.findall(r'^DEFINE_REX_FUNC\(sub_([0-9A-F]+)\)', t, re.M)}
    labels |= {int(x, 16) for x in re.findall(r'^loc_([0-9A-F]+):', t, re.M)}
    # Registered addresses include import thunks (__imp__*), which are not sub_ functions.
    funcs |= {int(x, 16) for x in re.findall(r'^	\{ 0x([0-9A-F]+), ', t, re.M)}
in_text = lambda v: any(lo <= v < hi for lo, hi in text)
cands = {}
for lo, sz in data:
    for a in range(lo, min(lo+sz, B+len(b))-3, 4):
        v = w(a)
        if v % 4 == 0 and in_text(v) and v not in funcs:
            cands.setdefault(v, 0); cands[v] += 1
out = []
for v in sorted(cands):
    prev, first = w(v-4), w(v)
    ends = prev in (0x4E800020, 0x4E800420, 0) or ((prev >> 26) == 18 and (prev & 1) == 0)
    if not ends or v in labels or first == 0: continue
    # needs a terminator within 512 instructions
    if any(w(v+4*i) in (0x4E800020, 0x4E800420) or ((w(v+4*i) >> 26) == 18 and (w(v+4*i) & 1) == 0) for i in range(512)):
        out.append(v)
print('# %d pointer targets outside known functions, %d plausible starts' % (len(cands), len(out)), file=sys.stderr)
for v in out: print('0x%08X' % v)
