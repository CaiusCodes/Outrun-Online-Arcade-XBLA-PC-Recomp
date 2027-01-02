"""Writes a Container in the layout of OutRun 2006 PC model files (v10, *_pmt), the input of pmt2smt.

The block order, alignment and record contents follow the PC files exactly (checked byte for byte against the
player's own Palm Beach files, see compare_palm.py).
"""
import struct

from sumo_model import (FILE_HEADER_SIZE, FVF_NORMAL, MATERIAL_SIZE, OBJECT_RECORD_SIZE, SYSTEM_HEADER_SIZE,
                        TEXFMT_ARGB, TEXFMT_DXT1, TEXFMT_DXT3, TEXFMT_DXT5, XBOX_COMMON_TEXTURE, ModelError,
                        block_bytes, is_plain_colour, mip_chain_size, texture_info, vertex_size)

FOURCC = {TEXFMT_DXT1: b"DXT1", TEXFMT_DXT3: b"DXT3", TEXFMT_DXT5: b"DXT5"}
RUNTIME_ENTRY_SIZE = 24          # per vertex format and material, filled in by the game (20 on the original Xbox)


def signed(value, bits):
    if value >= 1 << (bits - 1):
        return value - (1 << bits)
    return value


def unpack_normal(word):
    x = signed(word & 0x7FF, 11) / 1023.0
    y = signed((word >> 11) & 0x7FF, 11) / 1023.0
    z = signed(word >> 22, 10) / 511.0
    return struct.pack("<3f", max(-1.0, x), max(-1.0, y), max(-1.0, z))


def unpack_normals(vertices, fvf, stride):
    """Xbox vertices hold the normal as 11:11:10 signed fractions; the PC and Xbox 360 files as three floats."""
    if not fvf & FVF_NORMAL:
        return vertices
    out = bytearray()
    known = {}
    for at in range(0, len(vertices), stride):
        packed = vertices[at + 12:at + 16]
        floats = known.get(packed)
        if floats is None:
            floats = unpack_normal(struct.unpack("<I", packed)[0])
            known[packed] = floats
        out += vertices[at:at + 12]
        out += floats
        out += vertices[at + 16:at + stride]
    return bytes(out)


