// OutRun Online Arcade PC - the update check (Help & Options > Check for
// Updates; docs/UPDATES.md). Adapted from the Perfect Dark XBLA PC port's
// pd_update.h: WinHTTP for HTTPS (winhttp.lib), a small JSON reader, the
// version compare and CNG's SHA-256 (bcrypt.lib). The launcher's own update
// window (setup/portable/Updater.cs, "OutRun Online Arcade.exe --update") does
// the same lookup in C# and installs the release.
//
// The one source is this project's GitHub releases: the latest release's tag
// (vX.Y.Z) and its asset <OUTRUN_UPDATE_ZIP_PREFIX>X.Y.Z.zip, whose SHA-256
// GitHub reports with the asset ("digest": "sha256:..."; a <zip>.sha256 asset
// is used if not). Nothing is sent but the request itself. OUTRUN_UPDATE_API
// (an environment variable, for testing) points the game and the launcher at
// another releases URL: https, or http on 127.0.0.1 / localhost.
//
// Linux: curl (SteamOS and every desktop distribution have it), run as a program,
// for the check only; the release's download is the Linux tarball, which
// "OutRun Online Arcade.sh --update" installs with resources/outrun_update.py
// (that script downloads it and checks GitHub's SHA-256).
#pragma once

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <bcrypt.h>
#include <winhttp.h>
#else
#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif

#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace outrun::update {

// The GitHub repository ("owner/name") and the release ZIP's name before its
// version, from CMake (OUTRUN_UPDATE_REPO, OUTRUN_UPDATE_ZIP_PREFIX); keep them
// equal to setup/portable/Updater.cs. An empty repository means this build has
// no update source (only OUTRUN_UPDATE_API works).
#ifndef OUTRUN_UPDATE_REPO
#define OUTRUN_UPDATE_REPO "CaiusCodes/Outrun-Online-Arcade-XBLA-PC-Recomp"
#endif
#ifndef OUTRUN_UPDATE_ZIP_PREFIX
#define OUTRUN_UPDATE_ZIP_PREFIX "Outrun-Online-Arcade-XBLA-PC-Recomp-v"
#endif
inline const char* const kRepository = OUTRUN_UPDATE_REPO;
inline const char* const kZipPrefix = OUTRUN_UPDATE_ZIP_PREFIX;
// The release's download for this build: the Windows ZIP, or the Linux tarball.
#if defined(_WIN32)
inline const char* const kAssetSuffix = ".zip";
#else
inline const char* const kAssetSuffix = "-linux-x86_64.tar.gz";
#endif

#if defined(_WIN32)
inline std::wstring Widen(const std::string& s) {
  if (s.empty()) return {};
  const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
  std::wstring w(size_t(n), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), &w[0], n);
  return w;
}
inline std::string Narrow(const std::wstring& w) {
  if (w.empty()) return {};
  const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr);
  std::string s(size_t(n), '\0');
  WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), &s[0], n, nullptr, nullptr);
  return s;
}
#else
// (Linux: wchar_t is UTF-32.)
inline std::wstring Widen(const std::string& s) {
  std::wstring w;
  for (size_t i = 0; i < s.size();) {
    const unsigned char c = static_cast<unsigned char>(s[i]);
    const int n = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 1;
    uint32_t v = n == 1 ? c : n == 2 ? (c & 0x1F) : n == 3 ? (c & 0x0F) : (c & 0x07);
    for (int k = 1; k < n && i + size_t(k) < s.size(); ++k) v = (v << 6) | (static_cast<unsigned char>(s[i + size_t(k)]) & 0x3F);
    w += wchar_t(v);
    i += size_t(n);
  }
  return w;
}
inline std::string Narrow(const std::wstring& w) {
  std::string s;
  for (const wchar_t wc : w) {
    const uint32_t c = uint32_t(wc);
    if (c < 0x80) {
      s += char(c);
    } else if (c < 0x800) {
      s += char(0xC0 | (c >> 6)), s += char(0x80 | (c & 0x3F));
    } else if (c < 0x10000) {
      s += char(0xE0 | (c >> 12)), s += char(0x80 | ((c >> 6) & 0x3F)), s += char(0x80 | (c & 0x3F));
    } else {
      s += char(0xF0 | (c >> 18)), s += char(0x80 | ((c >> 12) & 0x3F)), s += char(0x80 | ((c >> 6) & 0x3F)),
          s += char(0x80 | (c & 0x3F));
    }
  }
  return s;
}
#endif

