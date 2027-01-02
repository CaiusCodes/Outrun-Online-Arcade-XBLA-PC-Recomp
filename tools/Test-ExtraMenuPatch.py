"""The main menu's extra course set entries (src/extra_menu.cpp), checked on the original script without the game.

Reads the player's own frontend.sbn (never written, nothing copied out of the temporary folder). The patch is built a second time
here from the decoded instructions, and the original and patched scripts are run on a small interpreter
(smos_vm.py): every entry of every menu, both game variants, must start the same screen as the game's own and
send the right course set first. With --probe the C++ patch must give the same bytes; without it only the
Python copy is checked.
"""
import argparse
import hashlib
import json
import os
import struct
import subprocess
import tempfile
from pathlib import Path
from smos_bytecode import decode
from smos_vm import Vm

ROOT = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--probe', type=Path, default=None, help='pc_menu_patch_probe.exe')
parser.add_argument('--data-root', type=Path, default=ROOT, help='the checkout holding private/assets')
parser.add_argument('--report', type=Path, default=None)
arguments = parser.parse_args()

package = (arguments.data_root/'private/assets/PL_XB/Scripts/frontend.sbn').read_bytes()
original = package[0x2EAC:0x2EAC+2734]
assert hashlib.sha256(original).hexdigest() == '9b48e8ba561300797474149c998210700239d29f4448c378d1f665b4471da672'
word = lambda b, p: struct.unpack_from('>I', b, p)[0]
MENU, SINGLE_PLAYER, MULTIPLAYER = 0x7FE653EA, 0xA711BBFF, 0xD6061DDF
LEADERBOARD, OPTIONS, MESSAGE_BOXES, MANAGER = 0x40CAC580, 0x6B185A6B, 0xC73FD6C0, 0x1C39026A
SHOW, PRESSED_A, LEFT, RIGHT = 0x891F3D41, 0x100, 4, 8
GETTER, FIRST_CARD, SETTER, COURSE_SET = 63, 1122, 64, 1120
ICONS = {1: 0xF4D0C7B2, 2: 0x8613F10A, 3: 0x1D126103}
NAMES = {1: (0xFE504500, 0xFE504501), 2: (0xFE504502, 0xFE504503), 3: (0xFE504504, 0xFE504505)}


def without_achievements(script):
    """frontend_patch.cpp BuildMainMenuScript."""
    b = bytearray(script)

    def skip(begin, end):
        b[begin:end] = b'\x15'+struct.pack('>H', end-begin-3)+b'\x18'*(end-begin-3)
    for begin, end in ((0x93, 0xA6), (0x16E, 0x17F), (0xDE, 0xE3), (0x108, 0x10D), (0x1A6, 0x1AB), (0x1C6, 0x1CB)):
        skip(begin, end)
    for count in (0xCE, 0xF8, 0x122, 0x196, 0x1B6, 0x1D6):
        b[count] -= 1
    for rows in (0x8C0, 0x900, 0x940, 0x978):
        count = b[rows+3]
        b[rows+16+24:rows+16+(count-1)*8] = b[rows+16+32:rows+16+count*8]
        b[rows+3] -= 1
        b[rows+7] -= 1
    return bytes(b)


def array(count):
    return b'\x22\x08\x00'+struct.pack('>I', count)


def push(value):
    return b'\x02'+struct.pack('>I', value)


