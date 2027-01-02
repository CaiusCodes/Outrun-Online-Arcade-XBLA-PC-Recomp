"""Course script files (Scripts\\bin\\*.bin of the game, SCRIPTDATA.BIN of OutRun 2 on Xbox).

Little-endian container:
    u32 blockCount, u32 linkCount
    linkCount  x { u32 where, u32 target }           pointer at `where` = start of the data + target
    blockCount x { u32 nameHash, u32 count, u32 offset }
    block data, one after the other
All offsets count from the start of the file. The game finds a block by the hash of its upper-case name.

    python course_file.py dump  FILE [BLOCK_NAME ...]
    python course_file.py check FILE [FILE ...]      parse, rebuild from the fields, compare byte for byte
"""
import struct
import sys

COURSE_RECORD = 0x78

# Fields of a course record (30 words). A name of None = always 0 so far and never read by the game.
COURSE_FIELDS = (
    'stage_runtime',     # 0  filled in by the game: id inside the stage definition
    'slot',              # 1  place in the route; exits name a slot
    'depth',             # 2  recomputed by the game (0 = first stage)
    'right_turns',       # 3  low byte recomputed by the game
    'time',              # 4  seconds for this stage; 0 = the mode's own time table
    'stage_ptr',         # 5  filled in by the game
    'branch_ptr',        # 6  filled in by the game
    'stage',             # 7  stage id
    'branch',            # 8  id of the fork / join / goal area behind the stage
    'left_index',        # 9  recomputed from left_slot
    'right_index',       # 10 recomputed from right_slot
    'left_slot',         # 11 next stage on the left, -1 = none
    'right_slot',        # 12 next stage on the right, -1 = none; both -1 = goal
    None, None, None, None, None, None, None, None, None, None, None, None,
    'stage_traffic',     # 25 link to a traffic table, 0 = the stage's own
    'branch_traffic',    # 26 link to a traffic table for the fork, 0 = keep
    None, None,
    'map_cell',          # 29 place on the route map + 1, 0 = the slot number
)


def name_hash(name):
    v = 0
    for c in name.upper().encode('latin-1'):
        v = (v * 131 + (c - 256 if c > 127 else c)) & 0xFFFFFFFF
    return v


class Block:
    def __init__(self, hash_, count, data):
        self.hash, self.count, self.data = hash_, count, bytearray(data)

    @property
    def record_size(self):
        return len(self.data) // self.count if self.count and len(self.data) % self.count == 0 else 0


class CourseFile:
    """blocks: in data order. links: [block index, byte offset in it, target block index], in file order."""

    def __init__(self):
        self.blocks, self.links, self.directory = [], [], None

    @classmethod
    def parse(cls, raw):
        self = cls()
        if len(raw) < 8:
            raise ValueError('file too short')
        nblocks, nlinks = struct.unpack_from('<2I', raw, 0)
        head = 8 + 8 * nlinks + 12 * nblocks
        if head > len(raw):
            raise ValueError('not a course script file')
        links = [struct.unpack_from('<2I', raw, 8 + 8 * i) for i in range(nlinks)]
        directory = [struct.unpack_from('<3I', raw, 8 + 8 * nlinks + 12 * i) for i in range(nblocks)]
        order = sorted(range(nblocks), key=lambda i: directory[i][2])
        starts = [directory[i][2] for i in order]
        if starts and (starts[0] != head or starts[-1] > len(raw)):
            raise ValueError('unexpected block layout')
        for k, i in enumerate(order):
            end = starts[k + 1] if k + 1 < nblocks else len(raw)
            self.blocks.append(Block(directory[i][0], directory[i][1], raw[starts[k]:end]))
        place = {i: k for k, i in enumerate(order)}
        natural = sorted(range(nblocks), key=lambda k: self.blocks[k].hash)
        actual = [place[i] for i in range(nblocks)]
        self.directory = None if actual == natural else actual
        for where, target in links:
            k = max(j for j, s in enumerate(starts) if s <= where)
            if target not in starts:
                raise ValueError('link into the middle of a block at 0x%X' % where)
            self.links.append((k, where - starts[k], starts.index(target)))
            # The stored word is only a copy of the target offset (or 0); keep it as it is.
        return self

    def layout(self):
        pos, out = 8 + 8 * len(self.links) + 12 * len(self.blocks), []
        for b in self.blocks:
            out.append(pos)
            pos += len(b.data)
        return out

    def build(self):
        starts = self.layout()
        out = bytearray(struct.pack('<2I', len(self.blocks), len(self.links)))
        for k, offset, target in self.links:
            out += struct.pack('<2I', starts[k] + offset, starts[target])
        order = self.directory or sorted(range(len(self.blocks)), key=lambda k: self.blocks[k].hash)
        for k in order:
            out += struct.pack('<3I', self.blocks[k].hash, self.blocks[k].count, starts[k])
        for b in self.blocks:
            out += b.data
        return bytes(out)

    def add(self, name, count, data):
        self.blocks.append(Block(name_hash(name), count, data))
        return len(self.blocks) - 1

    def find(self, name):
        h = name_hash(name)
        for k, b in enumerate(self.blocks):
            if b.hash == h:
                return k
        return None

    def links_of(self, k):
        return {offset: target for b, offset, target in self.links if b == k}


