"""c2c_xbox.py IN_DIR OUT_DIR [CODE...]

Converts the stage models of OutRun 2006 Coast 2 Coast for the original Xbox (x10, *_pmt.sz, see sumo_model.py) into the
XBLA game's format (*_smt.sz) and checks every result with check_smt13. IN_DIR holds the disc's Stage folder; the result
is OUT_DIR/Stage/<code>, for tools/compare_or2_import.py. A stage's other files have the game's own format and are copied.

The disc holds the same models as the PC edition. What is different and handled here:
  normals    packed into 32 bits (pmt10_writer unpacks them)
  textures   32-bit ones in Morton order
  water      the last three floats of a vertex are the direction across the ripples and have any length; the PC edition has
             the direction along them, length 1: the first one crossed with the normal
  flags      the PC exporter sets AUTO_V_CLAMP for some textures, always when a DXT1 texture has transparent texels. For
             the others nothing in the disc's files tells which, so they keep the disc's setting (repeat)
Records nothing points at and words the exporter never set are left out.
"""
import math
import os
import struct
import sys
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from check_smt13 import check_smt13
from pmt10_writer import unpack_normal, write_pmt10
from smt13_writer import write_smt13
from sumo_model import MATERIAL_SIZE, NODE_SIZE, ModelError, is_plain_colour, read_container, texture_info, vertex_size
from swizzle import unswizzle_chain
from v12_to_v10 import AUTO_V_CLAMP, WATER_KIND, has_transparent_texels

CODES = "PALM LAKE INDU ALPI SNOW CLOU CAST GHOS FORE DESE TULI METR RUIN CAPE IMPE".split()
MODELS = ("cs_CS_%s", "cs_ENV_%s", "obj_course_obj_cs_%s", "obj_course_obj_sky_%s")
OTHERS = ("cs_CS_%s_bin", "cs_ENV_%s_bin", "coli_CS_%s_bin", "maya_spl_%s_bin", "oso_cs_%s", "oso_dyn_cs_%s_bin",
          "scn_env_fog_%s_bin", "scn_env_sun_%s_bin")


def convert_water(vertices, stride):
    out = bytearray()
    for at in range(0, len(vertices), stride):
        normal = unpack_normal(struct.unpack_from("<I", vertices, at + 12)[0])
        nx, ny, nz = struct.unpack("<3f", normal)
        x, y, z = struct.unpack_from("<3f", vertices, at + 32)
        x, y, z = y * nz - z * ny, z * nx - x * nz, x * ny - y * nx
        length = math.sqrt(x * x + y * y + z * z)
        if length > 0:
            x, y, z = x / length, y / length, z / length
        out += vertices[at:at + 12] + normal + vertices[at + 16:at + 32] + struct.pack("<3f", x, y, z)
    return bytes(out)


def convert(data):
    container = read_container(data)
    if container.version != 10 or not container.packed_normals:
        raise ModelError("not a model of the original Xbox OutRun 2006")
    holes = [has_transparent_texels(t) for t in container.textures]
    for texture in container.textures:
        if is_plain_colour(texture_info(texture.format_word)[0]):
            texture.faces = [unswizzle_chain(face, texture.format_word) for face in texture.faces]
    for model in container.models:
        used = max([p.first_primitive + p.primitive_count for p in model.parts] or [0])
        del model.primitives[used:]
        nodes = bytearray(model.nodes)
        for at in range(0, len(nodes), NODE_SIZE):
            if not nodes[at] & 0x20:                         # not animated: no animation channel (0 in the oldest file)
                struct.pack_into("<i", nodes, at + 24, -1)
        model.nodes = bytes(nodes)
        materials = bytearray(model.materials)
        for at in range(0, len(materials), MATERIAL_SIZE):
            for stage in range(at + 8, at + MATERIAL_SIZE, 20):
                flags, texture = struct.unpack_from("<I", materials, stage)[0], struct.unpack_from("<I", materials, stage + 16)[0]
                if texture != 0xFFFFFFFF and holes[texture]:
                    struct.pack_into("<I", materials, stage, flags | AUTO_V_CLAMP)
        model.materials = bytes(materials)
        for fmt in model.formats:
            fmt.unused, fmt.index_flag = (0, 0, 0, 0, 0), 0
            if fmt.kind == WATER_KIND:
                fmt.vertices = [convert_water(v, fmt.stride) for v in fmt.vertices]
                fmt.vertex_bytes = len(fmt.vertices[0])
                fmt.stride = vertex_size(fmt.fvf, False)
    result = write_smt13(write_pmt10(container))
    check_smt13(result)
    return result


def main():
    for code in sys.argv[3:] or CODES:
        source = os.path.join(sys.argv[1], "Stage", code)
        target = os.path.join(sys.argv[2], "Stage", code)
        os.makedirs(target, exist_ok=True)
        lower = {name.lower(): name for name in os.listdir(source)}
        for pattern in OTHERS:
            name = lower[(pattern % code).lower() + ".sz"]
            with open(os.path.join(source, name), "rb") as f, open(os.path.join(target, name), "wb") as out:
                out.write(f.read())
        for pattern in MODELS:
            name = lower[(pattern % code).lower() + "_pmt.sz"]
            with open(os.path.join(source, name), "rb") as f:
                result = convert(zlib.decompress(f.read()))
            with open(os.path.join(target, name.replace("_pmt", "_smt")), "wb") as f:
                f.write(zlib.compress(result, 9))
            print("%s %s: ok, %d bytes" % (code, name, len(result)))


if __name__ == "__main__":
    main()