// The releases/latest address: OUTRUN_UPDATE_API if set, else this repository's
// ("" when the build names none).
inline std::wstring ApiUrl() {
#if defined(_WIN32)
  wchar_t buffer[2048] = {};
  const DWORD n = GetEnvironmentVariableW(L"OUTRUN_UPDATE_API", buffer, 2048);
  if (n > 0 && n < 2048) return std::wstring(buffer, n);
#else
  if (const char* api = std::getenv("OUTRUN_UPDATE_API"); api && *api) return Widen(api);
#endif
  if (!*kRepository) return {};
  return L"https://api.github.com/repos/" + Widen(kRepository) + L"/releases/latest";
}

// ---------------------------------------------------------------- JSON --
// Just enough JSON for GitHub's release object.
// (A field is its own struct, complete after Json: libstdc++ refuses a vector of
// std::pair<std::string, Json> inside Json while Json is still incomplete.)
struct JsonField;
struct Json {
  enum Type { kNull, kBool, kNumber, kString, kArray, kObject } type = kNull;
  bool boolean = false;
  double number = 0;
  std::string text;
  std::vector<Json> items;
  std::vector<JsonField> fields;
  const Json* Get(const char* key) const;
  std::string Str(const char* key) const;
};
struct JsonField {
  std::string first;
  Json second;
  JsonField(std::string key, Json value) : first(std::move(key)), second(std::move(value)) {}
};
inline const Json* Json::Get(const char* key) const {
  for (const auto& f : fields)
    if (f.first == key) return &f.second;
  return nullptr;
}
inline std::string Json::Str(const char* key) const {
  const Json* j = Get(key);
  return j && j->type == kString ? j->text : std::string();
}

class JsonParser {
 public:
  explicit JsonParser(const std::string& s) : s_(s) {}
  bool Parse(Json& out) {
    if (!Value(out, 0)) return false;
    Space();
    return i_ == s_.size();
  }

