"""Checks the v12 conversion on models that exist in both games.

    python -I compare_pairs.py V12_FILE REFERENCE_FILE V12_OBJECT:REFERENCE_OBJECT ...

V12_FILE: inflated *_SMT of the original Xbox OutRun 2 (Palm Beach, 1A). REFERENCE_FILE: the inflated OutRun 2006
model file of the same stage (Xbox or PC). OutRun 2006 re-exported the stage, so vertex and index order may differ;
triangles are therefore compared by the positions, normals, colours and texture coordinates of their corners,
including the winding.
"""
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from sumo_model import GROUP_SIZE, MATERIAL_SIZE, NODE_SIZE, read_container, texture_info
from v12_to_v10 import convert_v12, strip_to_triangles
from pmt10_writer import unpack_normals


def part_triangles(model, vertices, strides, part_index, fmt_index):
    part = model.parts[part_index]
    primitive = model.primitives[part.first_primitive]
    fmt = model.formats[fmt_index]
    indices = struct.unpack_from("<%dH" % (primitive.count + 2), fmt.indices, primitive.first_index * 2)
    stride = strides[fmt_index]
    out = []
    for triangle in strip_to_triangles(indices):
        corners = []
        for index in triangle:
            at = (part.base_vertex + index) * stride
            corners.append(vertices[fmt_index][at:at + stride])
        start = corners.index(min(corners))              # turn so the smallest corner comes first
        out.append(tuple(corners[start:] + corners[:start]))
    return sorted(out), primitive.count


def float_vertices(model):
    out = []
    strides = []
    for fmt in model.formats:
        plain = {0x12: 24, 0x112: 32, 0x212: 40, 0x152: 36, 0x252: 44, 0: 52}[fmt.fvf]
        if fmt.stride == plain:
            out.append(fmt.vertices[0])
        else:
            out.append(unpack_normals(fmt.vertices[0], fmt.fvf, fmt.stride))
        strides.append(plain)
    return out, strides


def without_normals(triangle):
    return tuple(corner[:12] + corner[24:] for corner in triangle)


def positions(triangle):
    """corner positions rounded to 2 cm steps: the re-export moved some vertices by rounding"""
    out = []
    for corner in triangle:
        x, y, z = struct.unpack_from("<3f", corner, 0)
        out.append((round(x * 50), round(y * 50), round(z * 50)))
    return tuple(out)


def nearly_same(a, b):
    """every triangle of a has a partner in b whose corners are at most 3 cm away"""
    left = list(b)
    for triangle in a:
        partner = None
        for candidate in left:
            for turn in range(3):
                turned = candidate[turn:] + candidate[:turn]
                if all(abs(p[k] - q[k]) <= 1.5 for p, q in zip(triangle, turned) for k in range(3)):
                    partner = candidate
                    break
            if partner is not None:
                break
        if partner is None:
            return False
        left.remove(partner)
    return len(left) == 0


def same_area(triangle):
    """turn a position-only triangle to its canonical start"""
    corners = list(triangle)
    start = corners.index(min(corners))
    return tuple(corners[start:] + corners[:start])


def visible(triangles):
    return [t for t in triangles if len(set(t)) == 3]


