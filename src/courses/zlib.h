// zlib files (RFC 1950 and 1951), with no library: every .sz file of a stage folder is one, in the player's copies and in
// this game. The original Xbox game also has gzip files behind the text "or2 <size> ".
#pragma once
#include "bytes.h"

namespace outrun::courses {

// A zlib file, checked against its checksum. Throws Damaged.
Bytes Unzip(const Bytes& data);
// A file of the original Xbox game: zlib too, or gzip behind "or2 <size> ".
Bytes Unpack(const Bytes& data);
// A zlib file (78 DA, as the game's own).
Bytes Zip(const Bytes& data);

}  // namespace outrun::courses
