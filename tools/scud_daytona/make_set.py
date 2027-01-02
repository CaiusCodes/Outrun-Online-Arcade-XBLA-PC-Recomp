"""Makes the Scud Race or Daytona set for resources\\extra from the player's own OutRun 2 (Xbox) files.

    python -I make_set.py scud|daytona STAGE_FOLDER SCRIPTDATA.BIN default.xbe EXTRA_FOLDER

STAGE_FOLDER holds the stage files as they are on the disc (CS_CS_6A_SMT.GZ, ...) and CSCDATA.BIN. Writes
Stage\\<code>\\ (the files under the names of the OutRun 2 stage whose number the stage borrows, src/extra_routes.cpp),
Scripts\\csc_data_<set>.bin and, last, <set>-manifest.txt, which the game asks for (src/extra_courses.cpp, CheckManifest). An older set of the same name is taken away first: its manifest before its files.
"""
import hashlib
import os
import sys
import zlib
from concurrent.futures import ProcessPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [HERE, os.path.join(os.path.dirname(HERE), 'scud_routes')]
import build_routes
from convert_scud_stage import convert_stage
from course_file import CourseFile

# stage, the one it borrows its number from
SETS = {'scud': ({'6A': 'LAKE', '6B': 'INDU', '6C': 'ALPI', '6D': 'SNOW'}, 'OutRun2 Xbox Scud Race v1'),
        'daytona': ({'7B': 'CLOU', '7C': 'CAST', '7A': 'FORE'}, 'OutRun2 Xbox Daytona v1')}


def one_stage(source, code, borrowed, target):
    files, log = convert_stage(source, code)
    os.makedirs(target, exist_ok=True)
    out = []
    for name, data in files.items():
        packed = zlib.compress(data, 9)
        name = name.replace('_%s_' % code, '_%s_' % borrowed)
        with open(os.path.join(target, name), 'wb') as handle:
            handle.write(packed)
        out.append(('Stage/%s/%s' % (code, name), len(packed), hashlib.sha256(packed).hexdigest()))
    return code, out, log


def remove_old(extra, manifest):
    path = os.path.join(extra, manifest)
    if not os.path.exists(path):
        return
    names = [line.split('\t')[0] for line in open(path, encoding='utf-8').read().splitlines()[1:] if line]
    os.remove(path)
    for name in names:
        if name.startswith(('Stage/', 'Scripts/')) and '..' not in name and os.path.exists(os.path.join(extra, name)):
            os.remove(os.path.join(extra, name))


def main():
    if len(sys.argv) != 6 or sys.argv[1] not in SETS:
        print(__doc__)
        return 2
    name, source, script, exe, extra = sys.argv[1:]
    codes, header = SETS[name]
    manifest = name + '-manifest.txt'
    remove_old(extra, manifest)
    read = lambda path: open(path, 'rb').read()
    course = build_routes.build(name, CourseFile.parse(read(script)),
                                build_routes.XboxStages(read(os.path.join(source, 'CSCDATA.BIN'))), read(exe)).build()
    rows = []
    with ProcessPoolExecutor(max_workers=len(codes)) as pool:
        jobs = [pool.submit(one_stage, source, code, borrowed, os.path.join(extra, 'Stage', code))
                for code, borrowed in codes.items()]
        for job in jobs:
            code, files, log = job.result()
            print(code, *log, sep='\n  ')
            rows += files
    os.makedirs(os.path.join(extra, 'Scripts'), exist_ok=True)
    file = 'Scripts/csc_data_%s.bin' % name
    with open(os.path.join(extra, file), 'wb') as handle:
        handle.write(course)
    rows.append((file, len(course), hashlib.sha256(course).hexdigest()))
    with open(os.path.join(extra, manifest), 'w', encoding='utf-8', newline='\n') as handle:
        handle.write(header + '\n' + ''.join('%s\t%d\t%s\n' % row for row in rows))
    print('%s: %d files, %d bytes' % (manifest, len(rows), sum(row[1] for row in rows)))
    return 0


if __name__ == '__main__':
    sys.exit(main())
