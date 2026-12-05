#!/usr/bin/env python3
# OutRun Online Arcade PC - extracts the player's own Xbox 360 OutRun Online
# Arcade package (STFS LIVE/PIRS/CON, title ID 58410968, XBLA base game) into a
# folder, for the Linux launcher. A Python port of the Windows setup's
# setup/StfsPackage.cs (same checks, same block addressing; licence:
# licenses/LICENSE-Extract-STFS.txt). Malformed names, paths that leave the
# folder, cycles and short reads fail closed; the package is only read.
#
# Usage: python3 extract_stfs.py <package> <output folder>
import os
import sys


class StfsError(Exception):
    pass


def be32(b, p):
    return (b[p] << 24) | (b[p + 1] << 16) | (b[p + 2] << 8) | b[p + 3]


def le24(b, p):
    return b[p] | (b[p + 1] << 8) | (b[p + 2] << 16)


RESERVED = {"CON", "PRN", "AUX", "NUL"} | {f"COM{i}" for i in range(1, 10)} | {f"LPT{i}" for i in range(1, 10)}
BAD_CHARS = set('<>:"/\\|?*')


def check_name(name):
    stem = name.split(".")[0].upper()
    if (not name.strip() or name in (".", "..") or name.endswith(".") or name.endswith(" ")
            or any(c in BAD_CHARS or ord(c) < 32 or ord(c) > 126 for c in name) or stem in RESERVED):
        raise StfsError("Unsafe package filename: " + name)


class Package:
    def __init__(self, path):
        self.f = open(path, "rb")
        self.size = os.fstat(self.f.fileno()).st_size
        h = self.read(0, 0xA000)
        if h[0:4] not in (b"LIVE", b"PIRS", b"CON "):
            raise StfsError("Select the original Xbox 360 package file, not a ZIP or an extracted XEX.")
        if be32(h, 0x360) != 0x58410968:
            raise StfsError("This package belongs to a different game. Select OutRun Online Arcade.")
        if be32(h, 0x344) != 0xD0000:
            raise StfsError("Select the OutRun Online Arcade base-game package (not DLC or a title update).")
        self.hash_base = (be32(h, 0x340) + 0xFFF) & ~0xFFF
        if self.hash_base < 0xA000 or self.hash_base >= self.size:
            raise StfsError("Invalid STFS header size.")
        self.shift = 0 if (h[0x37B] & 1) else 1
        table_count = h[0x37C] | (h[0x37D] << 8)
        block = le24(h, 0x37E)
        if table_count < 1 or table_count > 4096:
            raise StfsError("Invalid STFS file table.")
        self.entries = []
        visited = set()
        for t in range(table_count):
            if block in visited:
                raise StfsError("Cyclic STFS file table.")
            visited.add(block)
            table = self.read(self.address(block), 4096)
            for i in range(64):
                p = i * 64
                length = table[p + 0x28] & 63
                if length == 0:
                    continue
                if length > 40:
                    raise StfsError("Invalid STFS filename length.")
                name = table[p:p + length].decode("ascii", "replace")
                check_name(name)
                e = {
                    "index": t * 64 + i, "name": name,
                    "parent": (table[p + 0x32] << 8) | table[p + 0x33],
                    "block": le24(table, p + 0x2F), "blocks": le24(table, p + 0x29),
                    "size": be32(table, p + 0x34),
                    "dir": (table[p + 0x28] & 128) != 0, "consecutive": (table[p + 0x28] & 64) != 0,
                }
                if not e["dir"] and (e["size"] > self.size or e["size"] > e["blocks"] * 4096):
                    raise StfsError("Invalid size for " + name)
                self.entries.append(e)
            if t + 1 < table_count:
                block = self.next(block)
        by_index = {e["index"]: e for e in self.entries}
        names = set()
        self.total = 0
        for e in self.entries:
            parts = [e["name"]]
            parent = e["parent"]
            seen = set()
            while parent != 65535:
                d = by_index.get(parent)
                if parent in seen or d is None or not d["dir"]:
                    raise StfsError("Invalid STFS directory tree.")
                seen.add(parent)
                parts.insert(0, d["name"])
                parent = d["parent"]
                if len("/".join(parts)) > 180:
                    raise StfsError("Package path is too long.")
            rel = "/".join(parts)
            if rel.lower() in names:
                raise StfsError("Duplicate package path: " + rel)
            names.add(rel.lower())
            e["path"] = rel
            if not e["dir"]:
                self.total += e["size"]
        if not self.entries or self.total == 0 or self.total > self.size * 4:
            raise StfsError("The package contains no usable game data.")

    def read(self, offset, count):
        if offset < 0 or offset > self.size - count:
            raise StfsError("The package is incomplete or damaged (data lies outside the file).")
        self.f.seek(offset)
        b = self.f.read(count)
        if len(b) != count:
            raise StfsError("Package ended unexpectedly.")
        return b

    def address(self, block):
        if block < 0 or block >= 0xFFFFFE:
            raise StfsError("STFS block chain ended early.")
        backing = block + (((block + 0xAA) // 0xAA) << self.shift)
        if block >= 0xAA:
            backing += ((block + 0x70E4) // 0x70E4) << self.shift
        if block >= 0x70E4:
            backing += 1 << self.shift
        return self.hash_base + backing * 4096

    def next(self, block):
        h = 0
        if block >= 0xAA:
            h = (block // 0xAA) * (0xAB if self.shift == 0 else 0xAC) + ((block // 0x70E4 + 1) << self.shift)
            if block // 0x70E4 != 0:
                h += 1 << self.shift
        b = self.read(self.hash_base + h * 4096 + (block % 0xAA) * 24 + 21, 3)
        n = (b[0] << 16) | (b[1] << 8) | b[2]
        if n >= 0xFFFFFE:
            raise StfsError("STFS block chain ended early.")
        return n

    def extract(self, root):
        root = os.path.realpath(root)
        os.makedirs(root, exist_ok=True)
        done = 0
        last = -1
        for e in self.entries:
            path = os.path.realpath(os.path.join(root, e["path"]))
            if not path.startswith(root + os.sep):
                raise StfsError("Path leaves the install folder.")
            if e["dir"]:
                os.makedirs(path, exist_ok=True)
                continue
            os.makedirs(os.path.dirname(path), exist_ok=True)
            with open(path, "xb") as out:
                remaining = e["size"]
                block = e["block"]
                seen = set()
                while remaining > 0:
                    if block in seen:
                        raise StfsError("Cyclic STFS file chain: " + e["path"])
                    seen.add(block)
                    count = min(4096, remaining)
                    out.write(self.read(self.address(block), count))
                    remaining -= count
                    done += count
                    percent = done * 100 // self.total
                    if percent != last and percent % 10 == 0:
                        last = percent
                        print(f"{percent}%", file=sys.stderr, flush=True)
                    if remaining > 0:
                        block = block + 1 if e["consecutive"] else self.next(block)


def main(argv):
    if len(argv) != 3:
        print("usage: extract_stfs.py <package> <output folder>", file=sys.stderr)
        return 2
    try:
        pkg = Package(argv[1])
        pkg.extract(argv[2])
    except (StfsError, OSError) as e:
        print(f"error: {e}", file=sys.stderr)
        return 1
    print(f"{len([e for e in pkg.entries if not e['dir']])} files, {pkg.total} bytes", file=sys.stderr)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