def dds_header(format_word):
    fmt, mips, width, height, cube = texture_info(format_word)
    if is_plain_colour(fmt):
        # Never read (only skipped) by pmt2smt; written so the file stays a normal DDS for other tools.
        alpha = 0xFF000000 if fmt == TEXFMT_ARGB else 0
        return (struct.pack("<4s7I", b"DDS ", 124, 0x2100F, height, width, width * 4, 0, mips) + bytes(44) +
                struct.pack("<8I", 32, 0x41 if alpha else 0x40, 0, 32, 0xFF0000, 0xFF00, 0xFF, alpha) +
                struct.pack("<2I", 0x401008, 0) + bytes(12))
    flags = 0x81007 if cube else 0xA1007
    top_level = (width // 4) * (height // 4) * block_bytes(fmt)
    caps = 0x1008 if cube else 0x401008
    caps2 = 0xFC00 if cube else 0
    return (struct.pack("<4s7I", b"DDS ", 124, flags, height, width, top_level, 0, mips) + bytes(44) +
            struct.pack("<2I4s5I", 32, 4, FOURCC[fmt], 0, 0, 0, 0, 0) +
            struct.pack("<2I", caps, caps2) + bytes(12))


def write_pmt10(container):
    object_count = len(container.models)
    texture_count = len(container.textures)

    # --- video part: textures
    video = bytearray()
    texture_records = bytearray()
    for texture in container.textures:
        while len(video) % 128 != 0:
            video.append(0)
        size = mip_chain_size(texture.format_word) * len(texture.faces)
        texture_records += struct.pack("<5I", XBOX_COMMON_TEXTURE, len(video), 0, texture.format_word, size)
        video += dds_header(texture.format_word)
        for face in texture.faces:
            video += face

    # --- system part: tables whose size is known now
    textures_at = SYSTEM_HEADER_SIZE + object_count * OBJECT_RECORD_SIZE + 4
    xpr = textures_at + texture_count * 4
    xpr_size = 12 + texture_count * 20
    headers_at = xpr + xpr_size
    system = bytearray(headers_at + object_count * 52)
    struct.pack_into("<2I", system, 4, object_count, texture_count)
    system[xpr:xpr + 4] = b"XPR0"
    system[xpr + 12:xpr + xpr_size] = texture_records

    records = []
    index_records = []           # (system offset of the record, format) in file order
    for model in container.models:
        record = [0] * 15
        # A nodes, B draw lists, C groups
        record[7] = len(system)
        system += model.nodes
        record[8] = len(system)
        system += model.draw_lists
        record[9] = len(system)
        system += model.groups
        # D parts with their bounding spheres, E primitives
        record[10] = len(system)
        for part in model.parts:
            system += struct.pack("<4I4f", part.base_vertex, part.material, part.first_primitive,
                                  part.primitive_count, *part.sphere)
        record[11] = len(system)
        for primitive in model.primitives:
            system += struct.pack("<4I", primitive.type, primitive.first_index, primitive.count, primitive.extra)
        # G materials, H colours
        record[13] = len(system)
        system += model.materials
        record[14] = len(system)
        for colour in model.colours:
            system += colour + bytes(72 - len(colour))
        # F vertex formats
        record[12] = len(system)
        for fmt in model.formats:
            new_stride = vertex_size(fmt.fvf, False)
            vertex_count = fmt.vertex_bytes // fmt.stride
            system += struct.pack("<11I", fmt.streams, *fmt.unused, fmt.index_bytes, vertex_count * new_stride,
                                  fmt.fvf, new_stride, fmt.kind)
        # Z, zero in the file
        record[3] = len(system)
        material_count = len(model.materials) // MATERIAL_SIZE
        system += bytes(len(model.formats) * material_count * RUNTIME_ENTRY_SIZE)
        # vertex buffer table (4 record pointers per format) and records
        record[2] = len(system)
        first_record = len(system) + len(model.formats) * 16
        for i in range(len(model.formats)):
            for k in range(4):
                system += struct.pack("<I", first_record + (i * 4 + k) * 12)
        for fmt in model.formats:
            for k in range(4):
                if k < fmt.streams:
                    if len(fmt.vertices[k]) != fmt.vertex_bytes:
                        raise ModelError("vertex data size does not match its format")
                    while len(video) % 16 != 0:
                        video.append(0)
                    vertices = fmt.vertices[k]
                    if fmt.stride != vertex_size(fmt.fvf, False):
                        vertices = unpack_normals(vertices, fmt.fvf, fmt.stride)
                    system += struct.pack("<3I", 0, len(video), 0)
                    video += vertices
                else:
                    system += bytes(12)
        # index buffer table and records
        record[1] = len(system)
        first_record = len(system) + len(model.formats) * 4
        for i in range(len(model.formats)):
            system += struct.pack("<I", first_record + i * 12)
        for fmt in model.formats:
            index_records.append((len(system), fmt))
            system += struct.pack("<3I", 0, 0, fmt.index_flag)
        records.append(record)

    # --- matrices of all objects, then the index data
    while len(system) % 16 != 0:
        system.append(0)
    for i in range(object_count):
        records[i][4] = len(system)
        system += container.models[i].matrices
    for at, fmt in index_records:
        while len(system) % 16 != 0:
            system.append(0)
        struct.pack_into("<I", system, at + 4, len(system))
        system += fmt.indices
    while len(system) % 16 != 0:
        system.append(0)
    while len(video) % 16 != 0:
        video.append(0)

    # --- object records and model headers
    for i in range(object_count):
        record = records[i]
        model = container.models[i]
        header_at = headers_at + i * 52
        record[5] = header_at
        record[6] = header_at
        struct.pack_into("<13I", system, header_at, record[7], record[4], record[8], record[9], record[10], record[11],
                         record[12], record[13], record[14], len(model.formats), len(model.parts),
                         len(model.materials) // MATERIAL_SIZE, len(model.colours))
        struct.pack_into("<15I", system, SYSTEM_HEADER_SIZE + i * OBJECT_RECORD_SIZE, *record)
    texture_end = 0
    if texture_count > 0:
        last_at = struct.unpack_from("<I", texture_records, (texture_count - 1) * 20 + 4)[0]
        last_size = struct.unpack_from("<I", texture_records, (texture_count - 1) * 20 + 16)[0]
        texture_end = last_at + 128 + last_size
    struct.pack_into("<2I", system, xpr + 4, texture_end + xpr_size, xpr_size)
    header = struct.pack("<4I", object_count, texture_count, len(system), len(video))
    return header + bytes(system) + bytes(video)
