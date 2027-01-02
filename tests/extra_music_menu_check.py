"""The music select with extra music (src/extra_music_menu.cpp), checked on the original script without the game.

Reads the player's own frontend.sbn (never written). The patch is built a second time here, and the original and
patched scripts are run on the small interpreter tools/smos_vm.py: every row must preview, show, announce and start the
right thing, and the game's own eight rows must do exactly what they did. With --test (extra_music_test) the C++
patch must give the same bytes; without it only the Python copy is checked.
"""
import argparse
import hashlib
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--data-root', type=Path, default=ROOT, help='the checkout holding private/assets')
parser.add_argument('--tools', type=Path, default=ROOT/'tools', help='the folder of smos_vm.py and smos_bytecode.py')
parser.add_argument('--test', type=Path, default=None, help='extra_music_test(.exe)')
arguments = parser.parse_args()
sys.path.insert(0, str(arguments.tools))
from smos_bytecode import decode  # noqa: E402
from smos_vm import Vm  # noqa: E402

word = lambda b, p: struct.unpack_from('>I', b, p)[0]
package = (arguments.data_root/'private/assets/PL_XB/Scripts/frontend.sbn').read_bytes()
HASH, SIZE = 0xA6BD9709, 2796
rows = [0x28+i*32 for i in range(word(package, 12))]
at = next(r+28+word(package, r+28) for r in rows if word(package, r+16) == HASH)
original = package[at:at+SIZE]
assert hashlib.sha256(original).hexdigest() == '582a0e4d04a48e6d0b134327ec0ed077e91c5990e43613b2c6be8e9a14d08a38'

SONG = {9: 0, 10: 1, 11: 2, 16: 0, 17: 1, 18: 2, 19: 3, 24: 4, 25: 5, 26: 6, 27: 5}  # track -> the song it is a version of
RANDOM, CODE = 7, 64
TITLE = lambda track: 0xFE504520+track-7 if track < 28 else 0xFE5045A0+track-28  # (28 on: only on OutRun 2's disc)
OWN_TITLES = [0x3B20DC3B, 0xA97EA1A3, 0x0BA116B3, 0x4AE18F0F, 0xF8843C01, 0x0781A24B, 0x9B683EA8, 0xDDC91E29]
PICTURES = [0x61A5AE13, 0x4531834E, 0x4E63F78C, 0x64B787C3, 0x0A270D79, 0x6C8CFF2A, 0xF1E542C9, 0x7C31D84E]
OWN_PICTURE = lambda track: 0xFE5045C0+track-7  # a picture we draw: the added song's own name
LIST_SETTING = 1124
MANAGER, SHOW, OPENED = 0x1C39026A, 0x891F3D41, 0xDCFB2E31
LEFT, RIGHT, A, B = 4, 8, 0x100, 0x200
PICTURE = 0x9806396D


def array(count):
    return b'\x22\x08\x00'+struct.pack('>I', count)


def lists_of(tracks):
    """The three lists, by what is played: the game's own courses, OutRun 2's, Scud Race and Daytona."""
    disc = [28, 29, 9, 10, 11, 16, 17, 18, 19, 24, 25, 26, 27]  # the songs on OutRun 2's disc, in the menu's order
    seven = list(range(7))
    return [seven+tracks, tracks+seven, [t for t in disc if t in tracks]+[t for t in tracks if t not in disc]+seven]


