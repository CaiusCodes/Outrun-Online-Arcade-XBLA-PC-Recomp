#!/usr/bin/env python3
"""compare_or2_import.py [--xbox] REFERENCE_DIR CSHARP_DIR

Regression check for the extra-courses converters in Setup (docs/EXTRA-COURSES.md) against the research converters.

OutRun 2 (setup/portable/Or2Converter.cs): REFERENCE_DIR is the output of
out/extra-courses-20261230/tools/convert_all_or2.py (REFERENCE_DIR/Stage/<code>/...). Make the C# output with the
launcher, outside any game folder:
    "OutRun Online Arcade.exe" --convert-or2 "<Coast 2 Coast folder>" "<new empty folder>" > convert.txt
From a disc image of the original Xbox edition instead of the PC folder: REFERENCE_DIR is the output of
tools/scud_daytona/c2c_xbox.py, and --convert-or2 takes the image.

--xbox: Scud Race and Daytona (setup/portable/Or2XboxCourses.cs). REFERENCE_DIR is the folder tools/scud_daytona/
make_set.py wrote both sets to (other sets in it are left alone). The C# output:
    "OutRun Online Arcade.exe" --convert-or2-xbox "<OutRun 2 disc image>" "<new empty folder>" > convert.txt

(The launcher is a window program: redirect its output to see it.) Then run this script on both folders.

Files that a converter packed are compared after inflating (Python's zlib and .NET's deflate pack the same data
differently); every other file byte for byte. The manifests in the C# folder are checked too: header, sizes and
SHA-256 of every listed file, and that each file is listed once. Exit 0 when everything matches.
The courses in reverse (Stage/<code>_R) are only compared when REFERENCE_DIR has them: the research converters' output may not.
Standard library only; run with python -I.
"""
import hashlib
import os
import sys
import zlib

OUTRUN2 = {"or2-manifest.txt": ("OutRun2 C2C import v1", None),
           "or2-reverse-manifest.txt": ("OutRun2 C2C reverse import v1", None),
           "original-reverse-manifest.txt": ("OutRun Online C2C reverse import v1", None)}
XBOX = {"scud-manifest.txt": ("OutRun2 Xbox Scud Race v1", ("6A", "6B", "6C", "6D")),
        "daytona-manifest.txt": ("OutRun2 Xbox Daytona v1", ("7A", "7B", "7C"))}


def files(root, sets):
    codes = [c.lower() for _, only in sets.values() for c in only or ()]
    out = {}
    for top in ("Stage", "Scripts"):
        for d, _, names in os.walk(os.path.join(root, top)):
            for n in names:
                rel = os.path.relpath(os.path.join(d, n), root).replace(os.sep, "/").lower()
                if not codes or top == "Scripts" or rel.split("/")[1] in codes:
                    out[rel] = os.path.join(d, n)
    return out


def content(path, packed):
    with open(path, "rb") as handle:
        data = handle.read()
    return zlib.decompress(data) if packed else data


def check_manifest(root, name, header):
    """returns the paths it lists and the number of problems"""
    path = os.path.join(root, name)
    if not os.path.exists(path):
        print("(no %s in the C# folder)" % name)
        return [], 0
    with open(path, encoding="utf-8", newline="") as handle:
        lines = handle.read().split("\n")
    bad = 0
    if lines[0] != header:
        print("MANIFEST header wrong:", lines[0]); bad += 1
    listed = []
    for line in lines[1:]:
        if not line:
            continue
        rel, size, digest = line.split("\t")
        p = os.path.join(root, rel.replace("/", os.sep))
        data = content(p, False) if os.path.exists(p) else None
        if data is None or len(data) != int(size) or hashlib.sha256(data).hexdigest() != digest:
            print("MANIFEST mismatch     ", rel); bad += 1
        listed.append(rel.lower())
    return listed, bad


def main():
    args = [a for a in sys.argv[1:] if a != "--xbox"]
    xbox = len(args) != len(sys.argv) - 1
    if len(args) != 2:
        print(__doc__)
        return 2
    sets = XBOX if xbox else OUTRUN2
    ref, new = files(args[0], sets), files(args[1], sets)
    bad = 0
    total = 0
    made = sorted(new)
    if not xbox and not any(rel.split("/")[1].endswith("_r") for rel in ref):
        new = {rel: path for rel, path in new.items() if not rel.split("/")[1].endswith("_r")}
        if len(new) != len(made):
            print("(%d files in reverse not compared: the reference has none)" % (len(made) - len(new)))
    for rel in sorted(set(ref) | set(new)):
        if rel not in new:
            print("MISSING in C# output  ", rel); bad += 1; continue
        if rel not in ref:
            print("EXTRA in C# output    ", rel); bad += 1; continue
        packed = rel.endswith(".sz") if xbox else rel.endswith("_smt.sz")
        a, b = content(ref[rel], packed), content(new[rel], packed)
        total += len(b)
        if a != b:
            first = next((i for i in range(min(len(a), len(b))) if a[i] != b[i]), min(len(a), len(b)))
            print("DIFFERS               %s (%d vs %d bytes, first difference at 0x%X)" % (rel, len(a), len(b), first))
            bad += 1
    listed = []
    for name, (header, _) in sets.items():
        more, problems = check_manifest(args[1], name, header)
        listed += more
        bad += problems
    if listed and sorted(listed) != made:
        print("MANIFEST lists %d files, folder has %d" % (len(listed), len(made))); bad += 1
    if xbox and not listed:
        bad += 1
    print("%d files compared (%d bytes), %d problems" % (len(set(ref) | set(new)), total, bad))
    return 0 if bad == 0 and new else 1


if __name__ == "__main__":
    sys.exit(main())
