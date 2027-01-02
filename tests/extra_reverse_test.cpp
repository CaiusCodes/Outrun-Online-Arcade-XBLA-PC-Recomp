// The courses in reverse (src/extra_reverse.h): the course block's name, a stage's record, and putting the records back.
#include "extra_reverse.h"
#include <cstdio>
#include <vector>
using namespace outrun::extra::reverse;
namespace {
int g_failed = 0;
void Check(bool ok, const char* what) {
  if (!ok) std::printf("FAILED: %s\n", what), ++g_failed;
}
uint32_t Word(const std::vector<uint8_t>& m, size_t at) {
  return uint32_t(m[at]) << 24 | uint32_t(m[at + 1]) << 16 | uint32_t(m[at + 2]) << 8 | m[at + 3];
}
}  // namespace
int main() {
  Check(BlockName("csc_data_2_ren_course") == "csc_data_2_reverse_ren_course", "15 stages, OutRun 2");
  Check(BlockName("csc_data_cvt_ren_course") == "csc_data_cvt_reverse_ren_course", "15 stages, original");
  Check(BlockName("csc_data_cvt_course") == "csc_data_cvt_course", "5 stages: the same block");
  Check(BlockName("csc_data_2_reverse_ren_course") == "csc_data_2_reverse_ren_course", "not twice");
  Check(BlockName("csc_data_2_reverse_ren_course").size() < 80, "fits the game's buffer");

  std::vector<uint8_t> record(kRecord);
  for (size_t i = 0; i < record.size(); ++i) record[i] = uint8_t(i);
  const auto before = record;
  record[28] = record[29] = record[30] = 0, record[31] = 17;
  const auto definition = [](uint32_t id) { return 0x82500000u + id * 0x98; };
  const auto word = [](uint32_t address) { return address == 0x82500000u + 47 * 0x98 ? 0x12345678u : 0u; };
  Check(TurnRecord(record, definition, word), "turned");
  Check(Word(record, 28) == 47 && Word(record, 20) == 0x82500000u + 47 * 0x98 && Word(record, 0) == 0x12345678u, "id, definition, first word");
  bool rest = true;
  for (size_t i = 4; i < record.size(); ++i)
    if ((i < 20 || i >= 24) && (i < 28 || i >= 32)) rest &= record[i] == before[i];
  Check(rest, "forks and the place on the map stay");
  const auto turned = record;
  Check(!TurnRecord(record, definition, word) && record == turned, "a second time changes nothing");

  std::vector<uint32_t> rows{7, 0, 0, 0, 0, 7, 1, 1, 1, 1, 66, 7, 7, 7, 7, 7};
  const auto row = [&](uint32_t at) { return rows[at / 4]; };
  const auto store = [&](uint32_t at, uint32_t value) { rows[at / 4] = value; };
  Check(NumberRows(0, 37, row, store) == 2 && rows[0] == 37 && rows[5] == 37 && rows[10] == 66 && rows[15] == 7 && rows[6] == 1,
        "the list of cars, up to its end");
  Check(NumberRows(0, 37, row, store) == 0, "numbered already");

  std::vector<uint8_t> now{1, 2, 3, 4, 5}, kept{1, 2, 9, 4, 8};
  size_t first = 77;
  Check(PutBack(now, kept, first) == 2 && first == 2 && now == kept, "two bytes put back");
  Check(PutBack(now, kept, first) == 0 && first == 0, "nothing to put back");
  std::printf("extra_reverse_test: %s\n", g_failed ? "failed" : "passed");
  return g_failed ? 1 : 0;
}
