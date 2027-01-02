"""Structure check for XBLA model files (v13, *_smt, inflated).

    python -I check_smt13.py FILE [FILE ...]

Follows every pointer, count and index the game follows when it loads and draws the file, and reports the first
place that leaves its block. A file that fails here must not be given to the game: it would read outside the file.
This check shares no code with the converter on purpose.
"""
import struct
import sys
import zlib

STRIP = 6
VERTEX_SIZES = {0x012: 24, 0x052: 28, 0x112: 32, 0x152: 36, 0x212: 40, 0x252: 44, 0x312: 48}
WATER_SIZE = 52


class BadFile(Exception):
    pass


def need(condition, text):
    if not condition:
        raise BadFile(text)


class Checker:
    def __init__(self, data):
        need(len(data) >= 40, "file too short")
        self.object_count, self.texture_count, self.system_size, self.video_size = struct.unpack_from("<4I", data, 0)
        need(16 + self.system_size + self.video_size == len(data), "file size does not match its header")
        self.system = data[16:16 + self.system_size]
        self.video = data[16 + self.system_size:]
        self.used_system = []        # (start, end, name): blocks must not overlap
        self.used_video = []
        self.statistics = {"objects": self.object_count, "textures": self.texture_count, "nodes": 0, "parts": 0,
                           "triangles": 0, "vertices": 0}

    def words(self, at, count, what):
        need(at % 4 == 0, "%s is not on a 4-byte boundary (0x%x)" % (what, at))
        need(at >= 24 and at + count * 4 <= self.system_size, "%s is outside the system part" % what)
        return struct.unpack_from("<%dI" % count, self.system, at)

    def claim(self, blocks, start, size, limit, what):
        need(start + size <= limit, "%s runs past the end of its part" % what)
        if size > 0:
            blocks.append((start, start + size, what))

    def check_no_overlap(self, blocks):
        blocks.sort()
        for i in range(1, len(blocks)):
            need(blocks[i][0] >= blocks[i - 1][1], "%s overlaps %s" % (blocks[i][2], blocks[i - 1][2]))

    def check(self):
        need(self.object_count >= 1 and self.object_count <= 1024, "object count %d" % self.object_count)
        need(self.texture_count <= 4096, "texture count %d" % self.texture_count)
        need(struct.unpack_from("<2I", self.system, 4) == (self.object_count, self.texture_count),
             "the counts in the system part differ from the file header")
        self.check_textures()
        for i in range(self.object_count):
            self.check_object(i)
        self.check_no_overlap(self.used_system)
        self.check_no_overlap(self.used_video)
        return self.statistics

    # ---- textures
    def check_textures(self):
        pointers_at = 24 + self.object_count * 60 + 4
        table = pointers_at + self.texture_count * 4
        need(self.system[table:table + 4] == b"XPR0", "texture table not found")
        self.claim(self.used_system, 0, table + 12 + self.texture_count * 20, self.system_size, "file tables")
        for i in range(self.texture_count):
            what = "texture %d" % i
            common, at, lock, format_word, size = self.words(table + 12 + i * 20, 5, what)
            need(common == 0x00040001, what + " has a wrong type")
            header_at = self.words(pointers_at + i * 4, 1, what)[0]
            need(header_at + 52 <= self.system_size and header_at % 4 == 0, what + " header is outside the file")
            self.claim(self.used_system, header_at, 52, self.system_size, what + " header")
            need(at % 4096 == 0, what + " data is not on a 4096-byte boundary")
            header = struct.unpack_from(">13I", self.system, header_at)
            need(header[0] == 3, what + " header is not a texture header")
            self.claim(self.used_video, at, self.texture_bytes(header, format_word, what), self.video_size, what)

    def texture_bytes(self, header, format_word, what):
        """size of the tiled texture, from the Xbox 360 texture words themselves"""
        size_word, address_word = header[9], header[12]
        width = (size_word & 0x1FFF) + 1
        height = ((size_word >> 13) & 0x1FFF) + 1
        cube = (address_word >> 9) & 3 == 3
        mips = ((header[11] >> 6) & 15) + 1
        need(width == 1 << ((format_word >> 20) & 15) and height == 1 << ((format_word >> 24) & 15),
             what + " size differs between its two records")
        need(mips == max(1, (format_word >> 16) & 15), what + " mip count differs between its two records")
        gpu_format = header[8] & 0x3F
        need(gpu_format in (6, 18, 19, 20), "%s has GPU format %d" % (what, gpu_format))
        block = 1 if gpu_format == 6 else 4
        block_size = {6: 4, 18: 8, 19: 16, 20: 16}[gpu_format]
        need(((header[7] >> 22) & 0x1FF) * 32 >= width, what + " row length is smaller than the picture")
        total = 0
        packed = None
        for level in range(mips):
            w = max(1, width >> level)
            h = max(1, height >> level)
            if min(w, h) <= 16:
                if packed is not None:
                    continue             # the small levels share one block
                packed = level
            across = (max(1, (w + block - 1) // block) + 31) // 32 * 32
            down = (max(1, (h + block - 1) // block) + 31) // 32 * 32
            total += (across * down * block_size + 4095) // 4096 * 4096
        return total * (6 if cube else 1)

    # ---- models
    def table(self, at, count, size, what):
        need(at % 4 == 0, what + " is not on a 4-byte boundary")
        self.claim(self.used_system, at, count * size, self.system_size, what)
        need(count == 0 or at >= 24, what + " is outside the system part")

    def check_object(self, number):
        name = "object %d " % number
        record = self.words(24 + number * 60, 15, name + "record")
        header = self.words(record[5], 13, name + "header")
        self.claim(self.used_system, record[5], 52, self.system_size, name + "header")
        need(record[6] == record[5], name + "has two headers")
        format_count, part_count, material_count, colour_count = header[9:13]
        need(0 < format_count <= 64 and 0 < material_count <= 4096 and 0 < colour_count <= 4096,
             name + "has unreasonable counts")
        need(header[:9] == (record[7], record[4]) + record[8:15], name + "record and header differ")

        node_count, list_count, matrix_count = self.check_nodes(record[7], name)
        self.table(record[7], node_count, 56, name + "nodes")
        self.table(record[8], list_count, 8, name + "draw lists")
        if matrix_count > 0:
            need(record[4] % 16 == 0, name + "matrices are not on a 16-byte boundary")
            self.table(record[4], matrix_count, 64, name + "matrices")
        group_count = 0
        for i in range(list_count):
            first, count = struct.unpack_from("<iI", self.system, record[8] + i * 8)
            if first < 0:
                need(count == 0, name + "draw list %d has no first group" % i)
                continue
            need(count > 0, name + "draw list %d is empty" % i)
            group_count = max(group_count, first + count)
        self.table(record[9], group_count, 20, name + "draw groups")
        self.table(record[10], part_count, 32, name + "draw parts")
        self.table(record[13], material_count, 88, name + "materials")
        self.table(record[14], colour_count, 72, name + "colours")
        self.table(record[12], format_count, 44, name + "vertex formats")
        self.table(record[3], format_count * material_count, 24, name + "runtime table")
        self.table(record[2], format_count, 16, name + "vertex buffer table")
        self.table(record[1], format_count, 4, name + "index buffer table")

        formats = []
        for i in range(format_count):
            formats.append(self.check_format(record, i, name + "format %d " % i))
        self.check_materials(record[13], material_count, colour_count, name)
        self.check_parts(record, group_count, part_count, material_count, formats, name)

    def check_nodes(self, at, name):
        pending = [0]
        seen = set()
        lists = 0
        matrices = 0
        while pending:
            index = pending.pop()
            need(index not in seen, name + "node %d is linked twice" % index)
            seen.add(index)
            node = struct.unpack("<I4f9i", struct.pack("<14I", *self.words(at + index * 56, 14, name + "node")))
            need(node[4] >= 0.0, name + "node %d has a negative radius" % index)
            need(all(abs(value) < 1e7 for value in node[1:5]), name + "node %d has a wild sphere" % index)
            need(min(node[11:14]) >= -1, name + "node %d has a wrong detail level" % index)
            need(node[10] >= 0, name + "node %d has no draw list" % index)
            lists = max(lists, max(node[10:14]) + 1)  # (the node's own list, and its detail levels')
            matrices = max(matrices, node[7] + 1)
            for link in (node[8], node[9]):
                if link != -1:
                    need(link >= 0, name + "node %d has a wrong link" % index)
                    pending.append(link)
        need(max(seen) + 1 == len(seen), name + "nodes are not all linked")
        self.statistics["nodes"] += len(seen)
        return len(seen), lists, matrices

    def check_format(self, record, number, name):
        words = self.words(record[12] + number * 44, 11, name)
        streams, index_bytes, vertex_bytes, fvf, stride, kind = words[0], words[6], words[7], words[8], words[9], words[10]
        need(1 <= streams <= 4, name + "has %d vertex streams" % streams)
        need(kind in (0, 2, 3), name + "has kind %d" % kind)
        expected = WATER_SIZE if kind == 3 else VERTEX_SIZES.get(fvf, 0)
        need(stride == expected and (kind != 3 or fvf == 0), name + "vertex size %d does not fit 0x%x" % (stride, fvf))
        need(index_bytes % 2 == 0, name + "has an odd index size")
        need(vertex_bytes % stride == 0 and vertex_bytes > 0, name + "vertex data is not whole vertices")
        need(vertex_bytes // stride <= 0x10000 * 64, name + "has too many vertices")
        index_record = self.words(record[1] + number * 4, 1, name)[0]
        zero, index_at, index_header = self.words(index_record, 3, name + "index record")
        self.claim(self.used_system, index_record, 12, self.system_size, name + "index record")
        self.claim(self.used_system, index_header, 32, self.system_size, name + "index header")
        self.claim(self.used_video, index_at, index_bytes, self.video_size, name + "indices")
        need(index_at % 2 == 0, name + "indices are not on a 2-byte boundary")
        for k in range(streams):
            vertex_record = self.words(record[2] + number * 16 + k * 4, 1, name)[0]
            zero, vertex_at, vertex_header = self.words(vertex_record, 3, name + "vertex record")
            self.claim(self.used_system, vertex_record, 12, self.system_size, name + "vertex record")
            self.claim(self.used_system, vertex_header, 32, self.system_size, name + "vertex header")
            self.claim(self.used_video, vertex_at, vertex_bytes, self.video_size, name + "vertices")
            need(vertex_at % 4 == 0, name + "vertices are not on a 4-byte boundary")
            count = vertex_bytes // 4
            floats = struct.unpack_from(">%df" % count, self.video, vertex_at)
            for vertex in range(0, count, stride // 4):
                x, y, z = floats[vertex:vertex + 3]
                need(abs(x) < 1e6 and abs(y) < 1e6 and abs(z) < 1e6, name + "has a wild vertex position")
                nx, ny, nz = floats[vertex + 3:vertex + 6]
                need(abs(nx) <= 1.01 and abs(ny) <= 1.01 and abs(nz) <= 1.01, name + "has a wild vertex normal")
            self.statistics["vertices"] += vertex_bytes // stride
        indices = struct.unpack_from(">%dH" % (index_bytes // 2), self.video, index_at)
        return indices, vertex_bytes // stride

    def check_materials(self, at, count, colour_count, name):
        for i in range(count):
            words = self.words(at + i * 88, 22, name + "material")
            what = name + "material %d " % i
            need(words[0] < colour_count, what + "uses colour set %d of %d" % (words[0], colour_count))
            for index in ((words[1] >> 8) & 15, (words[1] >> 12) & 15):
                need(index <= 10, what + "has blend factor %d" % index)
            need((words[1] >> 16) & 7 <= 4, what + "has blend operation %d" % ((words[1] >> 16) & 7))
            for stage in range(4):
                flags, border, bias, zero, texture = words[2 + stage * 5:7 + stage * 5]
                if texture == 0xFFFFFFFF:
                    continue
                need(texture < self.texture_count, what + "uses texture %d of %d" % (texture, self.texture_count))
                need(1 <= (flags >> 10) & 7 <= 5 and 1 <= (flags >> 13) & 7 <= 5, what + "has a wrong address mode")
                need((flags >> 21) & 31 <= 12, what + "has texture operation %d" % ((flags >> 21) & 31))
                need(bias < 16 or bias > 0xFFFFFFF0, what + "has sharpness bias 0x%x" % bias)

    def check_parts(self, record, group_count, part_count, material_count, formats, name):
        seen = set()
        primitive_count = 0
        for g in range(group_count):
            fmt, opaque, transparent, opaque_count, transparent_count = \
                struct.unpack_from("<IiiII", self.system, record[9] + g * 20)
            need(fmt < len(formats), name + "group %d uses format %d" % (g, fmt))
            indices, vertex_count = formats[fmt]
            for first, count in ((opaque, opaque_count), (transparent, transparent_count)):
                if first < 0:
                    need(first == -1 and count == 0, name + "group %d counts parts without a first part" % g)
                    continue
                need(first + count <= part_count, name + "group %d uses parts past the end" % g)
                for i in range(first, first + count):
                    seen.add(i)
                    base, material, primitive, primitives = struct.unpack_from("<4I", self.system, record[10] + i * 32)
                    what = name + "part %d " % i
                    need(material < material_count, what + "uses material %d" % material)
                    need(primitives >= 1, what + "has no primitive")
                    primitive_count = max(primitive_count, primitive + primitives)
                    self.statistics["parts"] += 1
                    for e in range(primitive, primitive + primitives):
                        kind, start, triangles, extra = self.words(record[11] + e * 16, 4, what + "primitive")
                        need(kind == STRIP, what + "is not a triangle strip (%d)" % kind)
                        need(triangles > 0, what + "is empty")
                        need(start + triangles + 2 <= len(indices), what + "reads past the index data")
                        highest = max(indices[start:start + triangles + 2])
                        need(base + highest < vertex_count,
                             what + "reads vertex %d of %d" % (base + highest, vertex_count))
                        self.statistics["triangles"] += triangles
        need(len(seen) == part_count, name + "has parts that belong to no group")
        self.table(record[11], primitive_count, 16, name + "primitives")


def check_smt13(data):
    """raises BadFile when something is wrong, otherwise returns counts for the log"""
    try:
        return Checker(data).check()
    except struct.error as error:
        raise BadFile("a record lies outside the file (%s)" % error)


def main():
    bad = 0
    for path in sys.argv[1:]:
        with open(path, "rb") as handle:
            data = handle.read()
        if data[:1] == b"\x78":
            data = zlib.decompress(data)
        try:
            print("ok   %s %s" % (path, check_smt13(data)))
        except BadFile as error:
            bad += 1
            print("BAD  %s: %s" % (path, error))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
