#include "log_privacy.h"
#include <cstdio>
#include <string>

int main() {
  using outrun::log_privacy::Redact;
  int failed = 0;
  auto check = [&](const std::string& got, const char* want, const char* what) {
    if (got != want) {
      std::printf("FAIL %s: got [%s] want [%s]\n", what, got.c_str(), want);
      ++failed;
    }
  };
  const char* p = "C:\\Users\\Pat";
  check(Redact("  Game directory: C:\\Users\\Pat\\OneDrive\\Desktop\\OutRun", p, "%USERPROFILE%", true),
        "  Game directory: %USERPROFILE%\\OneDrive\\Desktop\\OutRun", "Windows path");
  check(Redact("Loaded config from c:/users/pat/OutRun/pc-settings.toml", p, "%USERPROFILE%", true),
        "Loaded config from %USERPROFILE%/OutRun/pc-settings.toml", "other case and slashes");
  check(Redact("Mounted \"C:\\Users\\Pat\" twice: C:\\Users\\Pat", p, "%USERPROFILE%", true),
        "Mounted \"%USERPROFILE%\" twice: %USERPROFILE%", "quoted and at the end");
  check(Redact("C:\\Users\\Patrick\\x and C:\\Users\\Pat2", p, "%USERPROFILE%", true),
        "C:\\Users\\Patrick\\x and C:\\Users\\Pat2", "a longer folder name is someone else's");
  check(Redact("made before in C:\\Users\\Pat\\", "C:\\Users\\Pat\\", "%USERPROFILE%", true),
        "made before in %USERPROFILE%\\", "profile with a trailing slash");
  check(Redact("/home/deck/outrun/logs and /home/Deck/x", "/home/deck", "~", false),
        "~/outrun/logs and /home/Deck/x", "Linux: case counts");
  check(Redact("no paths here", p, "%USERPROFILE%", true), "no paths here", "nothing to do");
  check(Redact("C:\\x", "C:", "%USERPROFILE%", true), "C:\\x", "too short a profile is left alone");
  if (!failed) std::printf("PASS: log privacy\n");
  return failed ? 1 : 0;
}
