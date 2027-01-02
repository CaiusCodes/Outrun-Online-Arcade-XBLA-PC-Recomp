"""Turns an OutRun 2006 PC model file (v10, *_pmt) into the XBLA game's format (v13, *_smt).

Same result as pmt2smt.py of the OutRun 2006 importer, byte for byte, for every file that has no small texture
without mip levels. Two things differ because Scud Race and Daytona need them:
  - a texture of 16 texels or less on one side with a single mip level is stored at the start of its block. The
    Xbox 360 moves small levels ("packed tail") only when a texture has more than one level.
  - cube maps can be stored without the unused space the original tool left behind them (compact_cubes).

What changes from v10 to v13: textures are cut into the Xbox 360's tiles, all video data becomes big-endian, index
data moves from the system part to the video part, and Xbox 360 texture and buffer headers are added at the end of
the system part. Everything else stays as it is.
"""
import struct

from sumo_model import (FILE_HEADER_SIZE, OBJECT_RECORD_SIZE, SYSTEM_HEADER_SIZE, TEXFMT_ARGB, TEXFMT_DXT1,
                        TEXFMT_DXT3, TEXFMT_DXT5, TEXFMT_XRGB, ModelError, align, texture_info, u32)

TILE = 32                       # tiles are 32 x 32 blocks (or texels, for textures that are not compressed)
PAGE = 4096                     # every mip level starts on a 4096-byte boundary

# bytes per block, texels per block side, Xbox 360 format word
GPU_FORMATS = {
    TEXFMT_DXT1: (8, 4, 0x52),
    TEXFMT_DXT3: (16, 4, 0x53),
    TEXFMT_DXT5: (16, 4, 0x54),
    TEXFMT_ARGB: (4, 1, 0x86),
    TEXFMT_XRGB: (4, 1, 0x86),
}


def swap16(data):
    out = bytearray(data)
    out[0::2], out[1::2] = data[1::2], data[0::2]
    return bytes(out)


def swap32(data):
    out = bytearray(data)
    out[0::4], out[1::4], out[2::4], out[3::4] = data[3::4], data[2::4], data[1::4], data[0::4]
    return bytes(out)


def tiled_offset(x, y, pitch, log_block):
    """byte offset of block (x, y) in a tiled Xbox 360 surface; pitch in blocks, log_block = log2(block bytes)"""
    macro = ((y >> 5) * (pitch >> 5) << (log_block + 7)) + ((x >> 5) << (log_block + 7))
    micro_y = ((y & 6) << 2) << log_block
    micro_x = (x & 7) << log_block
    offset = macro + ((micro_y & ~15) << 1) + (micro_y & 15) + ((y & 8) << (3 + log_block)) + ((y & 1) << 4)
    offset += ((micro_x & ~15) << 1) + (micro_x & 15)
    channel = (((y & 8) >> 2) + (x >> 3)) & 3
    return (((offset & ~0x1FF) << 3) + ((offset & 0x1C0) << 2) + (offset & 0x3F) + ((y & 16) << 7) + (channel << 6))


def log2(value):
    result = 0
    while (1 << result) < value:
        result += 1
    return result


def packed_offset(width, height, level):
    """where a small mip level sits inside the shared last block, in texels"""
    log_width = log2(width)
    log_height = log2(height)
    smaller = min(log_width, log_height)
    first = smaller - 4 if smaller > 4 else 0
    index = level - first
    if index < 3:
        return (0, 16 >> index) if log_width > log_height else (16 >> index, 0)
    if log_width > log_height:
        return (1 << (log_width - first)) >> (index - 2), 0
    return 0, (1 << (log_height - first)) >> (index - 2)


