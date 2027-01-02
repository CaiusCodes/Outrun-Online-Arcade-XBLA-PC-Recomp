"""Turns a model container of the original Xbox OutRun 2 (v12: Scud Race and Daytona stages) into the structure
of an OutRun 2006 PC container (v10), which pmt10_writer writes and pmt2smt converts to the XBLA format.

Everything that is not understood is refused with a ModelError; nothing is guessed silently.
"""
import struct

from sumo_model import (GROUP_SIZE, MATERIAL_SIZE, NODE_SIZE, TEXFMT_DXT1, TEXFMT_DXT3, TEXFMT_DXT5, Container,
                        DrawPart, Model, ModelError, Primitive, Texture, VertexFormat, is_plain_colour,
                        mip_chain_size, texture_info)
from pmt10_writer import unpack_normal, unpack_normals
from swizzle import unswizzle_chain

# Primitive types as stored in v12 (original Xbox numbering) and the only one the XBLA files use.
TRIANGLE_LIST = 5
TRIANGLE_STRIP = 6
QUAD_LIST = 8

NODE_FLAG_ANIMATED = 0x20
KNOWN_NODE_FLAGS = 0xDEF         # every bit that also occurs in the XBLA game's own stages

NO_TEXTURE = 0xFFFFFFFF
UNUSED_STAGE_FLAGS = 0x22400
AUTO_V_CLAMP = 0x100            # v10 stage flag: the game clamps V itself when no vertex leaves the 0..1 range
ADDRESS_WRAP = 1
ADDRESS_CLAMP = 3
ADDRESS_CLAMP_TO_EDGE = 5       # exists on the original Xbox only

WATER_KIND = 3                  # bump-mapped water: position, normal, uv0, uv1, tangent
MAX_INDEX = 0xFFFF


# ---------------------------------------------------------------------------------------------- primitives

def quads_to_strip(indices):
    """Quad (a,b,c,d) becomes b,b,a,c,d,d. The doubled ends join the quads; the very last index is not needed.
    This is the rule the OutRun 2006 exporter used."""
    out = []
    for i in range(0, len(indices), 4):
        a, b, c, d = indices[i], indices[i + 1], indices[i + 2], indices[i + 3]
        out += [b, b, a, c, d, d]
    if out:
        out.pop()
    return out


def triangles_to_strip(indices):
    """Joins triangles in their own order (the order matters for transparent parts). A triangle that shares the
    right edge with the previous one adds one index; otherwise a new run starts behind repeated indices."""
    triangles = []
    for i in range(0, len(indices), 3):
        triangles.append((indices[i], indices[i + 1], indices[i + 2]))
    out = []
    i = 0
    while i < len(triangles):
        # try the three starting corners and keep the one that continues longest
        best = None
        for turn in range(3):
            run = strip_run(triangles, i, turn)
            if best is None or len(run) > len(best):
                best = run
        if out:
            # repeat the last index, repeat the new first index, and once more when the run would start on an
            # odd position (every second triangle of a strip is turned over)
            joint = [out[-1], best[0]]
            if (len(out) + 2) % 2 != 0:
                joint.append(best[0])
            out += joint
        out += best
        i += len(best) - 2
    return out


def strip_run(triangles, start, turn):
    """the strip that begins with triangle `start`, turned by `turn` corners, as long as the next one fits"""
    first = triangles[start]
    run = [first[turn], first[(turn + 1) % 3], first[(turn + 2) % 3]]
    i = start + 1
    while i < len(triangles):
        # The next strip triangle is number len(run) - 2. On odd numbers the game swaps the first two corners.
        if (len(run) - 2) % 2 == 0:
            edge = (run[-2], run[-1])
        else:
            edge = (run[-1], run[-2])
        a, b, c = triangles[i]
        if (a, b) == edge:
            run.append(c)
        elif (b, c) == edge:
            run.append(a)
        elif (c, a) == edge:
            run.append(b)
        else:
            break
        i += 1
    return run


def strip_to_triangles(indices):
    """the visible triangles of a strip with their winding; triangles without area (repeated corner) are left out"""
    out = []
    for i in range(len(indices) - 2):
        a, b, c = indices[i], indices[i + 1], indices[i + 2]
        if a == b or b == c or a == c:
            continue
        out.append((a, b, c) if i % 2 == 0 else (b, a, c))
    return out


def part_indices(primitive, index_data):
    """the index list of one v12 primitive"""
    if primitive.type == TRIANGLE_LIST:
        count = primitive.count * 3
    elif primitive.type == TRIANGLE_STRIP:
        count = primitive.count + 2
    elif primitive.type == QUAD_LIST:
        count = primitive.count * 4
    else:
        raise ModelError("primitive type %d is not supported" % primitive.type)
    if primitive.count == 0:
        raise ModelError("a draw part has no primitives")
    if primitive.first_index * 2 + count * 2 > len(index_data):
        raise ModelError("a draw part reads past its index data")
    return list(struct.unpack_from("<%dH" % count, index_data, primitive.first_index * 2))


