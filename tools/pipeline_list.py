#!/usr/bin/env python3
"""The shipped pipeline list (native/native_pipelines.bin): build it from played lists, or check it.

The renderer lists every pipeline the game thread makes in the player's cache
(resources/cache/native_shaders/v<N>/pipelines2.bin) and, at start, makes the shipped list's and that
list's pipelines on background threads (warm_pipelines in src/native_gpu.cpp). A record is the
pipeline's state only: shader hashes (FNV-1a of the game's shader containers, so no game data) and
fixed-function state. Whenever the renderer changes what it records (PipeRecord, make_record), the
shipped list must be recorded again (December 2026: the November list had 162 of the 181 pipelines of a
first race and 247 of the 594 recorded over all stages and cars, so the first race made the rest itself).

  merge <out.bin> <in1.bin> [<in2.bin> ...]   records of all inputs, first-seen order, no duplicates
  check <shipped.bin> <played.bin>            how many of a played list's pipelines the shipped list has

Records are compared as warm_pipelines compares them: multisampled scene pipelines at one sample
count (4), alpha-to-coverage off at one sample. Recording: tools/testcopy/Run-Record.ps1 copied into a
test copy (the shipped list hidden, so the game thread makes and lists everything) with
tools/testcopy/record-pipelines.txt: routes covering all 15 stages and the 5 goals, every car the test save
has (10 of 15: the other 5 are locked there), menus, pause, tuning and a long title idle. Then:
  merge native/native_pipelines.bin <every run's pipelines2.bin>.
"""
import struct
import sys

MAGIC, VERSION, SIZE = 0x4C504450, 2, 176


def read(path):
    data = open(path, 'rb').read()
    if len(data) < 12:
        return []
    head = data[:12]
    magic, version, size = struct.unpack('<III', head)
    if magic != MAGIC or version != VERSION or size != SIZE:
        raise SystemExit(f'{path}: not a version {VERSION} pipeline list (magic {magic:08X}, version {version}, size {size})')
    out, i = [], 12
    while i + SIZE <= len(data):
        if data[i:i + 12] == head:  # (early test builds wrote a header before each record)
            i += 12
            continue
        out.append(data[i:i + SIZE])
        i += SIZE
    return out


def norm(r):
    r = bytearray(r)
    if r[17] and r[18] > 1:  # scene, samples
        r[18] = 4
    if r[18] <= 1:
        r[32] = 0  # alpha_to_mask
    return bytes(r)


def main():
    if len(sys.argv) >= 4 and sys.argv[1] == 'merge':
        seen, out = set(), []
        for path in sys.argv[3:]:
            recs = read(path)
            new = 0
            for r in recs:
                n = norm(r)
                if n not in seen:
                    seen.add(n)
                    out.append(r)
                    new += 1
            print(f'{path}: {len(recs)} records, {new} new')
        with open(sys.argv[2], 'wb') as f:
            f.write(struct.pack('<III', MAGIC, VERSION, SIZE))
            for r in out:
                f.write(r)
        print(f'{sys.argv[2]}: {len(out)} pipelines, {12 + SIZE * len(out)} bytes')
    elif len(sys.argv) == 4 and sys.argv[1] == 'check':
        shipped = {norm(r) for r in read(sys.argv[2])}
        played = {norm(r) for r in read(sys.argv[3])}
        have = len(played & shipped)
        print(f'{have} of {len(played)} played pipelines are in the shipped list ({len(shipped)} pipelines)')
        sys.exit(0 if have == len(played) else 1)
    else:
        print(__doc__)
        sys.exit(2)


if __name__ == '__main__':
    main()
