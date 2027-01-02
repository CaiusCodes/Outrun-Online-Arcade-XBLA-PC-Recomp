"""Tests of the converter with made-up data (no game files needed).

    python -I test_scud_daytona.py
"""
import os
import random
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from check_smt13 import BadFile, check_smt13
from pmt10_writer import write_pmt10
from smt13_writer import texture_layout, write_smt13
from stage_data import StageDataError, check_collision, check_visibility, convert_collision
from sumo_model import ModelError, read_container
from swizzle import unswizzle_level
from v12_to_v10 import convert_stage_flags, convert_v12, quads_to_strip, strip_to_triangles, triangles_to_strip


def turned(triangle):
    start = triangle.index(min(triangle))
    return triangle[start:] + triangle[:start]


def same_triangles(a, b):
    return sorted(turned(t) for t in a) == sorted(turned(t) for t in b)


def test_strips():
    rng = random.Random(1)
    for run in range(300):
        triangles = []
        for i in range(rng.randrange(1, 30)):
            if triangles and rng.random() < 0.7:         # share an edge with the previous triangle
                a, b, c = triangles[-1]
                new = (c, b, max(a, b, c) + 1)
                shift = rng.randrange(3)
                triangles.append(new[shift:] + new[:shift])
            else:
                base = i * 40
                triangles.append((base, base + 2, base + 1))
        strip = triangles_to_strip([index for t in triangles for index in t])
        result = strip_to_triangles(strip)
        assert same_triangles(result, triangles)
        assert [turned(t) for t in result] == [turned(t) for t in triangles]       # drawing order kept
    quads = [0, 1, 2, 3, 10, 11, 12, 13]
    strip = quads_to_strip(quads)
    assert strip == [1, 1, 0, 2, 3, 3, 11, 11, 10, 12, 13]
    assert same_triangles(strip_to_triangles(strip), [(0, 1, 2), (0, 2, 3), (10, 11, 12), (10, 12, 13)])


def test_swizzle():
    for width, height in ((8, 8), (16, 4), (2, 8), (1, 4), (1, 1)):
        stored = bytearray(width * height * 4)
        for y in range(height):
            for x in range(width):
                address = 0
                bit = 0
                for i in range(5):                        # written the slow way: interleave the bits
                    if (1 << i) < width:
                        address |= ((x >> i) & 1) << bit
                        bit += 1
                    if (1 << i) < height:
                        address |= ((y >> i) & 1) << bit
                        bit += 1
                struct.pack_into("<HH", stored, address * 4, x, y)
        plain = unswizzle_level(bytes(stored), 0, width, height)
        for y in range(height):
            for x in range(width):
                assert struct.unpack_from("<HH", plain, (y * width + x) * 4) == (x, y)


def test_stage_flags():
    assert convert_stage_flags(0x489000, False) == 0x122400
    assert convert_stage_flags(0x10C89000, False) == 0x10322400
    assert convert_stage_flags(0x9B002, False) == 0x26C02
    assert convert_stage_flags(0x489000, True) == 0x122500
    assert convert_stage_flags(0x492000, True) == 0x124800         # mirrored: no automatic clamp
    assert convert_stage_flags(0x4AD000, False) == 0x126C00        # clamp to edge (5) becomes clamp (3)
    try:
        convert_stage_flags(0x489400, False)
        assert False
    except ModelError:
        pass


def test_texture_layout():
    # 32x16 with one level starts at 0; with mips the small levels share a block
    assert texture_layout(32, 16, 1, 8, 4) == ([(0, 32, 0, 0)], 8192, 0)
    levels, size, mips_at = texture_layout(64, 64, 7, 8, 4)
    assert levels[0] == (0, 32, 0, 0) and levels[1][0] == 8192 and mips_at == 8192
    assert levels[2] == (16384, 32, 4, 0) and levels[3] == (16384, 32, 2, 0) and size == 24576


