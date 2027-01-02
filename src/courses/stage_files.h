// The files next to the stage models of the original Xbox OutRun 2, and the course files of its Scud Race and Daytona
// stages, for this game: Or2XboxStage and Or2XboxRoute in setup/portable/Or2XboxCourses.cs.
#pragma once
#include "bytes.h"
#include "course_sets.h"

namespace outrun::courses {

// The game has the size in front of the small stage files.
Bytes WithSize(const Bytes& data);
// Collision version 0105 (original Xbox) -> 0200.
Bytes ConvertCollision(const Bytes& data);
// Follows the tables of a version 0200 file. Returns the number of course sections.
int CheckCollision(const Bytes& data);
// Node visibility, the same in both games. nodes: of each object of the model. Returns the number of course sections.
int CheckVisibility(const Bytes& data, const std::vector<int>& nodes);
// The course file of a set (Scud Race or Daytona) from the disc's SCRIPTDATA.BIN, CSCDATA.BIN and default.xbe.
Bytes BuildRoute(const SetFiles& set, const Bytes& script, const Bytes& cscdata, const Bytes& exe);

}  // namespace outrun::courses
