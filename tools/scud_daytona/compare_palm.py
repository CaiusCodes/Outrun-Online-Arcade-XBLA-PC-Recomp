"""compare_palm.py XBOX_PMT REFERENCE [--v13 PMT2SMT_DIR]

Checks the shared back end: reads a Coast 2 Coast Xbox model file (x10), writes it as v10 and compares it with the PC
file of the same stage; with --v13 it also runs pmt2smt and compares with an XBLA-format file. Input files are inflated.
Prints equal / total bytes per block kind. Known, harmless differences are counted separately:
  normal   vertex normals (the Xbox file stores them with 11:11:10 bits, so the exact floats are lost)
  garbage  uninitialised memory the original exporter left in padding, in unused primitive records and in the
           vertex format records
  v-clamp  material flag 0x100: the PC exporter marked these textures, the game then clamps V when every vertex of
           the part allows it (XBLA sub_8210ACC0); the Xbox file does not have the mark
"""
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from pmt10_writer import write_pmt10
from pmt_blocks import block_map
from sumo_model import FVF_NORMAL, read_container, u32


def vertex_blocks(data):
    """file offset of each vertex block -> (stride, has normal, byte count)"""
    result = {}
    system = 0x10
    video = system + u32(data, 8)
    for i in range(u32(data, system + 4)):
        record = struct.unpack_from("<15I", data, system + 24 + i * 60)
        for j in range(u32(data, system + record[5] + 36)):
            fmt = struct.unpack_from("<11I", data, system + record[12] + j * 44)
            for k in range(fmt[0]):
                vb = system + u32(data, system + record[2] + j * 16 + k * 4)
                result[video + u32(data, vb + 4)] = (fmt[9], (fmt[8] & FVF_NORMAL) != 0, fmt[7])
    return result


def index_blocks(data, in_video):
    result = {}
    system = 0x10
    base = system + (u32(data, 8) if in_video else 0)
    for i in range(u32(data, system + 4)):
        record = struct.unpack_from("<15I", data, system + 24 + i * 60)
        for j in range(u32(data, system + record[5] + 36)):
            ib = system + u32(data, system + record[1] + j * 4)
            result[base + u32(data, ib + 4)] = u32(data, system + record[12] + j * 44 + 24)
    return result


def used_primitives(data):
    """object -> set of primitive records that a draw part points at"""
    result = {}
    system = 0x10
    for i in range(u32(data, system + 4)):
        record = struct.unpack_from("<15I", data, system + 24 + i * 60)
        used = set()
        for j in range(u32(data, system + record[5] + 40)):
            first, count = struct.unpack_from("<2I", data, system + record[10] + j * 32 + 8)
            for k in range(first, first + count):
                used.add(k)
        result[i] = used
    return result


def compare(ours, reference, in_video):
    if len(ours) != len(reference):
        print("  size differs: %d / %d" % (len(ours), len(reference)))
    ours_map, reference_map = block_map(ours), block_map(reference)
    if ours_map != reference_map:
        print("  block layout differs")
        for a, b in zip(ours_map, reference_map):
            if a != b:
                print("   first difference: ours %s, reference %s" % (a, b))
                break
        return False
    print("  block layout identical (%d blocks)" % len(ours_map))
    vertices, indices = vertex_blocks(reference), index_blocks(reference, in_video)
    primitives = used_primitives(reference)
    xpr = 0x10 + 24 + u32(reference, 0) * 60 + 4 + u32(reference, 4) * 4
    totals = {}
    unexplained = []
    for kind, owner, at, size in ours_map:
        row = totals.setdefault(kind, [0, 0, 0, 0, 0])
        row[0] += size
        a, b = ours[at:at + size], reference[at:at + size]
        if a == b:
            row[1] += size
            continue
        for i in range(size):
            if a[i] == b[i]:
                row[1] += 1
                continue
            where = None
            if kind == "vertex-data":
                stride, has_normal, count = vertices[at]
                if i < count and has_normal and 12 <= i % stride < 24:
                    where = "normal"
                elif i >= count:
                    where = "garbage"
            elif kind == "index-data" and i >= indices[at]:
                where = "garbage"
            elif kind == "F-formats" and 4 <= i % 44 < 24:
                where = "garbage"
            elif kind == "texture-data" and not in_video:
                if i >= 128 + u32(reference, xpr + 12 + owner * 20 + 16):
                    where = "garbage"
            elif kind == "E-primitives" and i // 16 not in primitives[owner]:
                where = "garbage"
            elif kind == "G-materials" and i % 88 in (9, 29, 49, 69) and a[i] ^ b[i] == 1:
                where = "v-clamp"
            if where == "v-clamp":
                row[4] += 1
            elif where == "normal":
                row[2] += 1
            elif where == "garbage":
                row[3] += 1
            else:
                if len(unexplained) < 400:
                    unexplained.append((kind, owner, i // 4 * 4))
    worst = 0.0
    for at, (stride, has_normal, count) in vertices.items():
        if has_normal:
            order = ">" if in_video else "<"
            for i in range(at, at + count, stride):
                p, q = ours[i + 12:i + 24], reference[i + 12:i + 24]
                if p != q:
                    for x, y in zip(struct.unpack(order + "3f", p), struct.unpack(order + "3f", q)):
                        worst = max(worst, abs(x - y))
    print("  %-18s %10s %10s %8s %8s %8s %8s" % ("block", "bytes", "equal", "normal", "garbage", "v-clamp", "OPEN"))
    for kind in sorted(totals):
        size, equal, normal, garbage, clamp = totals[kind]
        print("  %-18s %10d %10d %8d %8d %8d %8d" % (kind, size, equal, normal, garbage, clamp,
                                                    size - equal - normal - garbage - clamp))
    print("  largest normal error %.5f (one 10-bit step is %.5f)" % (worst, 1 / 511.0))
    words = []
    for entry in unexplained:
        if entry not in words:
            words.append(entry)
    for kind, owner, i in words[:40]:
        print("   open: %s object %d +0x%x" % (kind, owner, i))
    return True


def main():
    arguments = sys.argv[1:]
    v13_dir = None
    if "--v13" in arguments:
        at = arguments.index("--v13")
        v13_dir = arguments[at + 1]
        del arguments[at:at + 2]
    with open(arguments[0], "rb") as f:
        source = f.read()
    with open(arguments[1], "rb") as f:
        reference = f.read()
    ours = write_pmt10(read_container(source))
    if v13_dir is not None:
        sys.path.insert(0, v13_dir)
        from pmt2smt import convert
        ours = convert(ours)
    compare(ours, reference, v13_dir is not None)


if __name__ == "__main__":
    main()