def patched(script, lists):
    """AddMusicRows again, from the decoded instructions."""
    items = [dict(i, data=script[80+i['offset']:80+i['offset']+i['size']]) for i in decode(script[80:80+word(script, 16)])]
    places = {i['offset']: n for n, i in enumerate(items)}
    before = {}
    push = lambda v: b'\x02'+struct.pack('>I', v)
    table = lambda values: b''.join(bytes((0x51, v)) for v in values)+array(len(values))
    find = lambda data, start=0: next(k for k in range(start, len(items)) if items[k]['data'] == data)
    # The eight rows as they are, and the closing of their array and of the list itself.
    firsts = [find(push(title)) for title in OWN_TITLES]
    close = find(array(8), firsts[-1])
    own_rows = [b''.join(i['data'] for i in items[k:end]) for k, end in zip(firsts, [*firsts[1:], close])]

    def arrays(songs):
        rows = [own_rows[t] if t < 7 else push(TITLE(t))+bytes.fromhex('021C64663C5101')+array(3) for t in songs]
        codes = [t if t < 7 else CODE+t for t in songs]
        pictures = [PICTURES[t] if t < 7 else OWN_PICTURE(t) for t in songs]
        said = [43+SONG.get(t, t) if t < 7 or t in SONG else 0 for t in songs]
        return (b''.join([*rows, own_rows[7]])+array(len(rows)+1), table([*codes, RANDOM]),
                b''.join(map(push, [*pictures, PICTURES[7]]))+array(len(rows)+1), table([*said, 50]))
    made = [arrays(songs) for songs in lists]
    for k in range(firsts[0], close+1):
        items[k]['data'] = b''
    items[firsts[0]]['data'] = made[0][0]
    whole = find(array(7), close)
    items[whole]['data'] = b''.join(made[0][1:])+array(10)
    # Where it opens and the choice goes back to the top, `51 00 51 00 28 01 00 00`: the list for what is played.
    store = lambda field: bytes((0x51, field, 0x28, 1, 0, 0))
    top = b'\x51\x00\x51\x00\x28\x01\x00\x00'
    opened = next(k for k in range(whole, len(items)) if b''.join(i['data'] for i in items[k:k+3]) == top)
    code = b''
    for number in reversed(range(len(made))):
        one = b''.join(data+store(field) for field, data in zip((4, 7, 8, 9), made[number]))
        if not code:
            code = one
            continue
        one += b'\x15'+struct.pack('>H', len(code))
        code = (b'\x52'+struct.pack('>H', LIST_SETTING)+bytes.fromhex('3201003F00000001')+bytes((0x51, number, 0x4A, 0x14)) +
                struct.pack('>H', len(one))+one+code)
    before[opened] = code
    # The chosen row (57 00 51 00 23) as a number: after `51 54` a preview, after `58 01` a picture, alone before
    # `51 01 57 03` the race's music, and in the announcement's sum.
    chosen = b'\x57\x00\x51\x00\x23'
    value = lambda field: bytes((0x57, 0, 0x51, field, 0x23))+chosen+b'\x23'
    seen = []
    for k in range(whole, len(items)-3):
        if b''.join(i['data'] for i in items[k:k+3]) != chosen:
            continue
        previous, following = items[k-1]['data'], b''.join(i['data'] for i in items[k+3:k+5])
        kind = ('preview' if previous == b'\x51\x54' else 'picture' if previous == b'\x58\x01' else
                'race' if following == b'\x51\x01\x57\x03' else 'announce' if previous == b'\x51\x2b' else None)
        if kind in ('preview', 'race'):
            items[k]['data'], items[k+1]['data'], items[k+2]['data'] = value(7), b'', b''
        elif kind == 'picture':
            assert items[k+3]['data'] == b'\x23'
            items[k-1]['data'] = value(8)
            for n in range(k, k+4):
                items[n]['data'] = b''
        elif kind == 'announce':
            assert items[k-2]['data'] == b'\x51\x57' and items[k+3]['data'] == b'\x42' and items[k+5]['data'] == b'\x18'
            call = items[k+4]['data']
            items[k-2]['data'] = value(9)+b'\x07\x01'+b'\x14\x00\x0d'+b'\x51\x57\x07\x02'+call+b'\x18'+b'\x18'
            for n in range(k-1, k+6):
                items[n]['data'] = b''
            announce = k-2
        if kind:
            seen.append(kind)
    assert sorted(seen) == ['announce', 'picture', 'picture', 'preview', 'preview', 'race']
    while (sum(map(len, before.values()))+sum(len(i['data']) for i in items)-word(script, 16)) % 4:
        items[announce]['data'] += b'\x51\x00\x18'
    land, start, position = {}, {}, 0
    for k, i in enumerate(items):
        land[k] = position
        position += len(before.get(k, b''))
        start[k] = position
        position += len(i['data'])
    code = b''
    for k, i in enumerate(items):
        data = i['data']
        if 'target' in i and data:
            data = data[:1]+struct.pack('>h', land[places[i['target']]]-(start[k]+i['size']))
        code += before.get(k, b'')+data
    added = len(code)-word(script, 16)
    result = bytearray(script[:80]+code+script[80+word(script, 16):])
    for field in (8, 16, 20, 24, 44, 52):
        struct.pack_into('>I', result, field, word(script, field)+added)
    debug = word(result, 44)
    struct.pack_into('>I', result, debug, word(result, debug)+added)
    return bytes(result)


class Menu:
    """singleplayer_music running, with a stand-in for the menu manager and the game's commands."""
    def __init__(self, script, chosen=0):
        self.inbox, self.pressed, self.list, self.chosen = [], 0, None, chosen
        self.commands, self.pictures = [], []
        nothing = lambda *a: None
        self.vm = Vm(script, {
            3: lambda *a: [1, 2, 3], 4: self.send, 5: nothing, 6: nothing, 7: self.messages, 11: nothing, 12: nothing,
            20: nothing, 22: nothing, 31: self.sprite, 37: lambda n: '', 39: nothing, 41: lambda *a: '', 42: nothing,
            47: self.input, 51: nothing, 52: nothing, 63: self.setting, 66: self.command, 68: lambda: False})

    def setting(self, name):
        assert name == LIST_SETTING
        return self.chosen

    def messages(self):
        found, self.last = self.inbox, self.inbox
        return found

    def input(self):
        return self.pressed

    def send(self, script, message, value):
        if script & 0xFFFFFFFF == MANAGER:
            if message & 0xFFFFFFFF == OPENED:
                self.list = value
            elif message & 0xFFFFFFFF == 0x9848891D:
                value[1][0] += 1 if value[0] else -1
        return 0

    def sprite(self, place, picture):
        if place & 0xFFFFFFFF == PICTURE:
            self.pictures.append(picture & 0xFFFFFFFF)

    def command(self, *values):
        self.commands.append(values)
        return 0

    def step(self, pressed=0, message=None):
        self.pressed, self.inbox = pressed, message or []
        assert self.vm.run()

    def open(self, forward=1):
        self.step(message=[0, 0, SHOW, forward, 0x0732D2DF])
        return self


