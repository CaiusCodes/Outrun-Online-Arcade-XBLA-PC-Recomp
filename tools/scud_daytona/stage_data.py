"""The stage files next to the models: collision, node visibility and the small tables.

Collision (COLI): OutRun 2 on the original Xbox has version 0105, OutRun 2006 and the XBLA game version 0200. The only
difference is where the shade at the four corners of every road quad is kept: 0105 stores four fractions inside the
quad record (80 bytes), 0200 drops them from the record (64 bytes) and adds a table of four bytes per quad at the end.
Checked on Palm Beach: all 5267 quads that did not change between the games come out byte for byte the same.

Node visibility (*_SIN, *_bin): the same format in both games. For every model object a table with one list of
node numbers per course section; each list ends with -1.
"""
import struct

QUAD_0105 = 80
QUAD_0200 = 64
NORMALS_PER_QUAD = 48


class StageDataError(Exception):
    pass


def with_size_word(data):
    """OutRun 2006 and the XBLA game put the size in front of the small stage files."""
    return struct.pack("<I", len(data)) + data


def convert_collision(data):
    if data[:8] != b"COLI0105":
        raise StageDataError("not a collision file of the original Xbox game")
    quad_count, edge_count = struct.unpack_from("<2I", data, 8)
    offsets = list(struct.unpack_from("<8I", data, 16))       # grid, cell lists, types, quads, normals, 3 tables
    ends = offsets[1:] + [len(data)]
    for i in range(8):
        if offsets[i] % 16 != 0 or offsets[i] < 64 or ends[i] < offsets[i] or ends[i] > len(data):
            raise StageDataError("collision section %d is outside the file" % i)
    if (ends[3] - offsets[3] < quad_count * QUAD_0105 or ends[4] - offsets[4] < quad_count * NORMALS_PER_QUAD or
            ends[2] - offsets[2] < quad_count or ends[6] - offsets[6] < quad_count * 2):
        raise StageDataError("collision sections are shorter than their quad count")

    quads = bytearray()
    shades = bytearray()
    for i in range(quad_count):
        at = offsets[3] + i * QUAD_0105
        quads += data[at:at + QUAD_0200]
        for shade in struct.unpack_from("<4f", data, at + QUAD_0200):
            if not 0.0 <= shade <= 1.0:
                raise StageDataError("collision quad %d has shade %g" % (i, shade))
            shades.append(int(shade * 255))
    out = bytearray(64)
    new_offsets = []
    for i in range(8):
        new_offsets.append(len(out))
        out += quads if i == 3 else data[offsets[i]:ends[i]]
        while len(out) % 32 != 0:
            out.append(0)
    new_offsets.append(len(out))
    out += shades
    while len(out) % 32 != 0:
        out.append(0)
    struct.pack_into("<8s11I12s", out, 0, b"COLI0200", quad_count, edge_count, *new_offsets, b"NEW COLL FMT")
    return bytes(out)


def check_collision(data):
    """follows the 0200 tables: returns (quad count, highest course section)"""
    if data[:8] != b"COLI0200":
        raise StageDataError("not a version 0200 collision file")
    quad_count = struct.unpack_from("<I", data, 8)[0]
    offsets = struct.unpack_from("<9I", data, 16)
    sizes = {3: quad_count * QUAD_0200, 4: quad_count * NORMALS_PER_QUAD, 2: quad_count, 5: quad_count,
             6: quad_count * 2, 8: quad_count * 4}
    for i in range(9):
        end = offsets[i + 1] if i < 8 else len(data)
        if offsets[i] % 16 != 0 or end > len(data) or end - offsets[i] < sizes.get(i, 0):
            raise StageDataError("collision section %d is too short" % i)
    # Every grid cell: low half = first entry in the cell list, high half = where its sub-cells begin.
    cell_words = (offsets[2] - offsets[1]) // 2
    for cell in struct.unpack_from("<%dH" % ((offsets[1] - offsets[0]) // 2), data, offsets[0]):
        if cell > cell_words:
            raise StageDataError("a collision grid cell points outside the cell lists")
    sections = struct.unpack_from("<%dH" % quad_count, data, offsets[6])
    return quad_count, max(sections)


def check_visibility(data, node_counts):
    """follows every list: returns the number of course sections. node_counts: nodes of each model object"""
    if len(data) < 16 or struct.unpack_from("<I", data, 0)[0] != len(data) - 4:
        raise StageDataError("visibility file size does not match its size word")
    body = data[4:]
    table_count = struct.unpack_from("<I", body, 8)[0] // 4 - 2
    if table_count != len(node_counts):
        raise StageDataError("visibility file has %d objects, the model %d" % (table_count, len(node_counts)))
    tables = list(struct.unpack_from("<%dI" % table_count, body, 8)) + [len(body)]
    section_count = -1
    for t in range(table_count):
        start, end = tables[t], tables[t + 1]
        if end > len(body) or start + 4 > end:
            raise StageDataError("visibility table %d is outside the file" % t)
        count = struct.unpack_from("<I", body, start)[0] // 4
        if start + count * 4 > end:
            raise StageDataError("visibility table %d is too long" % t)
        if section_count == -1:
            section_count = count
        if count != section_count:
            raise StageDataError("visibility tables have different lengths")
        for offset in struct.unpack_from("<%dI" % count, body, start):
            at = start + offset
            while True:
                if at + 2 > end:
                    raise StageDataError("a visibility list has no end")
                node = struct.unpack_from("<h", body, at)[0]
                at += 2
                if node == -1:
                    break
                if node < 0 or node >= node_counts[t]:
                    raise StageDataError("a visibility list names node %d of %d" % (node, node_counts[t]))
    return section_count
