"""Makes the Scud Race and Daytona course files from the player's own OutRun 2 (Xbox) files.

    python build_routes.py --script SCRIPTDATA.BIN --stages CSCDATA.BIN [--exe default.xbe] --out FOLDER [--joins]
    python build_routes.py --show FILE

Writes csc_data_scud.bin and csc_data_daytona.bin. Nothing from the player's files is kept in this script.
The container is the game's own (course_file.py), so the game's loader can read the course table by the names it
builds itself: file "csc_data_<set>", block "csc_data_<set>_course".

Between two stages lies one of the game's own OutRun 2 forks, both sides leading to the same next stage, and after the
last stage the game's own goal (src/extra_routes.cpp reads the rest). --joins names OutRun 2's straight joins 1N and 1Q
instead, with only the exit OutRun 2 uses and no road after the last stage; the game code for that is not written.

Blocks (NAME = csc_data_<set>):
    NAME_course   one 0x78-byte course record per stage, in driving order
    NAME_stages   one STAGE record per stage, same order: values for the stage definition the course record names
    NAME_joins    one JOIN record per fork definition used
    NAME_lanes_<code>   { u32 section, u32 lanes, f32 lane width }, linked from stages and joins
    NAME_ranges_<code>  { i16 first section, i16 last section }, linked from stages (only with --exe)
Words are little-endian. The game turns links into pointers when it loads the file; other words outside the course
table must be byte-swapped by whoever reads them.
"""
import argparse
import os
import struct
import sys

from course_file import CourseFile, check_route, read_course, write_course

# Definitions of the game that the new stages borrow. The game has special code for many stage ids; these have none.
STAGE_IDS = {'scud': (1, 2, 3, 4), 'daytona': (5, 6, 8)}
# Fork ids are only looked up while a course file loads, so the caller can put its own definitions there for that call.
FIRST_JOIN_ID = 67
GOAL_SLOTS = {'scud': 10, 'daytona': 14}    # the ending is picked by goal slot - 10, so it must be 10-14
GOAL_FORKS = {'scud': 10, 'daytona': 13}    # what csc_data_2.bin has for these slots; other stages: fork = stage id

SETS = {'scud': ('ScudCourse', 'OutrunTimes_SCUD'), 'daytona': ('DaytonaCourse', 'OutrunTimes_DAYTONA')}

XBOX_COURSE_RECORD = 0x34
STAGE = struct.Struct('<2I4sI6f4I2I2I2I')
STAGE_FIELDS = ('stage', 'source', 'code', 'sections', 'x', 'y', 'z', 'rx', 'ry', 'rz', 'def_3c', 'def_5c', 'split1',
                'split2', 'lanes', 'lane_count', 'ranges', 'range_count', 'has_objects', 'has_env')
JOIN = struct.Struct('<2I4s2I12f2I')
JOIN_FIELDS = ('branch', 'source', 'code', 'sections', 'has_model', 'lx', 'ly', 'lz', 'lrx', 'lry', 'lrz', 'rx', 'ry',
               'rz', 'rrx', 'rry', 'rrz', 'lanes', 'lane_count')
LANES_AT, RANGES_AT, JOIN_LANES_AT = 14 * 4, 16 * 4, 17 * 4


class XboxStages:
    """CSCDATA.BIN: { stage table, stage count, fork table, fork count }, tables of record offsets.
    Offsets inside a record count from the record."""

    def __init__(self, raw):
        self.raw = raw
        at, n, bat, bn = struct.unpack_from('<4I', raw, 0)
        if at != 16 or not 0 < n < 200 or not 0 < bn < 200 or bat + 4 * bn > len(raw):
            raise ValueError('not an OutRun 2 stage file')
        self.stages = struct.unpack_from('<%dI' % n, raw, at)
        self.forks = struct.unpack_from('<%dI' % bn, raw, bat)

    def words(self, record, n=60):
        return struct.unpack_from('<%dI' % n, self.raw, record)

    def text(self, record, offset):
        if not offset:
            return ''
        return self.raw[record + offset:self.raw.index(b'\0', record + offset)].decode('ascii')

    def floats(self, record, word, n):
        return struct.unpack_from('<%df' % n, self.raw, record + 4 * word)

    def lanes(self, record, offset):
        """{ u16 section, u16 lanes, f32 lane width, u32 0 } until section 0xFFFF."""
        out, at = [], record + offset
        while offset and len(out) < 256:
            section, lanes, width = struct.unpack_from('<2Hf', self.raw, at)
            out.append((section, lanes, width))
            if section == 0xFFFF:
                return out
            at += 12
        if offset:
            raise ValueError('lane table without an end')
        return out


