"""Reader for the Sumo/AM2 model containers used by OutRun 2 and OutRun 2006.

Three layouts of the same model data exist:
  v12  OutRun 2, original Xbox disc        (*_SMT.GZ)   what Scud Race / Daytona are stored in
  x10  OutRun 2006 Coast 2 Coast, Xbox     (*_pmt.sz)   the same content as v10 (c2c_xbox.py)
  v10  OutRun 2006 Coast 2 Coast, PC       (*_pmt.sz)   what pmt2smt turns into the XBLA format (v13)

All input must already be inflated. The file is read into plain objects with explicit fields; nothing keeps
file offsets, so a writer can lay the data out again. Everything in the file is little-endian.

File:  u32 object count, u32 texture count, u32 system size, u32 video size, system part, video part.
All system offsets below are relative to the start of the system part (file + 0x10).
"""
import struct

FILE_HEADER_SIZE = 0x10
SYSTEM_HEADER_SIZE = 24
OBJECT_RECORD_SIZE = 60          # 15 words
NODE_SIZE = 56                   # 14 words
DRAW_LIST_SIZE = 8               # B: first group, group count
GROUP_SIZE = 20                  # C: format, first opaque part, first transparent part, opaque count, transparent count
FORMAT_SIZE = 44                 # F: 11 words
MATERIAL_SIZE = 88               # G: 22 words
MATRIX_SIZE = 64
XBOX_COMMON_TEXTURE = 0x00040001

# Vertex format bits (Direct3D fixed-function vertex format)
FVF_POSITION = 0x002
FVF_NORMAL = 0x010
FVF_DIFFUSE = 0x040
FVF_SPECULAR = 0x080

# Texture formats. The two 32-bit formats are stored in Morton order ("swizzled") on the original Xbox.
TEXFMT_ARGB = 0x06
TEXFMT_XRGB = 0x07
TEXFMT_DXT1 = 0x0C
TEXFMT_DXT3 = 0x0E
TEXFMT_DXT5 = 0x0F


class ModelError(Exception):
    """The file does not have the expected structure."""


class Texture:
    def __init__(self):
        self.format_word = 0     # Xbox texture format word (format, mips, size, cube)
        self.faces = []          # one mip chain per face (1 or 6), as stored in the file


class DrawPart:
    """One draw call: a D record together with its E record(s)."""
    def __init__(self):
        self.base_vertex = 0
        self.material = 0
        self.first_primitive = 0
        self.primitive_count = 0
        self.sphere = (0.0, 0.0, 0.0, 0.0)


class Primitive:
    def __init__(self):
        self.type = 0
        self.first_index = 0
        self.count = 0
        self.extra = 0


class VertexFormat:
    def __init__(self):
        self.streams = 0         # number of copies of the vertex buffer (more than one: rewritten by the game)
        self.fvf = 0
        self.stride = 0
        self.kind = 0            # 0 normal, 1..3 special shaders
        self.unused = (0, 0, 0, 0, 0)
        self.index_bytes = 0
        self.vertex_bytes = 0
        self.indices = b""
        self.vertices = []       # one byte block per stream
        self.vertex_flags = []   # third word of each vertex buffer record
        self.index_flag = 0      # third word of the index buffer record
        self.index_origin = 0    # what the primitive records' first index counts from (v12: offset in bytes)


class Model:
    def __init__(self):
        self.nodes = b""         # A, 56 bytes each
        self.draw_lists = b""    # B
        self.groups = b""        # C
        self.parts = []          # D
        self.primitives = []     # E
        self.materials = b""     # G, 88 bytes each
        self.colours = []        # H, one 68-byte colour set per entry
        self.formats = []        # F
        self.matrices = b""      # 64 bytes each


class Container:
    def __init__(self):
        self.version = 0         # 12 or 10
        self.packed_normals = False
        self.textures = []
        self.models = []


def u32(data, offset):
    return struct.unpack_from("<I", data, offset)[0]


def align(value, step):
    return (value + step - 1) // step * step


def texture_info(format_word):
    """returns (format, mip count, width, height, is_cube)"""
    fmt = (format_word >> 8) & 0xFF
    mips = (format_word >> 16) & 0xF
    width = 1 << ((format_word >> 20) & 0xF)
    height = 1 << ((format_word >> 24) & 0xF)
    cube = (format_word & 4) != 0
    return fmt, max(1, mips), width, height, cube


def block_bytes(fmt):
    """bytes per 4x4 block of a compressed format, 0 when the format is not compressed"""
    if fmt == TEXFMT_DXT1:
        return 8
    if fmt == TEXFMT_DXT3 or fmt == TEXFMT_DXT5:
        return 16
    return 0


def is_plain_colour(fmt):
    """32 bits per texel, not compressed"""
    return fmt == TEXFMT_ARGB or fmt == TEXFMT_XRGB


