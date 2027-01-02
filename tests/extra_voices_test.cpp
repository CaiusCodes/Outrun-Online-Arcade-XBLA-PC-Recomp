// The voices of the OutRun 2 courses' special requests (src/extra_voice_bank.h).
#include "extra_voice_bank.h"
#include <cstdio>
using namespace outrun::extra::voices;
namespace {
int g_failed = 0;
void Check(bool ok, const char* what) {
  if (!ok) std::printf("FAILED: %s\n", what), ++g_failed;
}
using Bytes = std::vector<uint8_t>;
}  // namespace
int main() {
  const std::vector<Bytes> banks = {{5, 0, 0, 0, 2, 0, 0, 0, 11, 12, 0x53, 1, 0, 0, 1, 0, 0, 0, 13, 255, 255, 255, 255, 255, 255, 255, 255},
                                    {7, 0, 0, 0, 1, 0, 0, 0, 14, 5, 0, 0, 0, 1, 0, 0, 0, 99, 255, 255, 255, 255, 255, 255, 255, 255}};
  Check(Find(banks[0], 0x153).size() == 9 && Find(banks[0], 0x153)[8] == 13, "a sound in the middle");
  Check(Find(banks[0], 7).empty() && Find(Bytes{}, 7).empty() && Find(Bytes{7, 0, 0, 0, 9, 0, 0, 0, 1}, 7).empty(), "not there, cut off");
  int missing = 0;
  const std::vector<uint32_t> ids = {7, 5, 7, 8};
  const Bytes made = Make(ids, banks, missing);
  Check(missing == 1, "one missing");
  Check(made == Bytes({7, 0, 0, 0, 1, 0, 0, 0, 14, 5, 0, 0, 0, 2, 0, 0, 0, 11, 12, 255, 255, 255, 255, 255, 255, 255, 255}), "each once, in order, with an end");
  Check(Whole(banks[0]) && Whole(made) && !Whole(Bytes(made.begin(), made.end() - 8)) && !Whole(Bytes(40)) && !Whole(Bytes(8, 255)) && !Whole({}), "whole banks");
  Check(Or2Request("SPHAM_HAM_SR_5D1.PAK") == 6 && Or2Request("ENGLISHC_HAM_SR_3A1.PAK") == 9, "OutRun 2 requests");
  Check(!Or2Request("SPHAM_HAM_SR_CVT_5D1.PAK") && !Or2Request("SPHAM_HAM_5D.PAK") && !Or2Request("HAM_SR_5D1.PAK") && !Or2Request("FE.PAK"), "others stay");
  Check(!Or2Request("SR2\\SPHAM_HAM_SR_5D1.PAK"), "with its folder already");
  Check(StartsLike("Sound", "SOUND") && StartsLike("spham_ham_1a.pak", "SPHAM_HAM_") && StartsLike("SPHAM_HAM_", "SPHAM_HAM_"), "in any case");
  Check(!StartsLike("SPHAM", "SPHAM_HAM_") && !StartsLike("SPHAM_HC.PAK", "SPHAM_HAM_"), "another name");
  std::printf("extra_voices_test: %s\n", g_failed ? "failed" : "passed");
  return g_failed ? 1 : 0;
}