 private:
  void Space() {
    while (i_ < s_.size() && (s_[i_] == ' ' || s_[i_] == '\n' || s_[i_] == '\r' || s_[i_] == '\t')) ++i_;
  }
  bool Literal(const char* word) {
    const size_t n = std::strlen(word);
    if (s_.compare(i_, n, word) != 0) return false;
    i_ += n;
    return true;
  }
  static void Utf8(std::string& out, uint32_t c) {
    if (c < 0x80) {
      out += char(c);
    } else if (c < 0x800) {
      out += char(0xC0 | (c >> 6)), out += char(0x80 | (c & 0x3F));
    } else if (c < 0x10000) {
      out += char(0xE0 | (c >> 12)), out += char(0x80 | ((c >> 6) & 0x3F)), out += char(0x80 | (c & 0x3F));
    } else {
      out += char(0xF0 | (c >> 18)), out += char(0x80 | ((c >> 12) & 0x3F));
      out += char(0x80 | ((c >> 6) & 0x3F)), out += char(0x80 | (c & 0x3F));
    }
  }
  bool Hex4(uint32_t& v) {
    if (i_ + 4 > s_.size()) return false;
    v = 0;
    for (int k = 0; k < 4; ++k) {
      const char c = s_[i_++];
      v <<= 4;
      if (c >= '0' && c <= '9') v |= uint32_t(c - '0');
      else if (c >= 'a' && c <= 'f') v |= uint32_t(c - 'a' + 10);
      else if (c >= 'A' && c <= 'F') v |= uint32_t(c - 'A' + 10);
      else return false;
    }
    return true;
  }
  bool String(std::string& out) {
    if (i_ >= s_.size() || s_[i_] != '"') return false;
    ++i_;
    while (i_ < s_.size()) {
      const char c = s_[i_++];
      if (c == '"') return true;
      if (c != '\\') {
        out += c;
        continue;
      }
      if (i_ >= s_.size()) return false;
      const char e = s_[i_++];
      switch (e) {
        case '"': out += '"'; break;
        case '\\': out += '\\'; break;
        case '/': out += '/'; break;
        case 'b': out += '\b'; break;
        case 'f': out += '\f'; break;
        case 'n': out += '\n'; break;
        case 'r': out += '\r'; break;
        case 't': out += '\t'; break;
        case 'u': {
          uint32_t c1 = 0;
          if (!Hex4(c1)) return false;
          if (c1 >= 0xD800 && c1 < 0xDC00 && i_ + 6 <= s_.size() && s_[i_] == '\\' && s_[i_ + 1] == 'u') {
            i_ += 2;
            uint32_t c2 = 0;
            if (!Hex4(c2)) return false;
            c1 = 0x10000 + ((c1 - 0xD800) << 10) + (c2 - 0xDC00);
          }
          Utf8(out, c1);
          break;
        }
        default: return false;
      }
    }
    return false;
  }
  bool Value(Json& out, int depth) {
    if (depth > 64) return false;
    Space();
    if (i_ >= s_.size()) return false;
    const char c = s_[i_];
    if (c == '{') {
      ++i_;
      out.type = Json::kObject;
      Space();
      if (i_ < s_.size() && s_[i_] == '}') return ++i_, true;
      for (;;) {
        Space();
        std::string key;
        if (!String(key)) return false;
        Space();
        if (i_ >= s_.size() || s_[i_++] != ':') return false;
        Json v;
        if (!Value(v, depth + 1)) return false;
        out.fields.emplace_back(std::move(key), std::move(v));
        Space();
        if (i_ >= s_.size()) return false;
        if (s_[i_] == ',') { ++i_; continue; }
        if (s_[i_] == '}') return ++i_, true;
        return false;
      }
    }
    if (c == '[') {
      ++i_;
      out.type = Json::kArray;
      Space();
      if (i_ < s_.size() && s_[i_] == ']') return ++i_, true;
      for (;;) {
        Json v;
        if (!Value(v, depth + 1)) return false;
        out.items.push_back(std::move(v));
        Space();
        if (i_ >= s_.size()) return false;
        if (s_[i_] == ',') { ++i_; continue; }
        if (s_[i_] == ']') return ++i_, true;
        return false;
      }
    }
    if (c == '"') {
      out.type = Json::kString;
      return String(out.text);
    }
    if (Literal("true")) return out.type = Json::kBool, out.boolean = true, true;
    if (Literal("false")) return out.type = Json::kBool, true;
    if (Literal("null")) return out.type = Json::kNull, true;
    const size_t start = i_;
    while (i_ < s_.size() && std::strchr("+-0123456789.eE", s_[i_])) ++i_;
    if (i_ == start) return false;
    out.type = Json::kNumber;
    out.number = std::strtod(s_.substr(start, i_ - start).c_str(), nullptr);
    return true;
  }
  const std::string& s_;
  size_t i_ = 0;
};

// ------------------------------------------------------------ versions --
// "0.9.1", "v0.9.1", "0.9.0a", "0.9.0a-test5": the numbers, then a letter
// (none < a < b), then a pre-release part after '-' (any pre-release is older
// than the same version without one). <0, 0, >0 like strcmp.
inline int CompareVersions(std::string a, std::string b) {
  auto split = [](std::string v, std::vector<int>& nums, std::string& letter, std::string& pre) {
    if (!v.empty() && (v[0] == 'v' || v[0] == 'V')) v.erase(0, 1);
    const size_t dash = v.find('-');
    if (dash != std::string::npos) pre = v.substr(dash + 1), v = v.substr(0, dash);
    size_t i = 0;
    while (i < v.size()) {
      int n = 0;
      bool any = false;
      while (i < v.size() && v[i] >= '0' && v[i] <= '9') n = n * 10 + (v[i++] - '0'), any = true;
      if (any) nums.push_back(n);
      if (i < v.size() && v[i] == '.') { ++i; continue; }
      if (i < v.size()) { letter = v.substr(i); break; }
    }
  };
  std::vector<int> na, nb;
  std::string la, lb, pa, pb;
  split(a, na, la, pa);
  split(b, nb, lb, pb);
  for (size_t i = 0; i < std::max(na.size(), nb.size()); ++i) {
    const int x = i < na.size() ? na[i] : 0, y = i < nb.size() ? nb[i] : 0;
    if (x != y) return x < y ? -1 : 1;
  }
  if (la != lb) return la < lb ? -1 : 1;
  if (pa.empty() != pb.empty()) return pa.empty() ? 1 : -1;
  if (pa != pb) return pa < pb ? -1 : 1;
  return 0;
}