def code_of(coli_name, prefix):
    if not coli_name.startswith(prefix):
        raise ValueError('unexpected collision name %r' % coli_name)
    return coli_name[len(prefix):].split('_')[0]


def find_ranges(exe, stages):
    """default.xbe has a table of up to 16 section ranges per stage, closed by (-1, -1), 0x40 bytes a stage. Its
    place is not fixed, so it is found by its shape: every stage of CSCDATA.BIN must have ranges that fit its
    length. Returns { stage number: ranges }, or None if there is no such table or more than one."""
    length = {}
    for rec in stages.stages:
        w = stages.words(rec)
        length[w[0]] = max(length.get(w[0], 0), w[48] & 0xFFFF)

    def row(at):
        v = struct.unpack_from('<32h', exe, at)
        pairs = list(zip(v[::2], v[1::2]))
        return pairs[:pairs.index((-1, -1))] if (-1, -1) in pairs else []

    def fits(ranges, i):
        return all(0 <= a < b <= length[i] for a, b in ranges)

    # A few rows of the real table hold a range that does not fit its stage, so three quarters are enough.
    first, last = min(length), max(length)
    found, end = [], struct.pack('<2h', -1, -1)
    at = exe.find(end)
    while at >= 0:
        for start in range(at - 0x3C, at, 4):
            if start < 0 or start + 0x40 * (last - first + 1) > len(exe):
                continue
            rows, good = {}, 0
            for i in sorted(length):
                rows[i] = row(start + 0x40 * (i - first))
                if not rows[i]:
                    break
                good += fits(rows[i], i)
            else:
                if good * 4 >= len(length) * 3:
                    found.append(rows)
        at = exe.find(end, at + 4)
    if len(found) != 1:
        return None
    return {i: [r for r in rows if fits([r], i)] for i, rows in found[0].items()}


