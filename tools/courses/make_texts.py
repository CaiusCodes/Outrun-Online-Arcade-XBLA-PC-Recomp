#!/usr/bin/env python3
"""src/courses/texts_setup.inc: the texts of Windows Setup > Extra courses in the game's five languages, for the same steps
on Linux and macOS (src/courses/texts.cpp). setup/portable/ExtraTexts.cs stays the only place where they are written.

    python3 tools/courses/make_texts.py            write the file
    python3 tools/courses/make_texts.py --check    exit 1 when it is not up to date (a ctest)
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SOURCE, TARGET = ROOT / "setup/portable/ExtraTexts.cs", ROOT / "src/courses/texts_setup.inc"
ROW = re.compile(r'\{("(?:[^"\\]|\\.)*"),new\[\]\{\s*("(?:[^"\\]|\\.)*"),\s*("(?:[^"\\]|\\.)*"),\s*("(?:[^"\\]|\\.)*"),\s*("(?:[^"\\]|\\.)*")\}\}')


def make():
    rows = ROW.findall(SOURCE.read_text(encoding="utf-8"))
    if len(rows) != SOURCE.read_text(encoding="utf-8").count("new[]{"):
        sys.exit("make_texts.py: some rows of ExtraTexts.cs were not understood")
    out = ["// Made by tools/courses/make_texts.py from setup/portable/ExtraTexts.cs: change the texts there.\n",
           "// English, German, Spanish, French, Italian.\n"]
    for row in rows:
        # (the only escapes in them that C++ reads in another way than C#; UTF-8 text needs no \u)
        cells = [re.sub(r"\\u([0-9A-Fa-f]{4})", lambda m: chr(int(m[1], 16)), cell) for cell in row]
        out.append("{" + ",\n ".join(cells) + "},\n")
    return "".join(out)


if __name__ == "__main__":
    text = make()
    if "--check" in sys.argv[1:]:
        if TARGET.read_text(encoding="utf-8") != text:
            sys.exit(f"{TARGET} is not up to date: run tools/courses/make_texts.py")
        print("texts_setup.inc is up to date")
    else:
        TARGET.write_text(text, encoding="utf-8", newline="\n")
        print(f"{TARGET}: {text.count('},')} texts")
