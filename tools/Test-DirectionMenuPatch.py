"""Normal or Reverse between the mode and the music (src/extra_menu.cpp ChangeModeSelect, AddDirection), checked without the game.

Reads the player's own frontend.sbn (never written), patches the main menu, the mode select and the car setting with
pc_menu_patch_probe.exe and runs them with the game's music select on a small interpreter (smos_vm.py), from the main menu to
the race: every combination of added course sets and reverse stages, every mode, both directions, Back at every step, the
next race, and the trial. What pc_menu.cpp answers is done again here; the modes come from src/extra_menu.h.
"""
import argparse
import os
import re
import struct
import subprocess
import tempfile
from pathlib import Path
from smos_vm import Vm

ROOT = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--probe', type=Path, required=True, help='pc_menu_patch_probe.exe')
parser.add_argument('--data-root', type=Path, default=ROOT, help='the checkout holding private/assets')
arguments = parser.parse_args()

MENU, MODES, BOX, MUSIC = 0x7FE653EA, 0x0732D2DF, 0xE6BC369C, 0xA6BD9709
CAR, TRANSMISSION, MANAGER, MULTIPLAYER = 0xA711BBFF, 0xBF7B11E0, 0x1C39026A, 0xD6061DDF
SHOW, CARD, INDEX = 0x891F3D41, 0xCFDAAD29, {MODES: 0x29FF80A7, BOX: 0xB3D4DE6A}
A, B, LEFT, RIGHT = 0x100, 0x200, 4, 8
COURSE_SET, ONE_MODE, FIRST_CARD, ASK, DIRECTION, MIRROR = 1120, 1121, 1122, 1150, 1151, 1152
HEADER, REVERSE, ABOUT, MIRRORED, NORMAL, TUNED = 0xFE504580, 0xFE504581, 0xFE504582, 0xFE504583, 0x2C2F7AAF, 0x9AA5B968
GREEN, RED, CAR_SETTING = 0x4BDE5BC7, 0xBF1A549A, 0x8CB26DE8
header = (ROOT/'src/extra_menu.h').read_text(encoding='utf-8')
IN_REVERSE = {int(m) for m in re.findall(r'mode == (\d)', re.search(r'ModeHasReverse\(uint32_t mode\) \{(.*?)\}', header)[1])}
assert IN_REVERSE and not IN_REVERSE & {2, 4}

word = lambda b, p: struct.unpack_from('>I', b, p)[0]
package = (arguments.data_root/'private/assets/PL_XB/Scripts/frontend.sbn').read_bytes()
originals = {}
for i in range(word(package, 12)):
    row = 0x28+i*32
    start = row+28+word(package, row+28)
    originals[word(package, row+16)] = package[start:start+word(package, start+8)]


def probe(script, **environment):
    with tempfile.TemporaryDirectory(prefix='direction-') as folder:
        source, target = Path(folder)/'script.bin', Path(folder)/'patched.bin'
        source.write_bytes(originals[script])
        subprocess.run([str(arguments.probe.resolve()), str(source), str(target)], check=True, capture_output=True,
                       env=dict(os.environ, **environment))
        return target.read_bytes()