def mip_chain_size(format_word):
    """size in bytes of one face with all its mip levels, stored without gaps"""
    fmt, mips, width, height, cube = texture_info(format_word)
    per_block = block_bytes(fmt)
    if per_block == 0 and not is_plain_colour(fmt):
        raise ModelError("texture format 0x%02x is not supported" % fmt)
    total = 0
    for level in range(mips):
        w = max(1, width >> level)
        h = max(1, height >> level)
        if per_block == 0:
            total += w * h * 4
        else:
            total += ((w + 3) // 4) * ((h + 3) // 4) * per_block
    return total


def vertex_size(fvf, packed_normals):
    """Bytes per vertex for the vertex formats these files use.

    fvf 0 is the bump-mapped water: position, normal, two texture coordinates and a tangent (three floats)."""
    if fvf == 0:
        return 44 if packed_normals else 52
    size = 12
    if fvf & FVF_NORMAL:
        size += 4 if packed_normals else 12
    if fvf & FVF_DIFFUSE:
        size += 4
    if fvf & FVF_SPECULAR:
        size += 4
    size += 8 * ((fvf >> 8) & 0xF)
    return size


def count_nodes(system, nodes_at):
    """The node count is not stored. Walk the child / next links from node 0 and check they cover 0..n-1."""
    pending = [0]
    seen = set()
    while pending:
        index = pending.pop()
        if index in seen:
            raise ModelError("node %d is linked twice" % index)
        at = nodes_at + index * NODE_SIZE
        if at + NODE_SIZE > len(system):
            raise ModelError("node %d is outside the file" % index)
        seen.add(index)
        child = struct.unpack_from("<i", system, at + 32)[0]
        following = struct.unpack_from("<i", system, at + 36)[0]
        if following >= 0:
            pending.append(following)
        if child >= 0:
            pending.append(child)
    if max(seen) + 1 != len(seen):
        raise ModelError("the node links do not cover all nodes")
    return len(seen)


def read_records(system, offset, count, size, what):
    if offset < 0 or count < 0 or offset + count * size > len(system):
        raise ModelError("%s is outside the file" % what)
    return system[offset:offset + count * size]


def read_model(system, video, record_at):
    record = struct.unpack_from("<15I", system, record_at)
    header_at = record[5]
    header = struct.unpack_from("<13I", system, header_at)
    model = Model()
    is_v12 = header[0] == 0x30 and record[7] == header_at + 0x30
    if is_v12:
        format_count, material_count, colour_count = header[9], header[10], header[11]
        part_size, colour_size = 16, 68
    else:
        format_count, material_count, colour_count = header[9], header[11], header[12]
        part_size, colour_size = 32, 72
    if format_count > 64 or material_count > 4096 or colour_count > 4096:
        raise ModelError("unreasonable counts in a model header")

    node_count = count_nodes(system, record[7])
    model.nodes = read_records(system, record[7], node_count, NODE_SIZE, "node list")
    matrix_count = 0
    list_count = 0
    for i in range(node_count):
        matrix_count = max(matrix_count, struct.unpack_from("<i", model.nodes, i * NODE_SIZE + 28)[0] + 1)
        # the node's own list and its three detail levels'
        list_count = max(list_count, max(struct.unpack_from("<4i", model.nodes, i * NODE_SIZE + 40)) + 1)
    if matrix_count > 0:
        model.matrices = read_records(system, record[4], matrix_count, MATRIX_SIZE, "matrix table")

    model.draw_lists = read_records(system, record[8], list_count, DRAW_LIST_SIZE, "draw lists")
    group_count = 0
    for i in range(list_count):
        first, count = struct.unpack_from("<iI", model.draw_lists, i * DRAW_LIST_SIZE)
        if first >= 0:           # -1 with count 0: a node without geometry of its own
            group_count = max(group_count, first + count)
        elif count != 0:
            raise ModelError("draw list %d has groups but no first group" % i)
    model.groups = read_records(system, record[9], group_count, GROUP_SIZE, "draw groups")

    part_count = 0
    for i in range(group_count):
        fmt, first_a, first_b, count_a, count_b = struct.unpack_from("<IiiII", model.groups, i * GROUP_SIZE)
        if fmt >= format_count:
            raise ModelError("a draw group uses a vertex format that does not exist")
        if first_a >= 0:
            part_count = max(part_count, first_a + count_a)
        if first_b >= 0:
            part_count = max(part_count, first_b + count_b)
    read_records(system, record[10], part_count, part_size, "draw parts")
    primitive_count = 0
    for i in range(part_count):
        at = record[10] + i * part_size
        part = DrawPart()
        part.base_vertex, part.material, part.first_primitive, part.primitive_count = struct.unpack_from("<4I", system, at)
        if part_size == 32:
            part.sphere = struct.unpack_from("<4f", system, at + 16)
        model.parts.append(part)
        primitive_count = max(primitive_count, part.first_primitive + part.primitive_count)
    # Some models carry primitive records nothing points at; keep them so the tables stay comparable.
    next_block = record[12] if is_v12 else record[13]
    if next_block > record[11]:
        primitive_count = max(primitive_count, (next_block - record[11]) // 16)
    read_records(system, record[11], primitive_count, 16, "primitive list")
    for i in range(primitive_count):
        primitive = Primitive()
        primitive.type, primitive.first_index, primitive.count, primitive.extra = \
            struct.unpack_from("<4I", system, record[11] + i * 16)
        model.primitives.append(primitive)

    model.materials = read_records(system, record[13], material_count, MATERIAL_SIZE, "materials")
    colours = read_records(system, record[14], colour_count, colour_size, "material colours")
    for i in range(colour_count):
        model.colours.append(colours[i * colour_size:i * colour_size + 68])

    format_table = read_records(system, record[12], format_count, FORMAT_SIZE, "vertex formats")
    for i in range(format_count):
        words = struct.unpack_from("<11I", format_table, i * FORMAT_SIZE)
        fmt = VertexFormat()
        fmt.streams = words[0]
        fmt.unused = words[1:6]
        fmt.index_bytes = words[6]
        fmt.vertex_bytes = words[7]
        fmt.fvf = words[8]
        fmt.stride = words[9]
        fmt.kind = words[10]
        if fmt.streams < 1 or fmt.streams > 4:
            raise ModelError("unexpected number of vertex streams: %d" % fmt.streams)
        index_record = u32(system, record[1] + i * 4)
        index_at = u32(system, index_record + 4)
        fmt.index_flag = u32(system, index_record + 8)
        fmt.indices = read_records(system, index_at, fmt.index_bytes, 1, "index data")
        for k in range(fmt.streams):
            vertex_record = u32(system, record[2] + i * 16 + k * 4)
            vertex_at = u32(system, vertex_record + 4)
            fmt.vertex_flags.append(u32(system, vertex_record + 8))
            fmt.vertices.append(read_records(video, vertex_at, fmt.vertex_bytes, 1, "vertex data"))
        model.formats.append(fmt)
    return model, is_v12


def read_container(data):
    if len(data) < FILE_HEADER_SIZE + SYSTEM_HEADER_SIZE:
        raise ModelError("file too short")
    object_count, texture_count, system_size, video_size = struct.unpack_from("<4I", data, 0)
    if FILE_HEADER_SIZE + system_size + video_size > len(data):
        raise ModelError("file is shorter than its header says")
    system = data[FILE_HEADER_SIZE:FILE_HEADER_SIZE + system_size]
    video = data[FILE_HEADER_SIZE + system_size:FILE_HEADER_SIZE + system_size + video_size]
    if u32(system, 4) != object_count or u32(system, 8) != texture_count:
        raise ModelError("object or texture count does not match")
    if object_count > 1024 or texture_count > 4096:
        raise ModelError("unreasonable counts in the file header")

    result = Container()
    textures_at = SYSTEM_HEADER_SIZE + object_count * OBJECT_RECORD_SIZE + 4
    xpr = textures_at + texture_count * 4
    if system[xpr:xpr + 4] != b"XPR0":
        raise ModelError("texture table not found")
    for i in range(texture_count):
        common, at, lock, format_word, size = struct.unpack_from("<5I", system, xpr + 12 + i * 20)
        if common != XBOX_COMMON_TEXTURE:
            raise ModelError("texture record %d has an unknown type" % i)
        texture = Texture()
        texture.format_word = format_word
        chain = mip_chain_size(format_word)
        face_count = 6 if texture_info(format_word)[4] else 1
        if video[at:at + 4] == b"DDS ":
            at += 128            # C2C PC: a DDS header in front of each texture, faces packed
            step = chain
        else:
            step = align(chain, 128) if face_count == 6 else chain   # Xbox: every cube face starts on 128 bytes
        for face in range(face_count):
            texture.faces.append(read_records(video, at + face * step, chain, 1, "texture data"))
        result.textures.append(texture)

    versions = set()
    for i in range(object_count):
        model, is_v12 = read_model(system, video, SYSTEM_HEADER_SIZE + i * OBJECT_RECORD_SIZE)
        versions.add(is_v12)
        result.models.append(model)
    if len(versions) != 1:
        raise ModelError("mixed model versions in one file")
    result.version = 12 if versions.pop() else 10
    packed = set()
    for model in result.models:
        for fmt in model.formats:
            if fmt.stride == vertex_size(fmt.fvf, True):
                packed.add(True)
            elif fmt.stride == vertex_size(fmt.fvf, False):
                packed.add(False)
            else:
                raise ModelError("vertex size %d does not fit vertex format 0x%x" % (fmt.stride, fmt.fvf))
    result.packed_normals = True in packed and False not in packed
    return result