def to_strip(primitive_type, indices):
    if primitive_type == TRIANGLE_LIST:
        return triangles_to_strip(indices)
    if primitive_type == QUAD_LIST:
        return quads_to_strip(indices)
    return indices


def bounding_sphere(vertices, stride, base_vertex, used):
    """centre of the bounding box and the distance to the farthest vertex, as the OutRun 2006 exporter does it"""
    points = []
    for index in used:
        at = (base_vertex + index) * stride
        if at + 12 > len(vertices):
            raise ModelError("a draw part uses a vertex that does not exist")
        points.append(struct.unpack_from("<3f", vertices, at))
    centre = []
    for axis in range(3):
        low = min(point[axis] for point in points)
        high = max(point[axis] for point in points)
        centre.append((low + high) / 2)
    radius = 0.0
    for point in points:
        distance = ((point[0] - centre[0]) ** 2 + (point[1] - centre[1]) ** 2 + (point[2] - centre[2]) ** 2) ** 0.5
        radius = max(radius, distance)
    return centre[0], centre[1], centre[2], radius


# ---------------------------------------------------------------------------------------------- textures

def has_transparent_texels(texture):
    """DXT1 blocks with first colour <= second colour can hold transparent texels (index 3); top level only"""
    fmt, mips, width, height, cube = texture_info(texture.format_word)
    if fmt != TEXFMT_DXT1:
        return False
    data = texture.faces[0]
    blocks = max(1, width // 4) * max(1, height // 4)
    for i in range(blocks):
        colour0, colour1, bits = struct.unpack_from("<HHI", data, i * 8)
        if colour0 > colour1:
            continue
        for texel in range(16):
            if (bits >> (texel * 2)) & 3 == 3:
                return True
    return False


def convert_texture(texture):
    result = Texture()
    result.format_word = texture.format_word
    fmt, mips, width, height, cube = texture_info(texture.format_word)
    if cube:
        # The XBLA game's cube maps never have smaller levels, so their layout is unknown: keep the full size only.
        result.format_word = (texture.format_word & ~0xF0000) | 0x10000
        size = mip_chain_size(result.format_word)
        for face in texture.faces:
            result.faces.append(face[:size])
        return result
    if is_plain_colour(fmt):
        for face in texture.faces:
            result.faces.append(unswizzle_chain(face, texture.format_word))
    elif fmt == TEXFMT_DXT1 or fmt == TEXFMT_DXT3 or fmt == TEXFMT_DXT5:
        result.faces = list(texture.faces)
    else:
        raise ModelError("texture format 0x%02x is not supported" % fmt)
    return result


# ---------------------------------------------------------------------------------------------- materials

def convert_stage_flags(flags, texture_is_cut_out):
    if flags & 0xC00:
        raise ModelError("unknown texture stage flags 0x%x" % flags)
    result = (flags & 0x3FF) | (((flags >> 12) & 0xFFFF) << 10) | (flags & 0xF0000000)
    for shift in (10, 13):
        address = (result >> shift) & 7
        if address == ADDRESS_CLAMP_TO_EDGE:
            result = (result & ~(7 << shift)) | (ADDRESS_CLAMP << shift)
        elif address < 1 or address > 3:
            raise ModelError("texture address mode %d is not supported" % address)
    if texture_is_cut_out and (result >> 13) & 7 == ADDRESS_WRAP:
        result |= AUTO_V_CLAMP
    return result


def convert_materials(data, colour_count, cut_out):
    out = bytearray()
    for at in range(0, len(data), MATERIAL_SIZE):
        words = list(struct.unpack_from("<22I", data, at))
        if words[0] >= colour_count:
            raise ModelError("a material uses a colour set that does not exist")
        for stage in range(4):
            first = 2 + stage * 5
            texture = words[first + 4]
            if texture == NO_TEXTURE:
                words[first] = UNUSED_STAGE_FLAGS
                words[first + 1] = 0
                words[first + 2] = 0
                continue
            if texture >= len(cut_out):
                raise ModelError("a material uses a texture that does not exist")
            words[first] = convert_stage_flags(words[first], cut_out[texture])
            # sharpness bias: a fraction on the Xbox, a whole number here
            bias = struct.unpack("<f", struct.pack("<I", words[first + 2]))[0]
            if not -16.0 < bias < 16.0:
                raise ModelError("unexpected texture sharpness bias %g" % bias)
            words[first + 2] = int(bias) & 0xFFFFFFFF
        out += struct.pack("<22I", *words)
    return bytes(out)


# ---------------------------------------------------------------------------------------------- models

def convert_nodes(data):
    out = bytearray(data)
    for at in range(0, len(data), NODE_SIZE):
        flags = struct.unpack_from("<I", data, at)[0]
        if flags & ~KNOWN_NODE_FLAGS:
            raise ModelError("unknown node flags 0x%x" % flags)
        if flags & NODE_FLAG_ANIMATED == 0:
            if struct.unpack_from("<i", data, at + 24)[0] != 0:
                raise ModelError("a node has an animation channel but is not animated")
            struct.pack_into("<i", out, at + 24, -1)
        if struct.unpack_from("<3i", data, at + 44) != (-1, -1, -1):
            raise ModelError("a node has extra detail levels")
    return bytes(out)


def convert_water_vertices(vertices, stride):
    """Unpacks the normal and moves the tangent before the second texture coordinate: the order in which the
    XBLA game's vertex declaration for this format reads them."""
    out = bytearray()
    for at in range(0, len(vertices), stride):
        out += vertices[at:at + 12]
        out += unpack_normal(struct.unpack_from("<I", vertices, at + 12)[0])
        out += vertices[at + 16:at + 24]
        out += vertices[at + 32:at + 44]
        out += vertices[at + 24:at + 32]
    return bytes(out)


def convert_model(model, cut_out):
    result = Model()
    result.nodes = convert_nodes(model.nodes)
    result.draw_lists = model.draw_lists
    result.groups = model.groups
    result.colours = list(model.colours)
    result.matrices = model.matrices
    result.materials = convert_materials(model.materials, len(model.colours), cut_out)

    # which vertex format each part belongs to
    part_format = [-1] * len(model.parts)
    for at in range(0, len(model.groups), GROUP_SIZE):
        fmt, opaque, transparent, opaque_count, transparent_count = struct.unpack_from("<IiiII", model.groups, at)
        for first, count in ((opaque, opaque_count), (transparent, transparent_count)):
            if first < 0:
                if count != 0:
                    raise ModelError("a draw group counts parts but has no first part")
                continue
            for i in range(first, first + count):
                if part_format[i] != -1 and part_format[i] != fmt:
                    raise ModelError("a draw part is used with two vertex formats")
                part_format[i] = fmt

    new_indices = []
    for fmt in model.formats:
        new_indices.append([])
    for i in range(len(model.parts)):
        part = model.parts[i]
        if part_format[i] == -1:
            raise ModelError("draw part %d belongs to no draw group" % i)
        if part.primitive_count != 1:
            raise ModelError("a draw part with %d primitives" % part.primitive_count)
        if part.material * MATERIAL_SIZE >= len(model.materials):
            raise ModelError("a draw part uses a material that does not exist")
        fmt = model.formats[part_format[i]]
        primitive = model.primitives[part.first_primitive]
        source = part_indices(primitive, fmt.indices)
        strip = to_strip(primitive.type, source)
        used = sorted(set(source))
        if used[-1] > MAX_INDEX:
            raise ModelError("vertex number too large")

        new_part = DrawPart()
        new_part.base_vertex = part.base_vertex
        new_part.material = part.material
        new_part.first_primitive = i
        new_part.primitive_count = 1
        new_part.sphere = bounding_sphere(fmt.vertices[0], fmt.stride, part.base_vertex, used)
        result.parts.append(new_part)

        new_primitive = Primitive()
        new_primitive.type = TRIANGLE_STRIP
        new_primitive.first_index = len(new_indices[part_format[i]])
        new_primitive.count = len(strip) - 2
        new_primitive.extra = len(used) // 3
        result.primitives.append(new_primitive)
        new_indices[part_format[i]] += strip

    for i in range(len(model.formats)):
        source = model.formats[i]
        fmt = VertexFormat()
        fmt.streams = source.streams
        fmt.fvf = source.fvf
        fmt.kind = source.kind
        fmt.index_flag = 0
        fmt.vertex_flags = [0] * source.streams
        fmt.indices = struct.pack("<%dH" % len(new_indices[i]), *new_indices[i])
        fmt.index_bytes = len(fmt.indices)
        if source.kind == WATER_KIND:
            if source.fvf != 0 or source.stride != 44:
                raise ModelError("unexpected water vertex layout")
            fmt.stride = 52
            for vertices in source.vertices:
                fmt.vertices.append(convert_water_vertices(vertices, source.stride))
        else:
            if source.fvf == 0 or source.kind == 1:
                raise ModelError("vertex layout of kind %d is not supported" % source.kind)
            fmt.stride = source.stride + 8
            for vertices in source.vertices:
                fmt.vertices.append(unpack_normals(vertices, source.fvf, source.stride))
        fmt.vertex_bytes = len(fmt.vertices[0])
        result.formats.append(fmt)
    return result


def convert_v12(container):
    if container.version != 12 or not container.packed_normals:
        raise ModelError("not an original Xbox OutRun 2 model file")
    result = Container()
    result.version = 10
    cut_out = []
    for texture in container.textures:
        result.textures.append(convert_texture(texture))
        cut_out.append(has_transparent_texels(texture))
    for model in container.models:
        result.models.append(convert_model(model, cut_out))
    return result
