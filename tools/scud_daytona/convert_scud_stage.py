"""Converts one Scud Race / Daytona stage of the original Xbox OutRun 2 to the files the XBLA game loads.

    python -I convert_scud_stage.py SOURCE_FOLDER STAGE OUTPUT_FOLDER

SOURCE_FOLDER: the stage files as they are on the disc (CS_CS_6A_SMT.GZ, ...). STAGE: 6A ... 7C.
Every converted file is checked before anything is written; one bad file refuses the whole stage.
"""
import os
import struct
import sys
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from check_smt13 import BadFile, check_smt13
from pmt10_writer import write_pmt10
from smt13_writer import write_smt13
from stage_data import (StageDataError, check_collision, check_visibility, convert_collision, with_size_word)
from sumo_model import NODE_SIZE, ModelError, read_container
from v12_to_v10 import convert_v12

# source name, name in the game, kind, needed
STAGE_FILES = [
    ("CS_CS_%s_SMT.GZ", "cs_CS_%s_smt.sz", "model", True),
    ("CS_ENV_%s_SMT.GZ", "cs_ENV_%s_smt.sz", "model", True),
    ("OBJ_COURSE_OBJ_SKY_%s_SMT.GZ", "obj_course_obj_sky_%s_smt.sz", "model", True),
    ("OBJ_COURSE_OBJ_CS_%s_SMT.GZ", "obj_course_obj_cs_%s_smt.sz", "model", False),      # only 6A and 7B have it
    ("CS_CS_%s_SIN.GZ", "cs_CS_%s_bin.sz", "visibility", True),
    ("CS_ENV_%s_SIN.GZ", "cs_ENV_%s_bin.sz", "visibility", True),
    ("COLI_CS_%s_BIN.GZ", "coli_CS_%s_bin.sz", "collision", True),
    ("MAYA_SPL_%s_BIN.GZ", "maya_spl_%s_bin.sz", "table", True),
    ("SCN_ENV_FOG_%s_BIN.GZ", "scn_env_fog_%s_bin.sz", "table", True),
    ("SCN_ENV_SUN_%s_BIN.GZ", "scn_env_sun_%s_bin.sz", "table", True),
]


def inflate(data):
    """The .GZ files are plain zlib streams, or gzip behind the text "or2 <size> "."""
    if data[:4] == b"or2 ":
        start = data.index(b"\x1f\x8b", 0, 64)
        return zlib.decompress(data[start:], 31)
    if data[:2] == b"\x1f\x8b":
        return zlib.decompress(data, 31)
    return zlib.decompress(data)


def convert_stage(source, stage):
    """returns ({file name: inflated content}, log lines); raises when anything does not fit"""
    result = {}
    log = []
    node_counts = {}
    section_counts = {}
    for source_name, target_name, kind, needed in STAGE_FILES:
        source_name = source_name % stage
        target_name = target_name % stage
        path = os.path.join(source, source_name)
        if not os.path.exists(path):
            if needed:
                raise StageDataError(source_name + " is missing")
            log.append("%-32s not in this stage" % source_name)
            continue
        with open(path, "rb") as handle:
            data = handle.read()
        try:
            data = inflate(data)
            if kind == "model":
                container = convert_v12(read_container(data))
                node_counts[target_name] = [len(model.nodes) // NODE_SIZE for model in container.models]
                data = write_smt13(write_pmt10(container))
                note = str(check_smt13(data))
            elif kind == "visibility":
                sections = check_visibility(data, node_counts[target_name.replace("_bin.sz", "_smt.sz")])
                section_counts[target_name] = sections
                note = "%d course sections" % sections
            elif kind == "collision":
                data = convert_collision(data)
                quads, last_section = check_collision(data)
                section_counts[target_name] = last_section + 1
                note = "%d quads, last course section %d" % (quads, last_section)
                data = with_size_word(data)
            else:
                note = "%d bytes" % len(data)
                data = with_size_word(data)
        except (ModelError, BadFile, StageDataError, struct.error, zlib.error, ValueError, IndexError) as error:
            raise StageDataError("%s: %s" % (source_name, error)) from error
        result[target_name] = data
        log.append("%-32s %s" % (target_name, note))
    if len(set(section_counts.values())) != 1:
        raise StageDataError("the files disagree about the number of course sections: %s" % section_counts)
    return result, log


def main():
    if len(sys.argv) != 4:
        print(__doc__)
        return 2
    source, stage, output = sys.argv[1:]
    try:
        files, log = convert_stage(source, stage)
    except StageDataError as error:
        print("REFUSED %s: %s" % (stage, error))
        return 1
    os.makedirs(output, exist_ok=True)
    for name, data in files.items():
        with open(os.path.join(output, name), "wb") as handle:
            handle.write(zlib.compress(data, 9))
    for line in log:
        print(line)
    return 0


if __name__ == "__main__":
    sys.exit(main())
