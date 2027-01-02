"""The mode select's one-card list for Scud Race and Daytona (src/extra_menu.cpp ChangeModeSelect), checked without the game.

Reads the player's own frontend.sbn (never written), patches its mode select with pc_menu_patch_probe.exe and runs the
original and the patched script on a small interpreter (smos_vm.py): with the getter at 0 every mode starts as in the
original; with 1 only OutRun Mode is there, and it starts the music select. What other scripts ask this one (the mode,
its text and picture) has to come out the same too. (Normal or Reverse: Test-DirectionMenuPatch.py.)
"""
import argparse
import subprocess
import struct
import tempfile
from pathlib import Path
from smos_bytecode import decode
from smos_vm import Vm

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--probe', type=Path, required=True)
parser.add_argument('--assets', type=Path, required=True, help="the game's assets folder (read only)")
arguments = parser.parse_args()
MODE_SELECT, MANAGER, MUSIC, TUNING = 0x0732D2DF, 0x1C39026A, 0xA6BD9709, 0xE6BC369C
SHOW, PRESSED_A, LEFT, RIGHT = 0x891F3D41, 0x100, 4, 8
package = (arguments.assets/'PL_XB/Scripts/frontend.sbn').read_bytes()
word = lambda b, p: struct.unpack_from('>I', b, p)[0]
row = next(0x28+i*32 for i in range(word(package, 12)) if word(package, 0x28+i*32+16) == MODE_SELECT)
start = row+28+word(package, row+28)
original = package[start:start+word(package, start+8)]
with tempfile.TemporaryDirectory() as folder:
    source, target = Path(folder)/'mode.bin', Path(folder)/'patched.bin'
    source.write_bytes(original)
    subprocess.run([str(arguments.probe.resolve()), str(source), str(target)], check=True, capture_output=True)
    patched = target.read_bytes()


class Screen:
    def __init__(self, script, one):
        self.inbox, self.pressed, self.shown, self.started, self.asked = [], 0, None, [], []
        quiet = lambda *a: 0
        natives = {n: quiet for n in (5, 12, 20, 22, 26, 27, 28, 31, 37, 39, 42, 51, 52, 66)}
        natives |= {3: lambda *a: [0, 0, 0], 41: lambda *a: '', 4: self.send, 6: lambda *a: self.started.append(a), 7: self.messages,
                    47: self.input, 63: lambda i: self.asked.append(i) or one, 68: lambda: False}
        self.vm = Vm(script, natives)

    def messages(self):
        found, self.inbox = self.inbox, []
        return found

    def input(self):
        found, self.pressed = self.pressed, 0
        return found

    def send(self, script, message, value):
        if script == MANAGER and message == 0xDCFB2E31:
            self.shown = value
        if script == MANAGER and message == 0x9848891D:
            right, menu = value
            menu[0] += 1 if right else -1
            assert 0 <= menu[0] < len(menu[4])
        return 0

    def turn(self, pressed=0):
        self.pressed = pressed
        assert self.vm.run()

    def open(self):
        self.inbox = [0, 0, SHOW, 1, 7]
        self.turn()


def exports(script):
    """What another script's call of an exported function runs: name hash -> the instructions from there."""
    begin, table = word(script, 12), word(script, 20)
    code = {i['offset']: i for i in decode(script[begin:begin+word(script, 16)])}
    found = {}
    for i in range(word(script, table)):
        name, at = word(script, table+4+i*8), word(script, table+8+i*8)
        run = []
        while code[at]['opcode'] != 0x1B:
            run.append((code[at]['opcode'], code[at]['operands']))
            at += code[at]['size']
        found[name] = run
    return found


assert len(exports(original)) == 2 and exports(original) == exports(patched), 'exported functions'
for script, one, cards in ((original, 0, 5), (patched, 0, 5), (patched, 1, 1)):
    for wanted in range(cards):
        screen = Screen(script, one)
        screen.turn()
        for _ in range(2):  # opened twice: the list is made anew each time
            screen.open()
            assert len(screen.shown[4]) == cards and screen.shown[0] == 0, screen.shown
            assert [card[1] for card in screen.shown[4]] == [0xF4D0C7B2, 0x2C63BE00, 0xAA2C3543, 0xF4D0C7B2, 0xAA2C3543][:cards]
            for _ in range(6):
                screen.turn(RIGHT)
            assert screen.shown[0] == cards-1
            for _ in range(cards-1-wanted):
                screen.turn(LEFT)
            screen.started.clear()
            screen.turn(PRESSED_A)
            assert [s[0] for s in screen.started] == [TUNING if wanted in (2, 4) else MUSIC], screen.started
        assert screen.asked == ([] if script is original else [1121, 1121])
print('PASS: mode select, five modes as in the original, OutRun Mode alone with the getter at 1; exports unchanged (%d -> %d bytes)'
      % (len(original), len(patched)))
