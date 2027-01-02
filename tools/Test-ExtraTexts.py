"""The added menu texts (src/extra_menu_lang.h) in the game's own menu fonts: every letter is there and every line fits.

Reads the player's own NewMM_EN/GE/SP/FR/IT.dat (never written, nothing copied) for the fonts and for the game's texts that
the port adds a line to. The description box takes five lines, and breaks one where a letter would start past 380 of the
font's pixels; the header bar takes 470. All measured on pictures of the menus in every language (docs/LANGUAGE.md).
"""
import argparse
import ast
import re
import struct
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--menus', type=Path, required=True, help="the imported game's PL_XB/Projects/NewMM folder")
arguments = parser.parse_args()

CARD_FONT, HEADER_FONT, BOX, LINES, HEADER = 0x8D15A0AB, 0x772D18BC, 380, 5, 470
LANGUAGES = ('EN', 'GE', 'FR', 'SP', 'IT')  # Translated's order


def chunks(data):
    at = 0
    while at+16 <= len(data):
        size = struct.unpack_from('>I', data, at+4)[0]
        if size < 16:
            return
        yield data[at:at+4], at+16
        at += size


def read(language):
    """The widths of each font's letters, and the texts by id."""
    data = (arguments.menus/f'NewMM_{language}.dat').read_bytes()
    fonts, texts = {}, {}
    for tag, base in chunks(data):
        if tag == b'FONT':
            for i in range(struct.unpack_from('>I', data, base+8)[0]):
                font, count, _, glyphs = struct.unpack_from('>IHHI', data, base+12+i*32)
                rows = [struct.unpack_from('>I10H', data, base+glyphs+g*24) for g in range(count)]
                fonts[font] = {chr(row[1]): row[7] for row in rows}
        elif tag == b'TEXT':
            for i in range(struct.unpack_from('>I', data, base+8)[0]):
                text, offset = struct.unpack_from('>II', data, base+12+i*8)
                texts[text] = data[base+offset:data.index(0, base+offset)].decode('utf-8')
    return fonts, texts


def width(text, font):
    return sum(font[c] for c in text)


def too_long(line, font):
    return width(line[:-1], font) > BOX  # where its last letter starts


def lines(text, font):
    """As the box breaks it: at each line break, and between words where the line would be too wide."""
    result = []
    for part in text.split('\n'):
        line = ''
        for word in part.split(' '):
            longer = f'{line} {word}' if line else word
            if line and too_long(longer, font):
                result.append(line)
                longer = word
            line = longer
        result.append(line)
    return result


source = (ROOT/'src/extra_menu_lang.h').read_text(encoding='utf-8')
added = {name: [ast.literal_eval('"'+t+'"') for t in re.findall(r'^ {4}"((?:[^"\\]|\\.)*)"', body, re.M)]
         for name, body in re.findall(r'constexpr Translated (\w+) = \{\n(.*?)\};', source, re.S)}
assert len(added) == 9 and all(len(texts) == 5 for texts in added.values()), 'the table was not read'
ids = {name: [int(x, 16) for x in re.findall(r'0x[0-9A-F]{8}', body)] for name, body in re.findall(
    r'constexpr uint32_t (k\w+Texts)\[\] = \{(.*?)\};', (ROOT/'src/extra_menu_texts.h').read_text(encoding='utf-8'), re.S)}
header_length = int(re.search(r'kHeaderLength = (\d+)', (ROOT/'src/extra_menu_texts.h').read_text(encoding='utf-8'))[1])
# The direction's texts are in the two-card box (extra_menu.h): checked below, not in the description box.
direction = {name: added.pop(name) for name in ('kSelectDirection', 'kReverse', 'kReverseAbout')}
under = {'kTheOriginals': 'kSinglePlayerTexts', 'kOriginalsOnly': 'kLeaderboardTexts', 'kNotSaved': 'kOutRunModeTexts'}
checked = 0
for column, language in enumerate(LANGUAGES):
    fonts, texts = read(language)
    every = set.intersection(*(set(font) for font in fonts.values()))
    card, header = fonts[CARD_FONT], fonts[HEADER_FONT]
    for name, row in added.items():
        text = row[column]
        assert set(text)-{'\n'} <= every, (language, name, set(text)-every)
        for whole in ([texts[i]+'\n'+text for i in ids[under[name]]] if name in under else [text]):
            shown = lines(whole, card)
            assert len(shown) <= LINES and not any(too_long(line, card) for line in shown), (language, shown)
            assert name in under or shown == whole.split('\n'), (language, name, 'breaks its lines itself', shown)
            checked += 1
    texts[0xFE504580] = direction['kSelectDirection'][column]
    for i in ids['kHeaderTexts']:
        for name in ('OutRun 2', 'Scud Race', 'Daytona'):
            text = f'{name}: {texts[i]}'
            assert len(text) > header_length or width(text, header) <= HEADER, (language, text, width(text, header))
            checked += 1
    question, reverse, about = (row[column] for row in direction.values())
    for text in (question, f'OutRun 2: {question}', f'{reverse}: {texts[0xC05EFA42]}', f'OutRun 2: {reverse}'):
        assert set(text) <= every and (len(text) > header_length or width(text, header) <= HEADER), (language, text, width(text, header))
        checked += 1
print(f'PASS: {checked} added menu texts fit in five languages, with letters every menu font has')