def tour(script, count, chosen=0):
    """Every row: what moving to it previews and shows, and what A does there."""
    result = []
    for row in range(count):
        menu = Menu(script, chosen).open()
        for _ in range(row):
            menu.step(RIGHT)
        menu.step(RIGHT if row == count-1 else 0)  # (past the end stays put)
        assert menu.list[0] == row and len(menu.list[4]) == count
        previews = [c[1] for c in menu.commands if c[0] == 84]
        assert len(previews) == len(menu.pictures) == row+1
        menu.commands.clear()
        menu.step(A)
        assert menu.vm.pool is not None
        said = [c[1] for c in menu.commands if c[0] == 87]
        race = [c for c in menu.commands if c[0] == 81]
        assert len(race) == 1
        result.append((menu.list[4][row][0] & 0xFFFFFFFF, previews[-1], menu.pictures[-1], said, race[0][6],
                       menu.list[4][row][2:]))
        depth = len(menu.vm.stack)
        menu.step()
        assert len(menu.vm.stack) == depth  # nothing left behind
    return result


own = tour(original, 8)
assert [r[0] for r in own] == OWN_TITLES and [r[2] for r in own] == PICTURES
assert [r[1] for r in own] == list(range(8)) and [r[4] for r in own] == list(range(8))
assert [r[3] for r in own] == [[43+r] for r in range(8)]
every = list(range(7, 30))
coast, disc = list(range(7, 28)), [9, 10, 11, 16, 17, 18, 19, 24, 25, 26, 27, 28, 29]
for tracks in ([7], [27], [29], [7, 9], [8, 12, 26], [9, 27, 28, 29], every[:4], coast, disc, every):
    lists = lists_of(tracks)
    assert lists[1][0] == tracks[0] and (lists[2][0] == 28 or 28 not in tracks)
    script = patched(original, lists)
    assert len(script) % 4 == 0 and word(script, 8) == len(script)

    def expected(track):
        song = SONG.get(track)
        return own[track] if track < 7 else (TITLE(track), CODE+track, OWN_PICTURE(track),
                                             [43+song] if song is not None else [], CODE+track, [1])
    for chosen, songs in enumerate(lists):
        assert sorted(songs) == [*range(7), *tracks]
        assert tour(script, 8+len(tracks), chosen) == [*map(expected, songs), own[7]], (chosen, songs)
    # One session, other courses each time it opens: that list, on its first song. Back from the screen behind it: as left.
    menu = Menu(script).open()
    for chosen in (0, 1, 2, 2, 1, 0, 2, 0):
        menu.step(RIGHT)
        menu.chosen = chosen
        depth = len(menu.vm.stack)
        menu.open()
        assert len(menu.vm.stack) == depth and menu.list[0] == 0 and len(menu.list[4]) == 8+len(tracks)
        first = expected(lists[chosen][0])
        assert (menu.pictures[-1], menu.commands[-1]) == (first[2], (84, first[1])) or (84, first[1]) in menu.commands[-3:]
        menu.step(RIGHT)
        menu.step(RIGHT)
        menu.open(forward=0)
        third = expected(lists[chosen][2])
        assert menu.list[0] == 2 and menu.pictures[-1] == third[2] and len(menu.vm.stack) == depth
    for row in range(8+len(tracks)):  # all the way right and back
        menu.step(RIGHT)
    for row in range(6+len(tracks), -1, -1):
        menu.step(LEFT)
        assert menu.list[0] == row and menu.pictures[-1] == expected(lists[0][row])[2]
    back = Menu(script, 2).open()
    back.step(RIGHT)
    back.step(B)
    assert (84, -1) in back.commands
    if arguments.test:
        with tempfile.TemporaryDirectory() as folder:
            source, target = Path(folder)/'in.bin', Path(folder)/'out.bin'
            source.write_bytes(original)
            subprocess.run([arguments.test, '--patch', source, target, *map(str, tracks)], check=True)
            assert target.read_bytes() == script, 'the C++ patch gives other bytes'
print("PASS: music select, 1 to 23 extra rows, for the game's own courses, OutRun 2's and the other two games': each game's "
      'songs first; row, preview, picture, announcement and race music of every song right in every list'
      + ('; C++ bytes equal' if arguments.test else ' (Python copy only)'))