def with_course_sets(script, sets):
    """AddCourseSets again, from the decoded instructions: every list is found by its contents."""
    if not sets:
        return script
    items = [dict(i, data=script[80+i['offset']:80+i['offset']+i['size']]) for i in decode(script[80:80+word(script, 16)])]
    places = {i['offset']: n for n, i in enumerate(items)}
    before = {}  # instruction number -> bytes placed in front of it
    n = len(sets)

    def entry(first, last, count, added):
        """`added` behind the instruction with literal `first`/after `last`, and the list's closing op_22."""
        starts = [k for k, i in enumerate(items) if i['opcode'] == 2 and int(i['operands'], 16) == first]
        assert len(starts) == 2  # trial, full
        for start, length in zip(starts, count):
            before[start+last] = before.get(start+last, b'')+added
            close = next(k for k in range(start+last, len(items)) if items[k]['data'] == array(length))
            items[close]['data'] = array(length+n)
    entry(0x4C5C85F6, 3, (5, 4), b''.join(push(NAMES[s][0])+push(ICONS[s])+array(2) for s in sets))
    entry(0x89895134, 1, (6, 4), b''.join(push(NAMES[s][0]) for s in sets))
    entry(0xE2D674AB, 1, (6, 4), b''.join(push(NAMES[s][1]) for s in sets))
    table = lambda values: b''.join(bytes((0x51, v)) for v in values)+array(len(values))
    lookups = 0
    for k in range(len(items)-5):
        run = b''.join(i['data'] for i in items[k:k+5])
        if run in (b'\x57\x02\x57\x04\x51\x00\x23\x23', b'\x57\x03\x57\x04\x51\x00\x23\x23'):
            before[k+1] = table([0]+[0]*n+[1, 2, 3, 4])
            before[k+4] = b'\x23'
            lookups += 1
    assert lookups == 4
    # Opened anew: the selected card and its place are the getter's answer, not 0.
    resets = [k for k in range(len(items)-5) if b''.join(i['data'] for i in items[k:k+6]) == bytes.fromhex('510051002801000451005101280100 04'.replace(' ', ''))]
    assert len(resets) == 1
    for k in (resets[0]+1, resets[0]+4):
        before[k] = b'\x18\x52'+struct.pack('>H', FIRST_CARD)+bytes.fromhex('3201003F00000187')
    # In front of the first message after "may it start" (menu_manager C42781A4).
    start = next(k for k, i in enumerate(items) if i['opcode'] == 2 and int(i['operands'], 16) == 0xC42781A4)-1
    send = b'\x52'+struct.pack('>H', COURSE_SET)+table([0]+sets+[0]*4)+bytes.fromhex('57045100232351013203004000000 24A18'.replace(' ', ''))
    while (sum(map(len, before.values()))+len(send)) % 4:
        send += b'\x51\x00\x18'
    before[start] = send
    # New positions: a branch lands on what was placed in front of its target.
    land, at, position = {}, {}, 0
    for k, i in enumerate(items):
        land[k] = position
        position += len(before.get(k, b''))
        at[k] = position
        position += i['size']
    end = position
    code = b''
    for k, i in enumerate(items):
        data = i['data']
        if 'target' in i:
            data = data[:1]+struct.pack('>h', land[places[i['target']]]-(at[k]+i['size']))
        code += before.get(k, b'')+data
    assert len(code) == end
    added = end-word(script, 16)
    result = bytearray(script[:80]+code+script[80+word(script, 16):])
    for field in (8, 16, 20, 24, 44, 52):
        struct.pack_into('>I', result, field, word(script, field)+added)
    debug = word(result, 44)
    struct.pack_into('>I', result, debug, word(result, debug)+added)
    return bytes(result)


class Menu:
    """main_menu running: what it sends to menu_manager and which screen it starts."""
    def __init__(self, script, trial=False):
        self.trial, self.inbox, self.pressed = trial, [], 0
        self.started, self.settings, self.shown, self.log, self.moved = [], [], None, [], []
        self.first_card = 0
        self.vm = Vm(script, {GETTER: self.get,
            4: self.send, 5: lambda *a: None, 6: self.start, 7: self.messages, 47: self.input, 51: lambda *a: None,
            52: lambda *a: None, SETTER: self.set, 66: self.command, 68: lambda: self.trial, 280: lambda: False,
            281: lambda: None})

    def messages(self):
        found, self.inbox = self.inbox, []
        return found

    def input(self):
        found, self.pressed = self.pressed, 0
        return found

    def send(self, script, message, value):
        if script == MANAGER and message == 0xDCFB2E31:
            self.shown = value
        if script == MANAGER and message == 0x9848891D:  # menu_manager moves the selection
            right, menu = value
            count = len(menu[4])
            if right and menu[0] < count-1:
                menu[0], menu[1] = menu[0]+1, min(menu[1]+1, 3)
            elif not right and menu[0] > 0:
                menu[0], menu[1] = menu[0]-1, max(menu[1]-1, 0)
            assert 0 <= menu[0] < count and menu[0]-menu[1] >= 0 and menu[0]-menu[1] <= max(count-4, 0)
        self.log.append(('send', script, message))
        return 0

    def start(self, script, message, value):
        self.started.append((script, message, value))
        self.log.append(('start', script, message, value))

    def set(self, *values):
        self.settings.append(values)
        self.log.append(('set',)+values)

    def get(self, setting):
        assert setting == FIRST_CARD
        return self.first_card

    def command(self, *values):
        self.log.append(('command',)+values)
        return True

    def turn(self, pressed=0):
        self.pressed = pressed
        depth = len(self.vm.stack)
        assert self.vm.run()
        return depth

    def open(self, fresh=1, caller=0):
        # sender's request id 0: nothing waits for an answer
        self.inbox = [0, 0, SHOW, fresh, caller]
        self.turn()

    def choose(self, card):
        while self.shown[0] < card:
            self.turn(RIGHT)
        while self.shown[0] > card:
            self.turn(LEFT)
        self.log.clear()
        self.started.clear()
        self.settings.clear()
        self.turn(PRESSED_A)