def texture_layout(width, height, mips, block_size, block):
    """returns ([(offset, pitch, first block x, first block y) per level], bytes per face, offset of level 1)"""
    levels = []
    at = 0
    mips_at = 0
    tail_at = -1                 # offset of the block all small levels share
    tail_pitch = 0
    for level in range(mips):
        level_width = max(1, width >> level)
        level_height = max(1, height >> level)
        if level == 1 and tail_at < 0:
            mips_at = at
        small = min(level_width, level_height) <= 16 and mips > 1
        if small and tail_at >= 0:
            start, pitch = tail_at, tail_pitch
        else:
            across = max(1, (level_width + block - 1) // block)
            down = max(1, (level_height + block - 1) // block)
            start = at
            pitch = align(across, TILE)
            at += align(pitch * align(down, TILE) * block_size, PAGE)
            if small:
                tail_at, tail_pitch = start, pitch
        x, y = packed_offset(width, height, level) if small else (0, 0)
        levels.append((start, pitch, x // block, y // block))
    return levels, at, mips_at


def convert_texture(data, at, format_word, compact_cubes):
    """returns (tiled texture with its slot, 52-byte Xbox 360 header, size of the source)"""
    fmt, mips, width, height, cube = texture_info(format_word)
    if fmt not in GPU_FORMATS:
        raise ModelError("texture format 0x%02x is not supported" % fmt)
    block_size, block, gpu_format = GPU_FORMATS[fmt]
    faces = 6 if cube else 1
    if cube and mips > 1:
        raise ModelError("cube maps with mip levels are not supported")     # no such file in the game to compare
    swap = swap32 if block == 1 else swap16
    source = at + 128 if data[at:at + 4] == b"DDS " else at
    levels, face_size, mips_at = texture_layout(width, height, mips, block_size, block)
    out = bytearray(face_size * faces)
    for face in range(faces):
        for level in range(mips):
            start, pitch, first_x, first_y = levels[level]
            across = max(1, (max(1, width >> level) + block - 1) // block)
            down = max(1, (max(1, height >> level) + block - 1) // block)
            size = across * down * block_size
            if source + size > len(data):
                raise ModelError("a texture reaches past the end of the file")
            blocks = swap(data[source:source + size])
            source += size
            for y in range(down):
                for x in range(across):
                    target = face * face_size + start + \
                        tiled_offset(x + first_x, y + first_y, pitch, log2(block_size))
                    from_at = (y * across + x) * block_size
                    out[target:target + block_size] = blocks[from_at:from_at + block_size]
    if cube and not compact_cubes:
        out += bytes(face_size * faces * (faces - 1))
    row = align(width, TILE * block)
    header = struct.pack(">13I", 3, 1, 0, 0, 0, 0xFFFF0000, 0xFFFF0000,
                         0x80000002 | ((row // 32) << 22),
                         gpu_format,
                         (width - 1) | ((height - 1) << 13) | ((faces - 1) << 26),
                         0xC14 if block == 1 else 0xD10,
                         (mips - 1) << 6,
                         mips_at | (0x800 if mips > 1 else 0) | ((3 if cube else 1) << 9))
    return bytes(out), header, source - at


def write_smt13(data, compact_cubes=True):
    object_count, texture_count, system_size, video_size = struct.unpack_from("<4I", data, 0)
    system = bytearray(data[FILE_HEADER_SIZE:FILE_HEADER_SIZE + system_size])
    source = data[FILE_HEADER_SIZE + system_size:FILE_HEADER_SIZE + system_size + video_size]
    video = bytearray()
    headers = bytearray()

    # --- textures
    pointers_at = SYSTEM_HEADER_SIZE + object_count * OBJECT_RECORD_SIZE + 4
    records_at = pointers_at + texture_count * 4 + 12
    texture_end = 0
    for i in range(texture_count):
        record = records_at + i * 20
        at = u32(system, record + 4)
        tiled, header, used = convert_texture(source, at, u32(system, record + 12), compact_cubes)
        texture_end = max(texture_end, at + used)
        struct.pack_into("<I", system, record + 4, len(video))
        struct.pack_into("<I", system, pointers_at + i * 4, system_size + len(headers))
        video += tiled
        headers += header

    # --- find the vertex and index buffer records of all objects
    vertex_records = set()
    index_records = {}
    for i in range(object_count):
        record = struct.unpack_from("<15I", system, SYSTEM_HEADER_SIZE + i * OBJECT_RECORD_SIZE)
        format_count = u32(system, record[5] + 36)
        for j in range(format_count):
            format_at = record[12] + j * 44
            for k in range(u32(system, format_at)):
                vertex_records.add(u32(system, record[2] + j * 16 + k * 4))
            index_records[u32(system, record[1] + j * 4)] = u32(system, format_at + 24)

    # --- vertex data: one block, order kept
    vertex_start = min(u32(system, at + 4) for at in vertex_records)
    if vertex_start < texture_end:
        raise ModelError("vertex data overlaps the textures")
    vertex_target = len(video)
    video += swap32(source[vertex_start:])
    header_at = system_size + len(headers)
    for at in sorted(vertex_records):
        struct.pack_into("<2I", system, at + 4, u32(system, at + 4) - vertex_start + vertex_target, header_at)
        header_at += 32

    # --- index data: from the system part to the end of the video part
    for at in sorted(index_records):
        index_at = u32(system, at + 4)
        size = index_records[at]
        struct.pack_into("<2I", system, at + 4, len(video), header_at)
        header_at += 32
        video += swap16(system[index_at:index_at + size])

    system += headers + bytes(32 * (len(vertex_records) + len(index_records)))
    return struct.pack("<4I", object_count, texture_count, len(system), len(video)) + bytes(system) + bytes(video)