// ---------------------------------------------------------------- HTTP --
#if !defined(_WIN32)
// Linux: GET `url` (following redirects) into `body` with curl: https only, or
// plain http on 127.0.0.1 / localhost (a test server through OUTRUN_UPDATE_API),
// redirects held to the same. (No `file` or `progress` here: the Linux release
// downloads with outrun_update.py.)
inline bool HttpGet(const std::wstring& url, const std::wstring& agent, std::string* body, void* /*file*/,
                    const std::function<bool(uint64_t, uint64_t)>& /*progress*/, std::string& error) {
  const std::string address = Narrow(url);
  const bool local = (address.rfind("http://127.0.0.1:", 0) == 0 || address.rfind("http://127.0.0.1/", 0) == 0 ||
                      address.rfind("http://localhost:", 0) == 0 || address.rfind("http://localhost/", 0) == 0) &&
                     address.find('@') == std::string::npos;
  if (!local && address.rfind("https://", 0) != 0) {
    error = "only HTTPS addresses are allowed";
    return false;
  }
  const std::string proto = local ? "=http" : "=https";
  std::vector<std::string> args = {"curl", "--silent", "--show-error", "--fail", "--location", "--max-time", "30",
                                   "--max-filesize", "8388608", "--proto", proto, "--proto-redir", proto,
                                   "--user-agent", Narrow(agent), "--header",
                                   "Accept: application/vnd.github+json, application/octet-stream", "--", address};
  std::vector<char*> argv;
  for (auto& a : args) argv.push_back(a.data());
  argv.push_back(nullptr);
  int out[2];
#if defined(__APPLE__)
  // No pipe2 before macOS 26: a plain pipe, then close-on-exec on each end.
  if (pipe(out) != 0) {
    error = "networking could not start";
    return false;
  }
  if (fcntl(out[0], F_SETFD, FD_CLOEXEC) < 0 || fcntl(out[1], F_SETFD, FD_CLOEXEC) < 0) {
    close(out[0]);
    close(out[1]);
    error = "networking could not start";
    return false;
  }
#else
  if (pipe2(out, O_CLOEXEC) != 0) {
    error = "networking could not start";
    return false;
  }
#endif
  posix_spawn_file_actions_t actions;
  posix_spawn_file_actions_init(&actions);
  posix_spawn_file_actions_adddup2(&actions, out[1], 1);
  posix_spawn_file_actions_addopen(&actions, 2, "/dev/null", O_WRONLY, 0);
  pid_t child = 0;
  const int spawned = posix_spawnp(&child, "curl", &actions, nullptr, argv.data(), environ);
  posix_spawn_file_actions_destroy(&actions);
  close(out[1]);
  if (spawned != 0) {
    close(out[0]);
    error = "curl is not installed";
    return false;
  }
  std::string data;
  char chunk[1 << 14];
  for (;;) {
    const ssize_t got = read(out[0], chunk, sizeof(chunk));
    if (got < 0 && errno == EINTR) continue;
    if (got <= 0) break;
    if (data.size() < (8u << 20)) data.append(chunk, size_t(got));
  }
  close(out[0]);
  int status = 0;
  while (waitpid(child, &status, 0) < 0 && errno == EINTR) {
  }
  const int code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
  if (code != 0) {
    error = code == 6 || code == 7 ? "could not reach GitHub (no internet connection?)"
            : code == 28           ? "GitHub did not answer in time"
            : code == 22           ? "GitHub refused the request (too many checks? try again in an hour)"
                                   : "the check failed (curl " + std::to_string(code) + ")";
    return false;
  }
  if (data.size() >= (8u << 20)) {
    error = "the answer was too large";
    return false;
  }
  if (body) *body = std::move(data);
  return true;
}
#else
// GET `url` (following redirects) into `body` or, with `file`, into that
// file. `progress(done, total)` (total 0 if unknown) may return false to stop.
inline bool HttpGet(const std::wstring& url, const std::wstring& agent, std::string* body, HANDLE file,
                    const std::function<bool(uint64_t, uint64_t)>& progress, std::string& error) {
  URL_COMPONENTS parts = {sizeof(parts)};
  wchar_t host[256] = {}, path[4096] = {};
  parts.lpszHostName = host;
  parts.dwHostNameLength = 256;
  parts.lpszUrlPath = path;
  parts.dwUrlPathLength = 4096;
  wchar_t extra[4096] = {};
  parts.lpszExtraInfo = extra;
  parts.dwExtraInfoLength = 4096;
  if (!WinHttpCrackUrl(url.c_str(), 0, 0, &parts)) {
    error = "bad address";
    return false;
  }
  const bool secure = parts.nScheme == INTERNET_SCHEME_HTTPS;
  if (!secure && std::wstring(host) != L"127.0.0.1" && std::wstring(host) != L"localhost") {
    error = "only HTTPS addresses are allowed";
    return false;
  }
  HINTERNET session = WinHttpOpen(agent.c_str(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                                  WINHTTP_NO_PROXY_BYPASS, 0);
  if (!session)  // (before Windows 8.1)
    session = WinHttpOpen(agent.c_str(), WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME,
                          WINHTTP_NO_PROXY_BYPASS, 0);
  if (!session) {
    error = "networking could not start";
    return false;
  }
  WinHttpSetTimeouts(session, 15000, 15000, 20000, 30000);
  bool ok = false;
  HINTERNET connect = WinHttpConnect(session, host, parts.nPort, 0);
  HINTERNET request = connect ? WinHttpOpenRequest(connect, L"GET", (std::wstring(path) + extra).c_str(), nullptr,
                                                   WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                                   secure ? WINHTTP_FLAG_SECURE : 0)
                              : nullptr;
  do {
    if (!request) {
      error = "could not reach the server";
      break;
    }
    const wchar_t* headers = L"Accept: application/vnd.github+json, application/octet-stream\r\n";
    if (!WinHttpSendRequest(request, headers, DWORD(-1), WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(request, nullptr)) {
      error = "could not reach GitHub (no internet connection?)";
      break;
    }
    DWORD status = 0, size = sizeof(status);
    WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                        &status, &size, WINHTTP_NO_HEADER_INDEX);
    if (status != 200) {
      error = status == 404   ? "no release was found"
              : status == 403 || status == 429 ? "GitHub is busy (too many checks); try again in an hour"
                                               : "the server answered " + std::to_string(status);
      break;
    }
    uint64_t total = 0;
    wchar_t length[32] = {};
    DWORD length_size = sizeof(length);
    if (WinHttpQueryHeaders(request, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX, length,
                            &length_size, WINHTTP_NO_HEADER_INDEX))
      total = _wcstoui64(length, nullptr, 10);
    uint64_t done = 0;
    std::vector<char> chunk(1 << 16);
    ok = true;
    for (;;) {
      DWORD got = 0;
      if (!WinHttpReadData(request, chunk.data(), DWORD(chunk.size()), &got)) {
        error = "the download was interrupted";
        ok = false;
        break;
      }
      if (got == 0) break;
      if (file) {
        DWORD written = 0;
        if (!WriteFile(file, chunk.data(), got, &written, nullptr) || written != got) {
          error = "could not write the download (disk full?)";
          ok = false;
          break;
        }
      } else if (body) {
        body->append(chunk.data(), got);
        if (body->size() > (8u << 20)) {
          error = "the answer was too large";
          ok = false;
          break;
        }
      }
      done += got;
      if (progress && !progress(done, total)) {
        error = "cancelled";
        ok = false;
        break;
      }
    }
    if (ok && total && done != total) {
      error = "the download was incomplete";
      ok = false;
    }
  } while (false);
  if (request) WinHttpCloseHandle(request);
  if (connect) WinHttpCloseHandle(connect);
  WinHttpCloseHandle(session);
  return ok;
}
#endif  // _WIN32

// ------------------------------------------------------------- release --
struct Release {
  std::string version;   // "0.9.2" (the tag without its v)
  std::string page;      // the release's web page
  std::string zip_name, zip_url, sha256;  // sha256: 64 lowercase hex digits
  uint64_t zip_size = 0;
};

inline std::string Lower(std::string s) {
  for (char& c : s) c = char(c >= 'A' && c <= 'Z' ? c + 32 : c);
  return s;
}

inline bool IsSha256(const std::string& s) {
  if (s.size() != 64) return false;
  for (char c : s)
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
  return true;
}

// The latest release: its version and its download (the ZIP, or the Linux
// tarball) with its SHA-256.
inline bool LatestRelease(Release& out, const std::wstring& agent, std::string& error) {
  const std::wstring api = ApiUrl();
  if (api.empty()) {
    error = "this copy has no update address";
    return false;
  }
  std::string body;
  if (!HttpGet(api, agent, &body, nullptr, {}, error)) return false;
  Json root;
  if (!JsonParser(body).Parse(root) || root.type != Json::kObject) {
    error = "GitHub's answer could not be read";
    return false;
  }
  out = Release{};
  out.version = root.Str("tag_name");
  if (!out.version.empty() && (out.version[0] == 'v' || out.version[0] == 'V')) out.version.erase(0, 1);
  out.page = root.Str("html_url");
  if (out.version.empty()) {
    error = "the latest release has no version";
    return false;
  }
  const Json* assets = root.Get("assets");
  const std::string want = kZipPrefix + out.version + kAssetSuffix;
  std::string sha_url;
  if (assets && assets->type == Json::kArray) {
    for (const Json& a : assets->items) {
      const std::string name = a.Str("name");
      if (name == want) {
        out.zip_name = name;
        out.zip_url = a.Str("browser_download_url");
        const Json* size = a.Get("size");
        if (size && size->type == Json::kNumber) out.zip_size = uint64_t(size->number);
        const std::string digest = Lower(a.Str("digest"));
        if (digest.rfind("sha256:", 0) == 0) out.sha256 = digest.substr(7);
      } else if (name == want + ".sha256") {
        sha_url = a.Str("browser_download_url");
      }
    }
  }
  if (out.zip_url.empty()) {
    error = "the latest release (v" + out.version + ") has no " + want;
    return false;
  }
  if (!IsSha256(out.sha256) && !sha_url.empty()) {
    std::string text;
    if (HttpGet(Widen(sha_url), agent, &text, nullptr, {}, error)) out.sha256 = Lower(text.substr(0, 64));
  }
  if (!IsSha256(out.sha256)) {
    error = "the release's checksum is missing, so the download could not be checked";
    return false;
  }
  return true;
}

#if defined(_WIN32)
// SHA-256 of a file, as 64 lowercase hex digits ("" on failure).
inline std::string FileSha256(const std::wstring& path) {
  HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                            FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
  if (file == INVALID_HANDLE_VALUE) return {};
  std::string hex;
  BCRYPT_ALG_HANDLE alg = nullptr;
  BCRYPT_HASH_HANDLE hash = nullptr;
  if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0 &&
      BCryptCreateHash(alg, &hash, nullptr, 0, nullptr, 0, 0) == 0) {
    std::vector<unsigned char> buffer(1 << 20);
    DWORD got = 0;
    bool ok = true;
    while (ReadFile(file, buffer.data(), DWORD(buffer.size()), &got, nullptr) && got) {
      if (BCryptHashData(hash, buffer.data(), got, 0) != 0) { ok = false; break; }
    }
    unsigned char digest[32];
    if (ok && BCryptFinishHash(hash, digest, 32, 0) == 0) {
      static const char kHex[] = "0123456789abcdef";
      for (unsigned char b : digest) hex += kHex[b >> 4], hex += kHex[b & 15];
    }
  }
  if (hash) BCryptDestroyHash(hash);
  if (alg) BCryptCloseAlgorithmProvider(alg, 0);
  CloseHandle(file);
  return hex;
}
#endif  // _WIN32

}  // namespace outrun::update
