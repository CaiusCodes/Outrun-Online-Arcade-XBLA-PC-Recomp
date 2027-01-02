"""Names every block of a v10 (*_pmt) or v13 (*_smt) model file, for comparisons and for the structural check."""
import struct

from sumo_model import (FILE_HEADER_SIZE, OBJECT_RECORD_SIZE, SYSTEM_HEADER_SIZE, texture_info, u32)

RECORD_NAMES = {1: "ib-table", 2: "vb-table", 3: "Z-runtime", 7: "A-nodes", 8: "B-lists", 9: "C-groups", 10: "D-parts",
                11: "E-primitives", 12: "F-formats", 13: "G-materials", 14: "H-colours"}


def block_map(data):
    """returns a list of (kind, object index or -1, file offset, size), sorted by offset"""
    system_size, video_size = u32(data, 8), u32(data, 12)
    system = FILE_HEADER_SIZE
    video = system + system_size
    object_count, texture_count = u32(data, system + 4), u32(data, system + 8)
    textures_at = SYSTEM_HEADER_SIZE + object_count * OBJECT_RECORD_SIZE + 4
    xpr = textures_at + texture_count * 4
    marks = {0: ("file-header", -1), system: ("object-table", -1), system + textures_at: ("texture-pointers", -1),
             system + xpr: ("texture-records", -1)}
    for i in range(texture_count):
        at = video + u32(data, system + xpr + 12 + i * 20 + 4)
        marks[at] = ("texture-data", i)
    first_header = None
    for i in range(texture_count):
        at = u32(data, system + textures_at + i * 4)
        if at != 0:
            first_header = at if first_header is None else min(first_header, at)
    if first_header is not None:
        marks[system + first_header] = ("xenos-headers", -1)
    for i in range(object_count):
        record = struct.unpack_from("<15I", data, system + SYSTEM_HEADER_SIZE + i * OBJECT_RECORD_SIZE)
        marks[system + record[5]] = ("model-header", i)
        for word, name in RECORD_NAMES.items():
            marks.setdefault(system + record[word], (name, i))
        marks.setdefault(system + record[4], ("matrices", i))
        format_count = u32(data, system + record[5] + 36)
        for j in range(format_count):
            streams = u32(data, system + record[12] + j * 44)
            marks[system + u32(data, system + record[1] + j * 4)] = ("ib-records", i)
            for k in range(streams):
                vb = system + u32(data, system + record[2] + j * 16 + k * 4)
                marks[vb] = ("vb-records", i)
                marks[video + u32(data, vb + 4)] = ("vertex-data", i)
            index_at = u32(data, system + u32(data, system + record[1] + j * 4) + 4)
            index_bytes = u32(data, system + record[12] + j * 44 + 24)
            # v10 keeps index data in the system part, v13 in the video part
            base = system if first_header is None else video
            marks[base + index_at] = ("index-data", i)
    offsets = sorted(marks)
    result = []
    for n, at in enumerate(offsets):
        end = offsets[n + 1] if n + 1 < len(offsets) else len(data)
        result.append((marks[at][0], marks[at][1], at, end - at))
    return result
