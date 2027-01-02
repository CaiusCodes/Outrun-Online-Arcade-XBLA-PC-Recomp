#!/usr/bin/env python3
"""compare.py --old LAUNCHER --new COURSES_TOOL --out NEW_FOLDER [--c2c-pc FOLDER] [--c2c-xbox IMAGE] [--or2-xbox IMAGE]

Converts the same copies with Windows Setup's converter (LAUNCHER: "OutRun Online Arcade.exe") and with the portable one
(COURSES_TOOL: courses_tool, src/courses), and compares the results with tools/compare_or2_import.py: every file unpacked and
byte for byte, and the new converter's manifests. (The two pack with different compressors, so packed files differ.)
See tools/courses/compare.md. The copies are only read; everything is written into NEW_FOLDER, which must not be there yet.
Runs one converter at a time, at low priority. Exit 0 when everything is the same. Standard library only; run with python -I.
"""
import argparse
import os
import subprocess
import sys
import time

QUIET = {"creationflags": 0x4000 | 0x08000000} if os.name == "nt" else {"preexec_fn": lambda: os.nice(10)}


def run(name, command, log):
    begin = time.time()
    with open(log, "wb") as out:
        code = subprocess.run(command, stdout=out, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL, **QUIET).returncode
    print("  %-10s exit %d, %.1f s" % (name, code, time.time() - begin))
    if code:
        with open(log, encoding="utf-8", errors="replace") as text:
            print("    " + "    ".join(text.readlines()[-10:]))
    return code == 0


def main():
    options = argparse.ArgumentParser(usage=__doc__)
    for name in ("--old", "--new", "--out"):
        options.add_argument(name, required=True)
    for name in ("--c2c-pc", "--c2c-xbox", "--or2-xbox"):
        options.add_argument(name)
    args = options.parse_args()
    out, args.old, args.new = os.path.abspath(args.out), os.path.abspath(args.old), os.path.abspath(args.new)
    if os.path.exists(out):
        sys.exit("%s is there already" % out)
    checker = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "compare_or2_import.py")
    copies = [("c2c-pc", args.c2c_pc, "--convert-or2", "outrun2"), ("c2c-xbox", args.c2c_xbox, "--convert-or2", "outrun2"),
              ("or2-xbox", args.or2_xbox, "--convert-or2-xbox", "scud-daytona")]
    if not any(copy for _, copy, _, _ in copies):
        sys.exit("no copy named")
    bad = 0
    for name, copy, old_command, part in copies:
        if not copy:
            continue
        print("%s: %s" % (name, copy))
        folder = os.path.join(out, name)
        os.makedirs(folder)
        old, new = os.path.join(folder, "old"), os.path.join(folder, "new")
        same = run("old", [args.old, old_command, copy, old], os.path.join(folder, "old.txt"))
        same = run("new", [args.new, "--convert", part, copy, new], os.path.join(folder, "new.txt")) and same
        if same:
            check = [sys.executable, "-I", checker] + (["--xbox"] if part != "outrun2" else []) + [old, new]
            same = run("compare", check, os.path.join(folder, "compare.txt"))
            with open(os.path.join(folder, "compare.txt"), encoding="utf-8", errors="replace") as text:
                print("    " + (text.read().strip().splitlines() or [""])[-1])
        bad += not same
    print("ALL THE SAME" if not bad else "%d OF THE COPIES DIFFER OR FAILED" % bad)
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
