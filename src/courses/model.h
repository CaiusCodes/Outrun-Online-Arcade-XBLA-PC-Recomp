// The stage models of the extra courses, turned into this game's (docs/LINUX-COURSES.md, docs/EXTRA-COURSES.md). The same
// steps as Windows Setup's converter (setup/portable/Or2Converter.cs, Or2XboxModel.cs), with the same bytes as its result
// (tools/courses/compare.md): a change here needs the same change there.
#pragma once
#include "bytes.h"

namespace outrun::courses {

// An unpacked *_pmt of the PC edition of OutRun 2006: Coast 2 Coast (container version 10) -> an unpacked *_smt of this
// game (version 13). compact_cubes: without the room the original tool leaves behind cube maps, which nothing reads.
Bytes ConvertPcModel(const Bytes& file, bool compact_cubes = false);

// An unpacked model of the original Xbox (OutRun 2's *_SMT, Coast 2 Coast's *_pmt) -> an unpacked *_smt of this game,
// followed through by CheckModel. `nodes`: the number of nodes of each of its objects.
Bytes ConvertXboxModel(const Bytes& file, std::vector<int>& nodes);

// Follows everything the game follows when it loads and draws an unpacked *_smt, and refuses it at the first place that
// leaves its block. Returns the number of nodes of each object. Shares no code with the converter on purpose.
std::vector<int> CheckModel(const Bytes& file);

}  // namespace outrun::courses