def read_course(block):
    if len(block.data) != block.count * COURSE_RECORD:
        raise ValueError('not a course table')
    out = []
    for i in range(block.count):
        words = struct.unpack_from('<30i', block.data, i * COURSE_RECORD)
        rec = {n: w for n, w in zip(COURSE_FIELDS, words) if n}
        rec['other'] = {j: w for j, w in enumerate(words) if COURSE_FIELDS[j] is None and w}
        out.append(rec)
    return out


def write_course(records):
    out = bytearray()
    for r in records:
        other = r.get('other', {})
        out += struct.pack('<30i', *[r.get(n, 0) if n else other.get(j, 0) for j, n in enumerate(COURSE_FIELDS)])
    return out


def check_route(records):
    """The rules the game's loader relies on. Returns the depth of every record."""
    slots = {}
    for i, r in enumerate(records):
        if r['slot'] in slots:
            raise ValueError('slot %d used twice' % r['slot'])
        slots[r['slot']] = i
    depth = {0: 0}
    for i, r in enumerate(records):
        for side in ('left_slot', 'right_slot'):
            nxt = r[side]
            if nxt == -1:
                continue
            if nxt not in slots or nxt <= r['slot']:
                raise ValueError('record %d: exit %d is missing or not behind it' % (i, nxt))
            depth[slots[nxt]] = max(depth.get(slots[nxt], 0), depth.get(i, 0) + 1)
    if len(depth) != len(records):
        raise ValueError('a stage cannot be reached')
    return [depth[i] for i in range(len(records))]


def rebuild(raw):
    """File -> fields -> file."""
    f = CourseFile.parse(raw)
    for b in f.blocks:
        if b.count and len(b.data) == b.count * COURSE_RECORD:
            b.data = write_course(read_course(b))
    return f.build()


def dump(path, names):
    f = CourseFile.parse(open(path, 'rb').read())
    wanted = {name_hash(n): n for n in names}
    for k, b in enumerate(f.blocks):
        if wanted and b.hash not in wanted:
            continue
        print('block %d  %08x %s  records %d  size 0x%X' % (k, b.hash, wanted.get(b.hash, ''), b.count, b.record_size))
        links = f.links_of(k)
        if b.record_size == COURSE_RECORD:
            for i, r in enumerate(read_course(b)):
                shown = ' '.join('%s=%d' % (n, r[n]) for n in COURSE_FIELDS if n and r[n])
                linked = ' '.join('w%d->block %d' % ((o - i * COURSE_RECORD) // 4, t) for o, t in links.items()
                                  if i * COURSE_RECORD <= o < (i + 1) * COURSE_RECORD)
                print('  %2d %s %s %s' % (i, shown, linked, r['other'] or ''))
        else:
            step = b.record_size or 16
            for i in range(0, min(len(b.data), step * 32), step):
                print('   ', bytes(b.data[i:i + step]).hex(' ', 4))
            for o, t in links.items():
                print('    link +0x%X -> block %d' % (o, t))


def main(args):
    if len(args) >= 2 and args[0] == 'dump':
        dump(args[1], args[2:])
        return 0
    if len(args) >= 2 and args[0] == 'check':
        bad = 0
        for path in args[1:]:
            raw = open(path, 'rb').read()
            try:
                same = rebuild(raw) == raw
                note = 'identical' if same else 'DIFFERENT'
            except ValueError as e:
                same, note = False, 'not read: %s' % e
            bad += not same
            print('%-10s %6d bytes  %s' % (note, len(raw), path))
        return 1 if bad else 0
    print(__doc__)
    return 2


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