def build(set_name, script, stages, exe, own_joins=False):
    course_name, times_name = SETS[set_name]
    k, t = script.find(course_name), script.find(times_name)
    if k is None or t is None:
        raise ValueError('%s or %s is missing' % (course_name, times_name))
    course = script.blocks[k]
    if course.record_size != XBOX_COURSE_RECORD:
        raise ValueError('unexpected record size in ' + course_name)
    rows = [struct.unpack_from('<13i', course.data, i * XBOX_COURSE_RECORD) for i in range(course.count)]
    times = struct.unpack_from('<%di' % (len(script.blocks[t].data) // 4), script.blocks[t].data)
    ids = STAGE_IDS[set_name]
    if len(rows) != len(ids):
        raise ValueError('%s has %d stages' % (course_name, len(rows)))

    # OutRun 2 records name their exits by record number; the game wants slots of its route pyramid, where depth d
    # starts at d * (d + 1) / 2 and a right exit moves one column.
    slots, cells, column = [], [], 0
    for depth, r in enumerate(rows):
        if any(x not in (-1, depth + 1) for x in r[6:8]) or (r[6] == r[7]) != (depth == len(rows) - 1):
            raise ValueError('%s is not one line of stages' % course_name)
        cells.append(depth * (depth + 1) // 2 + column)
        slots.append(cells[-1] if depth < len(rows) - 1 else GOAL_SLOTS[set_name])
        column += r[7] != -1

    joins, records = {}, []
    for i, r in enumerate(rows):
        if r[5] not in joins:
            joins[r[5]] = FIRST_JOIN_ID + len(joins)
        left, right = (slots[x] if x != -1 else -1 for x in r[6:8])
        fork = joins[r[5]]
        if not own_joins:
            left = right = max(left, right)
            fork = ids[i] if i < len(rows) - 1 else GOAL_FORKS[set_name]
        records.append({'slot': slots[i], 'time': times[i], 'stage': ids[i], 'branch': fork,
                        'left_index': -1, 'right_index': -1, 'left_slot': left, 'right_slot': right,
                        'map_cell': cells[i] + 1 if cells[i] != slots[i] else 0})
        if not 0 < times[i] < 600:
            raise ValueError('time %d of stage %d' % (times[i], i))
    if check_route(records) != list(range(len(rows))):
        raise ValueError('the course is not one line')

    ranges = find_ranges(exe, stages) if exe else None
    if exe and ranges is None:
        print('note: no section ranges found in the exe', file=sys.stderr)

    out, name = CourseFile(), 'csc_data_' + set_name
    out.add(name + '_course', len(records), write_course(records))
    sk = out.add(name + '_stages', len(rows), b'')
    jk = out.add(name + '_joins', len(joins), b'')

    def add_lanes(rec, offset, tag):
        lanes = stages.lanes(rec, offset)
        return (out.add('%s_lanes_%s' % (name, tag), len(lanes), b''.join(struct.pack('<2If', *x) for x in lanes)),
                len(lanes)) if lanes else (None, 0)

    for i, r in enumerate(rows):
        rec = stages.stages[r[4]]
        w = stages.words(rec)
        code = code_of(stages.text(rec, w[3]), 'coli_CS_')
        n = w[48] & 0xFFFF
        lane_block, lane_count = add_lanes(rec, w[46], code)
        range_block, range_count = None, 0
        if ranges:
            range_count = len(ranges[w[0]])
            range_block = out.add('%s_ranges_%s' % (name, code), range_count,
                                  b''.join(struct.pack('<2h', *x) for x in ranges[w[0]]))
        at = len(out.blocks[sk].data)
        none = w[4]     # the file number that means "no file"
        out.blocks[sk].data += STAGE.pack(ids[i], r[4], code.encode(), n, *stages.floats(rec, 55, 6), w[17],
                                          (w[27] & 0xFFFF) << 16 | w[27] >> 16, n * 36 // 100, n * 72 // 100, 0,
                                          lane_count, 0, range_count, w[14] != none, w[29] != none)
        if lane_block is not None:
            out.links.append([sk, at + LANES_AT, lane_block])
        if range_block is not None:
            out.links.append([sk, at + RANGES_AT, range_block])

    for source, branch in joins.items():
        rec = stages.forks[source]
        w = stages.words(rec, 61)
        n = w[48] & 0xFFFF
        # A goal area has no road model of its own: its number is the "no file" one, like the objects of stage 6B on.
        model = w[1] != w[14]
        code = code_of(stages.text(rec, w[3]), 'coli_BK_') if model else ''
        lane_block, lane_count = add_lanes(rec, w[46], code) if model else (None, 0)
        at = len(out.blocks[jk].data)
        out.blocks[jk].data += JOIN.pack(branch, source, code.encode(), n, model, *stages.floats(rec, 49, 12), 0,
                                         lane_count)
        if lane_block is not None:
            out.links.append([jk, at + JOIN_LANES_AT, lane_block])
    return out


def show(path):
    f = CourseFile.parse(open(path, 'rb').read())
    for i, r in enumerate(read_course(f.blocks[0])):
        print('stage', i, {n: v for n, v in r.items() if v})
    for k, layout, fields in ((1, STAGE, STAGE_FIELDS), (2, JOIN, JOIN_FIELDS)):
        links, data = f.links_of(k), bytes(f.blocks[k].data)
        for i in range(f.blocks[k].count):
            row = dict(zip(fields, layout.unpack_from(data, i * layout.size)))
            print({n: (v.rstrip(b'\0').decode() if isinstance(v, bytes) else round(v, 4) if isinstance(v, float) else v)
                   for n, v in row.items()})
            for field, fmt in (('lanes', '<2If'), ('ranges', '<2h')):
                if field in fields:
                    target = links.get(i * layout.size + 4 * index_of(layout, fields, field))
                    if target is not None:
                        b = f.blocks[target]
                        print('   ', field, [tuple(round(x, 2) for x in v) for v in struct.iter_unpack(fmt, b.data)])


def index_of(layout, fields, field):
    return {'lanes': (LANES_AT if layout is STAGE else JOIN_LANES_AT) // 4, 'ranges': RANGES_AT // 4}[field]


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--script')
    ap.add_argument('--stages')
    ap.add_argument('--exe')
    ap.add_argument('--out')
    ap.add_argument('--joins', action='store_true')
    ap.add_argument('--show')
    a = ap.parse_args()
    if a.show:
        show(a.show)
        return 0
    if not (a.script and a.stages and a.out):
        ap.error('--script, --stages and --out are needed')
    script = CourseFile.parse(open(a.script, 'rb').read())
    stages = XboxStages(open(a.stages, 'rb').read())
    exe = open(a.exe, 'rb').read() if a.exe else None
    os.makedirs(a.out, exist_ok=True)
    for set_name in SETS:
        raw = build(set_name, script, stages, exe, a.joins).build()
        if CourseFile.parse(raw).build() != raw:
            raise ValueError('the new file does not read back')
        path = os.path.join(a.out, 'csc_data_%s.bin' % set_name)
        with open(path, 'wb') as f:
            f.write(raw)
        print('%s  %d bytes' % (path, len(raw)))
    return 0


if __name__ == '__main__':
    sys.exit(main())