def make_v12():
    """one object with a quad list, a triangle list and a strip, one DXT1 and one swizzled texture"""
    vertices = b""
    for i in range(12):
        vertices += struct.pack("<3fI2f", i % 4, i // 4, 0.5, 0x7FE00000 >> 1, i / 12, 0.25)
    indices = struct.pack("<4H", 0, 1, 5, 4) + struct.pack("<6H", 0, 1, 5, 5, 6, 0) + struct.pack("<4H", 0, 1, 2, 3)
    textures = [(0x0033 << 20 | 1 << 16 | 0x0C << 8 | 0x2A, struct.pack("<HHI", 0, 1, 0xFFFFFFFF) * 4),
                (0x0022 << 20 | 1 << 16 | 0x06 << 8 | 0x2A, bytes(range(64)))]
    video = b""
    records = b""
    for format_word, data in textures:
        records += struct.pack("<5I", 0x40001, len(video), 0, format_word, 0)
        video += data + bytes(-len(data) % 128)
    vertex_at = len(video)
    video += vertices

    header_at = 24 + 60 + 4 + 8 + 12 + 40
    nodes = struct.pack("<I4f9i", 1, 1.5, 1, 0.5, 2, 0, 0, -1, 1, -1, 0, -1, -1, -1)
    nodes += struct.pack("<I4f9i", 2, 1.5, 1, 0.5, 2, 0, 0, 0, -1, -1, 1, -1, -1, -1)
    matrix = struct.pack("<16f", 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1)
    lists = struct.pack("<4I", 0, 1, 1, 1)
    groups = struct.pack("<IiiII", 0, 0, -1, 2, 0) + struct.pack("<IiiII", 0, -1, 2, 0, 1)
    parts = struct.pack("<12I", 0, 0, 0, 1, 4, 1, 1, 1, 8, 0, 2, 1)
    primitives = struct.pack("<12I", 8, 0, 1, 2, 5, 4, 2, 1, 6, 10, 2, 1)
    unused = struct.pack("<5I", 0, 0, 0, 0, 0xFFFFFFFF)
    materials = struct.pack("<2I", 0, 0x5401) + struct.pack("<IIfII", 0x489000, 0, -2.5, 0, 0) + unused * 3
    materials += struct.pack("<2I", 0, 0x5401) + struct.pack("<IIfII", 0x89000, 0, 0, 0, 1) + unused * 3
    formats = struct.pack("<11I", 1, 0, 0, 0, 0, 0, len(indices), len(vertices), 0x112, 24, 0)
    colours = bytes(68)
    at = header_at + 48
    offsets = []
    blocks = b""
    for block in (nodes, matrix, lists, groups, parts, primitives, formats, materials, colours):
        offsets.append(at + len(blocks))
        blocks += block
    runtime = at + len(blocks)
    blocks += bytes(1 * 2 * 20)
    vertex_table = at + len(blocks)
    blocks += struct.pack("<4I", *[vertex_table + 16 + i * 12 for i in range(4)])
    blocks += struct.pack("<3I", 0, vertex_at, 0) + bytes(36)
    index_table = at + len(blocks)
    blocks += struct.pack("<I", index_table + 4) + struct.pack("<3I", 0, index_table + 16, 0) + indices
    # offsets: nodes, matrices, lists, groups, parts, primitives, formats, materials, colours
    record = [0, index_table, vertex_table, runtime, offsets[1], header_at, header_at, offsets[0], offsets[2],
              offsets[3], offsets[4], offsets[5], offsets[6], offsets[7], offsets[8]]
    header = [0x30] + [offset - header_at for offset in offsets[1:]] + [1, 2, 1]
    system = struct.pack("<6I", 0, 1, 2, 0, 0, 0) + struct.pack("<15I", *record) + bytes(12)
    system += b"XPR0" + bytes(8) + records + struct.pack("<12I", *header) + blocks
    return struct.pack("<4I", 1, 2, len(system), len(video)) + system + video


def test_model():
    source = read_container(make_v12())
    assert source.version == 12 and len(source.models[0].matrices) == 64
    converted = convert_v12(source)
    model = converted.models[0]
    assert [p.type for p in model.primitives] == [6, 6, 6]
    assert struct.unpack_from("<5H", model.formats[0].indices) == (1, 1, 0, 5, 4)
    assert model.primitives[0].extra == 1                                   # 4 vertices / 3
    assert abs(model.parts[0].sphere[3] - 0.5 * 2 ** 0.5) < 1e-6
    first = struct.unpack_from("<22I", model.materials, 0)
    assert first[2] == 0x122500 and first[4] == 0xFFFFFFFE and first[7] == 0x22400
    assert struct.unpack_from("<2I", model.materials, 88 + 8) == (0x22400, 0)
    data = write_smt13(write_pmt10(converted))
    result = check_smt13(data)
    assert result["parts"] == 3 and result["nodes"] == 2 and result["textures"] == 2
    again = read_container(write_pmt10(converted))
    assert again.version == 10 and again.models[0].materials == model.materials

    # A damaged file must be refused or stay harmless, never raise anything but BadFile.
    rng = random.Random(2)
    refused = 0
    for run in range(1500):
        broken = bytearray(data)
        at = rng.randrange(16, 16 + struct.unpack_from("<I", data, 8)[0])
        broken[at] ^= 1 << rng.randrange(8)
        try:
            check_smt13(bytes(broken))
        except BadFile:
            refused += 1
    assert refused > 300
    for size in (0, 15, 40, len(data) // 2, len(data) - 1):
        try:
            check_smt13(data[:size])
            assert False
        except BadFile:
            pass


def test_collision():
    quads = b""
    for i in range(3):
        quads += struct.pack("<15fI4f", *([i] * 15), i, 1.0, 0.5489, 0.0, 0.999999)
    blocks = [bytes(64), bytes(32), bytes(32), quads + bytes(16), bytes(160), bytes(32), struct.pack("<3H", 0, 1, 7) + bytes(26),
              bytes(32)]
    offsets = []
    body = b""
    for block in blocks:
        offsets.append(64 + len(body))
        body += block
    source = struct.pack("<8s10I16s", b"COLI0105", 3, 0, *offsets, b"") + body
    result = convert_collision(source)
    assert check_collision(result) == (3, 7)
    shades = struct.unpack_from("<I", result, 48)[0]
    assert result[shades:shades + 4] == bytes([255, 139, 0, 254])
    quads_at = struct.unpack_from("<I", result, 28)[0]
    assert result[quads_at + 64:quads_at + 128] == quads[80:144]
    try:
        convert_collision(source[:300])
        assert False
    except StageDataError:
        pass


def test_visibility():
    lists = struct.pack("<2I", 8, 12) + struct.pack("<4h", 0, -1, 1, -1)
    body = struct.pack("<3I", 0, 0, 12) + lists
    data = struct.pack("<I", len(body)) + body
    assert check_visibility(data, [2]) == 2
    for bad in ([1], [2, 2]):
        try:
            check_visibility(data, bad)
            assert False
        except StageDataError:
            pass


def main():
    for name, test in sorted(globals().items()):
        if name.startswith("test_"):
            test()
            print("ok", name)


if __name__ == "__main__":
    main()