class Game:
    """The screens from the main menu to the race, and pc_menu.cpp's part."""
    def __init__(self, sets, reverse, trial=False):
        self.sets, self.available, self.trial = sets, reverse, trial
        self.set, self.reverse, self.ask, self.race = 0, False, False, None
        limit, direction = bool({2, 3} & set(sets)), bool(reverse)
        scripts = {m: originals[m] for m in (MENU, MODES, BOX, MUSIC)}
        scripts[MENU] = probe(MENU, OUTRUN_PROBE_COURSE_SETS=''.join(map(str, sets)), **({'OUTRUN_PROBE_SEND': '1'} if sets or reverse else {}))
        if limit or direction:
            scripts[MODES] = probe(MODES, OUTRUN_PROBE_MODES=' '.join(['limit']*limit+['direction']*direction))
        if direction:
            scripts[BOX] = probe(BOX)
        self.inbox, self.pressed, self.shown, self.on = {s: [] for s in scripts}, 0, {}, None
        self.texts, self.pictures, self.voices, self.log = {}, {}, [], []
        self.vm = {s: Vm(script, self.natives(s)) for s, script in scripts.items()}
        for vm in self.vm.values():
            assert vm.run()
        self.start(None, MENU, SHOW, 1)

    def natives(self, me):
        quiet = lambda *a: 0
        found = {n: quiet for n in (5, 11, 12, 20, 22, 26, 27, 28, 37, 39, 42, 51, 52, 280, 281)}

        def note(native, function):
            def noted(*a):
                if native not in (7, 47):
                    self.log.append((native,)+tuple(repr(x) for x in a))
                return function(*a)
            return noted
        return {n: note(n, f) for n, f in (found | {
            3: lambda script, name: self.ask_script(script, name), 4: lambda *a: self.send(me, *a), 6: lambda *a: self.start(me, *a),
            7: lambda *a: self.messages(me), 30: self.texts.__setitem__, 31: self.pictures.__setitem__, 41: lambda a, text: str(text),
            42: lambda buffer, text: 0, 47: self.input, 63: self.get, 64: self.put, 66: self.command,
            68: lambda: self.trial}).items()}

    def ask_script(self, script, name):
        if script in self.vm:
            return self.vm[script].call(name)
        return [0x111, 0x222, 0x333] if name == CARD else 5

    def start(self, sender, script, message, fresh):
        if message == SHOW:  # (the main menu also starts the signed-in player's card, with another message)
            self.on = script
        if script in self.vm:
            self.inbox[script] += [0, 0, message, fresh, sender]

    def messages(self, me):
        found, self.inbox[me] = self.inbox[me], []
        return found

    def input(self):
        found, self.pressed = self.pressed, 0
        return found

    def send(self, me, script, message, value):
        if script == MANAGER and message == 0xDCFB2E31:
            self.shown[me] = value
        if script == MANAGER and message == 0x9848891D:
            right, menu = value
            menu[0] += 1 if right else -1
            menu[1] = max(0, min(3, menu[1]+(1 if right else -1)))
        return 0

    def get(self, setting):  # pc_menu.cpp sub_82192DA0
        return {ONE_MODE: int(self.set in (2, 3)), ASK: int(self.ask),
                FIRST_CARD: self.sets.index(self.set)+1 if self.set in self.sets else 0}[setting]

    def put(self, setting, value, commit):  # pc_menu.cpp sub_82193418
        assert commit == 1
        if setting == COURSE_SET:
            self.set, self.reverse = value, False
        elif setting == ASK:
            self.ask, self.reverse = self.set in self.available and value in IN_REVERSE, False
        elif setting == MIRROR:
            assert self.ask and value == 0x222  # (the car's picture)
        else:
            assert setting == DIRECTION and value in (0, 1) and self.ask
            self.reverse = bool(value)

    def command(self, number, *values):
        if number == 87:
            self.voices.append(values[0])
        if number == 81:
            self.race = values, self.reverse
        return number != 0x36 or 1

    def turn(self, button=0):
        depth = [len(vm.stack) for vm in self.vm.values()]
        self.pressed = button
        for script in list(self.vm):
            if script == self.on or self.inbox[script]:
                assert self.vm[script].run()
        assert depth == [len(vm.stack) for vm in self.vm.values()]

    def press(self, button):
        self.turn(button)
        self.turn()  # (the next screen opens)

    def pick(self, card):
        at = (lambda: self.vm[BOX].stack[2]) if self.on == BOX else (lambda: self.shown[self.on][0])
        for _ in range(9):
            if at() == card:
                break
            self.turn(RIGHT if at() < card else LEFT)
        assert at() == card
        self.voices.clear()
        self.press(A)

    def chosen(self):
        return self.vm[BOX].stack[2]

    def choose_set(self, entry):
        self.pick(entry)
        assert self.on == CAR
        self.start(TRANSMISSION, MODES, SHOW, 1)  # (the car and the transmission select are not run here)
        self.turn()
        assert self.on == MODES and not self.reverse