def compare(new, new_textures, old, old_textures):
    lines = []
    node_differences = {}
    if len(new.nodes) != len(old.nodes):
        return ["node count %d, reference %d" % (len(new.nodes) // NODE_SIZE, len(old.nodes) // NODE_SIZE)]
    worst_sphere = 0.0
    for at in range(0, len(new.nodes), NODE_SIZE):
        a = struct.unpack_from("<I4f9i", new.nodes, at)
        b = struct.unpack_from("<I4f9i", old.nodes, at)
        for field in (0, 5, 6, 7, 8, 9, 10, 11, 12, 13):
            if a[field] != b[field]:
                node_differences[field] = node_differences.get(field, 0) + 1
        for field in (1, 2, 3, 4):
            worst_sphere = max(worst_sphere, abs(a[field] - b[field]))
    lines.append("nodes %d, fields that differ %s, largest sphere difference %.3f" %
                 (len(new.nodes) // NODE_SIZE, node_differences, worst_sphere))
    lines.append("draw lists same: %s, groups same: %s" % (new.draw_lists == old.draw_lists, new.groups == old.groups))
    if len(new.groups) != len(old.groups):
        return lines
    new_vertices, new_strides = float_vertices(new)
    old_vertices, old_strides = float_vertices(old)
    counts = {"parts": 0, "same strip": 0, "same triangles": 0, "same but normals": 0, "same positions": 0, "other": 0}
    new_total = 0
    old_total = 0
    worst_part_sphere = 0.0
    extra_same = 0
    others = []
    material_pairs = {}
    for at in range(0, len(new.groups), GROUP_SIZE):
        a = struct.unpack_from("<IiiII", new.groups, at)
        b = struct.unpack_from("<IiiII", old.groups, at)
        for pass_index in (1, 2):
            if a[pass_index] < 0 or b[pass_index] < 0:
                continue
            count = min(a[pass_index + 2], b[pass_index + 2])
            for i in range(count):
                pa, pb = a[pass_index] + i, b[pass_index] + i
                ta, ca = part_triangles(new, new_vertices, new_strides, pa, a[0])
                tb, cb = part_triangles(old, old_vertices, old_strides, pb, b[0])
                counts["parts"] += 1
                new_total += ca
                old_total += cb
                material_pairs[new.parts[pa].material] = old.parts[pb].material
                for k in range(4):
                    worst_part_sphere = max(worst_part_sphere, abs(new.parts[pa].sphere[k] - old.parts[pb].sphere[k]))
                if new.primitives[pa].extra == old.primitives[old.parts[pb].first_primitive].extra:
                    extra_same += 1
                fa, fb = new.formats[a[0]], old.formats[b[0]]
                ea, eb = new.primitives[pa], old.primitives[old.parts[pb].first_primitive]
                ia = fa.indices[ea.first_index * 2:(ea.first_index + ea.count + 2) * 2]
                ib = fb.indices[eb.first_index * 2:(eb.first_index + eb.count + 2) * 2]
                if ia == ib:
                    counts["same strip"] += 1
                if ta == tb:
                    counts["same triangles"] += 1
                elif sorted(map(without_normals, ta)) == sorted(map(without_normals, tb)):
                    counts["same but normals"] += 1
                else:
                    qa = sorted(same_area(t) for t in visible([positions(t) for t in ta]))
                    qb = sorted(same_area(t) for t in visible([positions(t) for t in tb]))
                    if qa == qb:
                        counts["same positions"] += 1
                    elif nearly_same(qa, qb):
                        counts["same positions"] += 1
                    else:
                        counts["other"] += 1
                        others.append((pa, len(qa), len(qb), len(set(qa) & set(qb))))
    lines.append("parts: %s" % counts)
    if others:
        lines.append("  other parts (part, triangles, reference triangles, in common): %s" % others[:12])
    lines.append("strip triangles written %d, reference %d" % (new_total, old_total))
    lines.append("largest part sphere difference %.4f; vertex-count field same on %d of %d" %
                 (worst_part_sphere, extra_same, counts["parts"]))
    differences = {}
    for a, b in sorted(material_pairs.items()):
        wa = struct.unpack_from("<22I", new.materials, a * MATERIAL_SIZE)
        wb = struct.unpack_from("<22I", old.materials, b * MATERIAL_SIZE)
        if new.colours[wa[0]] != old.colours[wb[0]]:
            differences["colour set"] = differences.get("colour set", 0) + 1
        for i in range(1, 22):
            if i >= 2 and (i - 2) % 5 == 4:
                xa, xb = wa[i], wb[i]
                if (xa == 0xFFFFFFFF) != (xb == 0xFFFFFFFF):
                    differences["texture used"] = differences.get("texture used", 0) + 1
                elif xa != 0xFFFFFFFF and new_textures[xa] != old_textures[xb]:
                    differences["texture picture"] = differences.get("texture picture", 0) + 1
            elif wa[i] != wb[i]:
                key = "word %d xor 0x%x" % (i, wa[i] ^ wb[i])
                differences[key] = differences.get(key, 0) + 1
    lines.append("materials %d, differences %s" % (len(material_pairs), differences))
    lines.append("matrices same: %s" % (new.matrices == old.matrices))
    return lines


def main():
    with open(sys.argv[1], "rb") as handle:
        new = convert_v12(read_container(handle.read()))
    with open(sys.argv[2], "rb") as handle:
        old = read_container(handle.read())
    new_textures = [b"".join(t.faces) for t in new.textures]
    old_textures = [b"".join(t.faces) for t in old.textures]
    for pair in sys.argv[3:]:
        a, b = pair.split(":")
        print("object %s = reference object %s" % (a, b))
        for line in compare(new.models[int(a)], new_textures, old.models[int(b)], old_textures):
            print("   " + line)


if __name__ == "__main__":
    main()