base = without_achievements(original)


def probe(script, sets, directory):
    source, destination = directory/'main_menu.bin', directory/f'patched-{"".join(map(str, sets))}.bin'
    source.write_bytes(script)
    environment = dict(os.environ, OUTRUN_PROBE_COURSE_SETS=''.join(map(str, sets)))
    subprocess.run([str(arguments.probe.resolve()), str(source), str(destination)], check=True, env=environment,
                   capture_output=True)
    return destination.read_bytes()


def check(sets):
    script = with_course_sets(base, sets)
    assert len(script) % 4 == len(base) % 4
    assert script[80+word(script, 16):80+word(script, 16)+0x18C] == base[0x890:0x890+0x18C]  # constants
    checked = 0
    for trial in (False, True):
        before, after = Menu(base, trial), Menu(script, trial)
        before.open()
        after.open()
        n = len(sets)
        old, new = before.shown, after.shown
        assert old[:4] == new[:4] and len(old) == len(new) == 7
        for field in (4, 5, 6):  # cards, headings, descriptions
            assert new[field][0] == old[field][0] and new[field][1+n:] == old[field][1:], field
        assert new[4][1:1+n] == [[NAMES[s][0], ICONS[s]] for s in sets]
        assert new[5][1:1+n] == [NAMES[s][0] for s in sets] and new[6][1:1+n] == [NAMES[s][1] for s in sets]
        cards = len(new[4])
        assert cards == (5 if trial else 4)+n
        for card in range(cards):
            source = 0 if card <= n else card-n  # the game's entry it stands for
            before.choose(source)
            after.choose(card)
            own = [e for e in after.log if e[0] != 'set']
            assert own == before.log, (sets, trial, card)
            assert after.started == before.started
            if after.started:
                screen, message, fresh = after.started[0]
                assert screen == [SINGLE_PLAYER, MULTIPLAYER, LEADERBOARD, OPTIONS][source]
                assert (message, fresh) == (SHOW, 1)
                if sets:
                    wanted = sets[card-1] if 1 <= card <= n else 0
                    assert after.settings == [(COURSE_SET, wanted, 1)]
                    assert after.log.index(('set', COURSE_SET, wanted, 1)) < after.log.index(('start', screen, SHOW, 1))
                # Back from that screen: the same entry is still selected, and it can be chosen again.
                for menu in (before, after):
                    menu.open(fresh=0)
                assert after.shown[0] == card
            else:
                assert trial and not after.settings
                before.open(fresh=0)
                after.open(fresh=0)
            assert len(before.vm.stack) == len(after.vm.stack)
            checked += 1
        # A fresh start of the menu (after a race): the card of the set just driven, Single Player without one; from there
        # left, right and A work as from any other card.
        for card in range(n+1):
            after.first_card = card
            after.open()
            assert after.shown[:2] == [card, card]
            for other in (card, 0, cards-1, card):
                after.choose(other)
                if after.started and sets:
                    assert after.settings == [(COURSE_SET, sets[other-1] if 1 <= other <= n else 0, 1)]
                after.open(fresh=0)
                assert after.shown[0] == other
            checked += 1
    return script, checked


report = {'entries_checked': 0, 'probe_compared': 0}
with tempfile.TemporaryDirectory(prefix='extra-menu-') as directory:
    for sets in ([], [1], [2], [3], [1, 2], [2, 3], [1, 2, 3]):
        script, checked = check(sets)
        report['entries_checked'] += checked
        if not sets:
            assert script == base
        if arguments.probe:
            assert probe(original, sets, Path(directory)) == script, sets
            report['probe_compared'] += 1
        report[f'sha256 {sets}'] = hashlib.sha256(script).hexdigest()[:16]
if arguments.report:
    arguments.report.write_text(json.dumps(report, indent=2))
print(json.dumps(report, indent=2))
if not arguments.probe:
    print('Python copy only: give --probe to check the C++ patch.')