def whole_race(game, entry, mode, direction):
    """From the main menu's entry into the race; then the menu again."""
    wanted = ([0]+game.sets)[entry] if entry <= len(game.sets) else None
    game.turn()
    assert game.on == MENU and game.shown[MENU][0] == (game.sets.index(game.set)+1 if game.set in game.sets else 0)
    game.choose_set(entry)
    assert game.set == wanted
    modes = len(game.shown[MODES][4])
    assert modes == (1 if wanted in (2, 3) else 5) and game.shown[MODES][0] == 0
    asked = wanted in game.available and mode in IN_REVERSE
    game.pick(mode)
    assert game.voices == [[15, 16, 17, 15, 17][mode]]
    if asked or mode in (2, 4):
        assert game.on == BOX and game.chosen() == 0 and not game.reverse
        check_box(game, asked)
        game.press(B)  # Back and in again: Normal first again
        assert game.on == MODES and game.shown[MODES][0] == mode and not game.reverse
        game.pick(mode)
        assert game.on == BOX and game.chosen() == 0
        game.pick(direction)
        assert game.voices == ([] if asked else [18+direction])
        assert game.reverse == (asked and bool(direction))
    assert game.on == MUSIC
    card = check_music(game, asked, mode, direction)
    game.press(B)  # Back from the music: the same card, and Reverse off until it is chosen again
    assert not game.reverse
    if asked or mode in (2, 4):
        assert game.on == BOX and game.chosen() == direction
        check_box(game, asked)
        game.press(B)
    assert game.on == MODES and game.shown[MODES][0] == mode and not game.reverse
    game.press(B)
    assert game.on == TRANSMISSION and not game.reverse
    game.start(TRANSMISSION, MODES, SHOW, 1)
    game.turn()
    game.pick(mode)
    if game.on == BOX:
        game.pick(direction)
    check_music(game, asked, mode, direction)
    game.race = None
    game.pick(3)
    values, reverse = game.race
    assert values[2] == mode and values[5] == 3 and reverse == (asked and bool(direction))
    assert values[4] == (direction if mode in (2, 4) else 0), 'the car setting'
    game.start(None, MENU, SHOW, 1)
    return asked


def check_box(game, asked):
    for widget in (0x391C184E, 0x3523ECF1):
        assert game.texts[widget] == (HEADER if asked else CAR_SETTING)
    for widget in (0x00E47707, 0x69D03E7D, 0xC7AC005F, 0x255DAABF, 0x98084BB5, 0xA6FF6F42):
        assert game.texts[widget] == NORMAL
    for widget in (0x4AEAE4D4, 0xE2FC5499, 0x55B6357F, 0xDFD7FCBD, 0x1DD3F583, 0xCFBF1D03):
        assert game.texts[widget] == (REVERSE if asked else TUNED)
    for widget in (0xF6132EE6, 0x4143FDE9, 0xCB53AD31, 0x908B49A3, 0xDFC204E4, 0x1505C8D0):
        assert game.texts[widget] == (ABOUT if asked else 0x55EE1EC0)
    assert game.pictures[0xB0DCD78A] == 0x222 and game.pictures[0xEBC16BEF] == (MIRRORED if asked else 0x222)


def check_music(game, asked, mode, direction):
    assert game.shown[MUSIC][0] == 0
    if asked or mode in (2, 4):  # the fourth card at the side
        name = (REVERSE if asked else TUNED) if direction else NORMAL
        assert game.ask_script(BOX, CARD) == [name, 0, RED if direction else GREEN]
        assert game.pictures[0x9BEB134B] == (RED if direction else GREEN)


# Without reverse stages the two screens do what the original ones do.
races = 0
for sets in ([], [1], [2], [1, 2, 3]):
    for reverse in ([], [0], [1], [0, 1]):
        if 1 in reverse and 1 not in sets:
            continue
        game = Game(sets, reverse)
        for entry in range(len(sets)+1):
            for mode in range(1 if ([0]+sets)[entry] in (2, 3) else 5):
                for direction in (1, 0):
                    whole_race(game, entry, mode, direction)
                    races += 1
        # Reverse chosen, and then another entry of the main menu: off.
        if reverse:
            game.turn()
            game.choose_set(([0]+sets).index(reverse[0]))
            game.pick(0)
            game.pick(1)
            assert game.reverse and game.on == MUSIC
            game.start(None, MENU, SHOW, 1)
            game.turn()
            game.pick(len(sets)+1)
            assert game.on == MULTIPLAYER and not game.reverse
        # The trial has OutRun Mode alone and never asks.
        trial = Game(sets, reverse, trial=True)
        trial.turn()
        trial.choose_set(0)
        trial.pick(0)
        assert trial.on == MUSIC and not trial.reverse

# The car setting of Time Attack makes the same calls as the game's own, apart from the port's question.
for mode, setting in ((2, 0), (2, 1), (4, 1)):
    logs = []
    for reverse in ([], [0, 1]):
        game = Game([1], reverse)
        game.turn()
        game.choose_set(0)
        game.pick(mode)
        game.log.clear()
        game.press(B)
        game.pick(mode)
        game.pick(setting)
        game.press(B)
        game.pick(setting)
        logs.append([line for line in game.log if line[:2] not in ((63, str(ASK)), (64, str(ASK)))])
    assert logs[0] == logs[1]
print(f'PASS: {races} races from the main menu with every set, mode and direction; Reverse only from its own card, modes {sorted(IN_REVERSE)}')
