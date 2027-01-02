// The test driver (test_driver.h).
//
// What it reads (found in the game's code and a race's memory, 31 Dec 2026):
//  - The player's car, 0x8281CCE0: +0x14 position, +0x70 matrix (rows right, up, back), +92 road area (0 stage, 1 fork
//    or goal), +100 u16 road section, +0x20 the way it moved in the last step, +0x1F8 speed in km/h. Traffic: pointers at
//    0x82817160 + 56 * slot (8-31) to the same structure, in use when (byte 0x828358E0 + slot & 3) == 2.
//  - The road, per area: polygons at [0x82817018 + 4 * area], 64 bytes each: four corners (x, y, z), centre, u16 flags,
//    u16 heading (65536 = a full turn to the left, 0 = -z). The first [header + 12] of them are the driving surface;
//    [0x82817128 + 4 * area] has their section numbers, [0x82817048 + 4 * area] the header. Area frames (row vectors):
//    0x82851090 (stage), 0x82851400 (fork).
//  - The current stage's record [0x828513F0]: +0x2C/+0x30 next stages (-1, -1 = goal). The countdown
//    0x82851A70, 1/60 s. The goal is reached: byte 0x8285160B.
//
// How it drives: per area it makes one line through the road from section to section, as straight as the road's edges
// allow; it steers to a point of that line some way ahead, lifts and brakes for what is too tight for the speed, and moves
// over for slower cars. The numbers (Tuning) can be changed with outrun_test_driver_tune.
#include "test_driver.h"
#include "test_script.h"  // (before windows.h, whose macros clash with rex/input)
#include "generated/default/outrun_init.h"
#include "input_bindings.h"
#include "win32_compat.h"
#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

REXCVAR_DEFINE_STRING(outrun_test_driver, "", "OutRun/Diagnostics",
                      "Background tests: the scripted pad drives the race by itself; the forks to take, L or R per fork "
                      "(e.g. LRLR); needs outrun_test_script; never set in a release")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_STRING(outrun_test_driver_tune, "", "OutRun/Diagnostics",
                      "Background tests: the test driver's numbers, name=value with spaces between (test_driver.cpp)")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_INT32(outrun_test_driver_goal_frames, 0, "OutRun/Diagnostics",
                     "Background tests: save this many frames in a row, one game step each, from a second before the goal "
                     "(gpu_native_interp_dump)")
    .range(0, 2000)
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_STRING(outrun_test_driver_walls, "", "OutRun/Diagnostics",
                      "Background tests: drive into the road's edge and then away again, checkpoints passed:section:L or R:km/h, "
                      "commas between (e.g. 3:380:R:120,3:400:L:60)")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_INT32(outrun_test_driver_shots, 0, "OutRun/Diagnostics",
                     "Background tests: pictures the test driver takes of every stage, spread over its length, and one of the fork or "
                     "goal behind it (screenshots\\s<stage>-<number>.bmp)")
    .range(0, 20)
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
extern std::atomic<uint64_t> g_game_steps;

namespace outrun::test_driver {
namespace {
constexpr uint32_t kCar = 0x8281CCE0, kSlots = 0x82817160, kSlotStride = 56, kSlotFlags = 0x828358E0;
constexpr uint32_t kPolygons = 0x82817018, kSections = 0x82817128, kHeaders = 0x82817048;
constexpr uint32_t kStage = 0x828513F0, kCountdown = 0x82851A70, kGoalReached = 0x8285160B;
constexpr std::array<uint32_t, 2> kFrames = {0x82851090, 0x82851400};

struct Tuning {
  double look = 0.42, look_least = 14;  // seconds and units (0.63 m) ahead for the point steered to
  double gain = 1.0;                    // times the stick that the way there needs
  double damp = 0.0;                    // stick per radian a second of the car's own turning
  double steer = 0.73;                  // what full stick turns at 200 km/h, radians a second; falls with speed (power 0.75)
  double grip = 1.10;                   // the most the car gets round a bend, radians a second, at `grip_at` km/h
  double grip_at = 200, grip_fall = 0.6;  // and how it falls with speed (power)
  double brake = 42;                    // units a second a second
  double margin = 4.5;                  // from the edge of the road
  double room = 6.5;                    // to the middle of another car
  double lift = 6, press = 22;          // km/h too fast: off the gas; brake
  double top = 400;                     // km/h
};
Tuning g_tune;

uint8_t* Base() {
  static uint8_t* const base = rex::system::kernel_state()->memory()->virtual_membase();
  return base;
}
uint32_t U32(uint32_t at) { uint8_t* base = Base(); return REX_LOAD_U32(at); }
uint16_t U16(uint32_t at) { uint8_t* base = Base(); return REX_LOAD_U16(at); }
uint8_t U8(uint32_t at) { return Base()[at]; }
double F(uint32_t at) { return double(std::bit_cast<float>(U32(at))); }

struct V { double x = 0, z = 0; };
V operator+(V a, V b) { return {a.x + b.x, a.z + b.z}; }
V operator-(V a, V b) { return {a.x - b.x, a.z - b.z}; }
V operator*(V a, double k) { return {a.x * k, a.z * k}; }
double Dot(V a, V b) { return a.x * b.x + a.z * b.z; }
double Length(V a) { return std::hypot(a.x, a.z); }

struct Frame {  // of an area; the courses only turn about the vertical
  V x, z, at;
  V Out(V p) const { return x * p.x + z * p.z + at; }
};
Frame FrameOf(int area) {
  const uint32_t m = kFrames[size_t(area)];
  return {{F(m), F(m + 8)}, {F(m + 32), F(m + 40)}, {F(m + 48), F(m + 56)}};
}

struct Point {
  V middle, side;             // side: a unit to the right
  double left = 0, right = 0;  // the road's edges along `side`, from the middle
  double line = 0;             // the line's place along `side`
  double y = 0;                // height of the middle
  int section = 0;
};

// The road of one area in its own frame.
struct Road {
  uint32_t polygons = 0, count = 0, check = 0;
  int turn = 0;  // the fork's way: -1 left, 1 right, 0 no fork
  std::vector<Point> points;
};
std::array<Road, 2> g_roads;

uint32_t Check(uint32_t polygons, uint32_t count) {  // (the loader reuses addresses)
  uint32_t sum = count;
  for (const uint32_t i : {0u, count / 3, count / 2, count - 1})
    for (uint32_t k = 0; k < 64; k += 4) sum = sum * 31 + U32(polygons + i * 64 + k);
  return sum;
}

// As straight as the edges allow: the sum of the squared bends made small, by going down its slope; first on every 16th
// section, then finer, so long bends settle quickly too.
void Straighten(std::vector<Point>& p) {
  const int n = int(p.size());
  std::vector<V> at, bend;
  for (int stride = 16; stride >= 1; stride /= 2) {
    const int count = (n - 1) / stride + 1;
    if (count < 5) continue;
    at.assign(size_t(count), {});
    bend.assign(size_t(count), {});
    for (int pass = 0; pass < 400; ++pass) {
      for (int i = 0; i < count; ++i) at[size_t(i)] = p[size_t(i * stride)].middle + p[size_t(i * stride)].side * p[size_t(i * stride)].line;
      for (int i = 1; i + 1 < count; ++i) bend[size_t(i)] = at[size_t(i - 1)] - at[size_t(i)] * 2 + at[size_t(i + 1)];
      for (int i = 1; i + 1 < count; ++i) {
        Point& q = p[size_t(i * stride)];
        const V slope = bend[size_t(i - 1)] - bend[size_t(i)] * 2 + bend[size_t(i + 1)];
        const double least = q.left + g_tune.margin, most = q.right - g_tune.margin;
        q.line = least < most ? std::clamp(q.line - 0.11 * Dot(slope, q.side), least, most) : 0;
      }
    }
    for (int i = 0; stride > 1 && i + 1 < count; ++i)  // the sections between
      for (int k = 1; k < stride; ++k) {
        const double t = double(k) / stride;
        p[size_t(i * stride + k)].line = p[size_t(i * stride)].line * (1 - t) + p[size_t((i + 1) * stride)].line * t;
      }
  }
}

void Build(Road& road, int area, int turn) {
  const uint32_t polygons = U32(kPolygons + uint32_t(area) * 4), sections = U32(kSections + uint32_t(area) * 4);
  const uint32_t header = U32(kHeaders + uint32_t(area) * 4);
  const uint32_t count = header ? U32(header + 12) : 0;
  if (!polygons || !sections || count < 4 || count > 20000) {
    road = {};
    return;
  }
  const uint32_t check = Check(polygons, count);
  if (road.polygons == polygons && road.count == count && road.check == check && road.turn == turn) return;
  road = {polygons, count, check, turn, {}};
  std::vector<std::vector<uint32_t>> by;
  for (uint32_t i = 0; i < count; ++i) {
    const uint16_t section = U16(sections + i * 2);
    if (section > 4000) return;
    if (by.size() <= section) by.resize(section + 1u);
    by[section].push_back(polygons + i * 64);
  }
  int number = -1, halves = 0;
  for (auto& list : by) {
    ++number;
    if (turn && area == 1) {
      const auto other = [&](uint32_t at) { return F(at + 48) * turn < -2; };
      if (std::any_of(list.begin(), list.end(), [&](uint32_t at) { return !other(at); })) std::erase_if(list, other);
    }
    if (list.empty()) continue;
    V middle, ahead;
    double y = 0;
    for (const uint32_t at : list) {
      y += F(at + 52) / double(list.size());
      middle = middle + V{F(at + 48), F(at + 56)};
      const double angle = U16(at + 62) * (6.283185307 / 65536);
      ahead = ahead + V{-std::sin(angle), -std::cos(angle)};
    }
    middle = middle * (1.0 / double(list.size()));
    const double length = Length(ahead);
    if (length < 1e-3) continue;
    Point p;
    p.section = number;
    p.y = y;
    p.side = V{-ahead.z, ahead.x} * (1 / length);
    std::vector<std::pair<double, double>> parts;  // edges of each piece across the road
    for (const uint32_t at : list) {
      double l = 1e9, r = -1e9;
      for (uint32_t k = 0; k < 4; ++k) {
        const double s = Dot(V{F(at + k * 12), F(at + k * 12 + 8)} - middle, p.side);
        l = std::min(l, s);
        r = std::max(r, s);
      }
      parts.push_back({l, r});
    }
    std::sort(parts.begin(), parts.end());
    // Two roads side by side with a rail between them (Florida): the left one only.
    const double left = parts.front().first;
    double right = parts.front().second;
    bool split = false;
    for (const auto& [l, r] : parts) {
      if (l > right + 4) {
        split = true;
        break;
      }
      right = std::max(right, r);
    }
    halves += split;
    p.middle = middle + p.side * ((left + right) / 2);
    p.left = (left - right) / 2;
    p.right = -p.left;
    road.points.push_back(p);
  }
  Straighten(road.points);
  double narrow = 1e9;
  for (const auto& p : road.points) narrow = std::min(narrow, p.right * 2);
  REXLOG_INFO("Test driver: {} road of {} sections{}, narrowest {:.0f}{}", !area ? "stage" : turn ? "fork" : "goal", road.points.size(),
              turn < 0 ? ", left" : turn > 0 ? ", right" : "", narrow,
              halves ? fmt::format(", {} sections of it in two halves (the left one)", halves) : "");
}

struct Ahead {  // the way in front of the car, in the game's frame
  V at, side;
  double left, right, line, from;  // from: units along the way from the car
};
std::vector<Ahead> g_way;

void AddRoad(int area, size_t first, double reach) {
  const Frame frame = FrameOf(area);
  const auto& points = g_roads[size_t(area)].points;
  for (size_t i = first; i < points.size(); ++i) {
    const Point& p = points[i];
    const V at = frame.Out(p.middle), side = frame.Out(p.middle + p.side) - at;
    double from = 0;
    if (!g_way.empty()) {
      const V last = g_way.back().at + g_way.back().side * g_way.back().line;
      const double step = Length(at + side * p.line - last);
      if (i == first && step > 60) return;  // (this area doesn't join on here: the next one isn't loaded yet)
      from = g_way.back().from + step;
    }
    g_way.push_back({at, side, p.left, p.right, p.line, from});
    if (from > reach) return;
  }
}

void ReadTuning() {
  const std::string text = REXCVAR_GET(outrun_test_driver_tune);
  const std::array<std::pair<const char*, double*>, 14> names = {{{"look", &g_tune.look},
                                                                  {"look_least", &g_tune.look_least},
                                                                  {"gain", &g_tune.gain},
                                                                  {"damp", &g_tune.damp},
                                                                  {"grip", &g_tune.grip},
                                                                  {"grip_at", &g_tune.grip_at},
                                                                  {"grip_fall", &g_tune.grip_fall},
                                                                  {"steer", &g_tune.steer},
                                                                  {"brake", &g_tune.brake},
                                                                  {"margin", &g_tune.margin},
                                                                  {"room", &g_tune.room},
                                                                  {"lift", &g_tune.lift},
                                                                  {"press", &g_tune.press},
                                                                  {"top", &g_tune.top}}};
  for (size_t at = 0; at < text.size();) {
    const size_t end = std::min(text.find(' ', at), text.size());
    const std::string item = text.substr(at, end - at);
    at = end + 1;
    const size_t eq = item.find('=');
    if (eq == std::string::npos) continue;
    for (const auto& [name, value] : names)
      if (item.compare(0, eq, name) == 0) *value = std::atof(item.c_str() + eq + 1);
  }
}

// How the road of a stage joins the fork or goal behind it: logged once per stage, when the car is near the end.
void Join(size_t depth, bool goal_next, size_t left) {
  static size_t done = SIZE_MAX;
  if (done == depth || left > 12) return;
  done = depth;
  const auto &a = g_roads[0].points, &b = g_roads[1].points;
  const char* what = goal_next ? "goal" : "fork";
  if (b.empty()) {
    REXLOG_WARN("Test driver: OPEN END: stage {} has no {} ground behind section {}", depth + 1, what, a.back().section);
    return;
  }
  const Frame f0 = FrameOf(0), f1 = FrameOf(1);
  const V end = f0.Out(a.back().middle), start = f1.Out(b.front().middle);
  REXLOG_INFO("Test driver: stage {} joins its {}: {:.1f} units from the last section's middle to the first one's, {:.2f} up, roads {:.1f} "
              "and {:.1f} wide", depth + 1, what, Length(start - end), b.front().y + F(kFrames[1] + 52) - a.back().y - F(kFrames[0] + 52),
              a.back().right * 2, b.front().right * 2);
}

constexpr double kUnits = 1.587 / 3.6;  // units a second per km/h, as the speedometer shows them

// The pad for this step, and what the log needs.
struct Pad { double stick = 0; bool gas = true, brake = false; };
struct Run {
  bool on = false, goal = false, over = false, frames = false;
  uint32_t left = 0;     // the countdown at the last step
  uint64_t start = 0;
  int checkpoints = 0;
  V heading;
  std::FILE* file = nullptr;
  int shots = 0, stage = 1;  // pictures of this stage; which one it is
  bool behind = false;       // in the fork or goal behind it
  double longest = 0;  // between two game steps of this stage, ms
  int longest_section = 0;
};
Run g_run;

// Pictures (outrun_test_driver_shots): at even distances through the stage, the last one in the fork or goal area.
void Shots(int area, double part) {
  const int count = REXCVAR_GET(outrun_test_driver_shots);
  if (!count || !test_script::shotHandler) return;
  if (area == 0 && g_run.behind) ++g_run.stage, g_run.shots = 0;
  g_run.behind = area == 1;
  if (area == 1) g_run.shots = std::max(g_run.shots, count);
  const bool due = g_run.shots < count ? area == 0 && part >= (g_run.shots + 0.5) / count : g_run.shots == count && area == 1 && part > 0.04;
  if (!due) return;
  ++g_run.shots;
  char name[32];
  std::snprintf(name, sizeof(name), "s%02d-%d", g_run.stage, g_run.shots);
  test_script::shotHandler(name);
}

// The longest time between two game steps of the stage just driven, then from zero again.
std::string Longest() {
  char text[64];
  std::snprintf(text, sizeof(text), "longest step %.0f ms (section %d)", g_run.longest, g_run.longest_section);
  g_run.longest = 0;
  return text;
}

// Wall tests (outrun_test_driver_walls): into the edge of the road at a speed, two seconds against it on full gas, two
// seconds back with the wheel turned the other way, then on. The same way back is the driver's own when it is stuck.
struct Wall { int checkpoints = 0, section = 0, side = 1; double kmh = 100; };
struct WallTest {
  std::vector<Wall> list;
  size_t next = 0;
  int phase = 0;  // 0 none, 1 to the edge, 2 against it, 3 back, 4 away
  uint64_t since = 0, touched = 0, slow = 0, back = 0;
  int back_side = 1;
  double at_kmh = 0, last_kmh = 0, tilt = 0, backwards = 0;
} g_wall;

void ReadWalls() {
  std::string text = REXCVAR_GET(outrun_test_driver_walls) + ",";
  for (size_t at = 0, end; (end = text.find(',', at)) != std::string::npos; at = end + 1) {
    Wall w;
    char side = 'R';
    if (std::sscanf(text.substr(at, end - at).c_str(), "%d:%d:%c:%lf", &w.checkpoints, &w.section, &side, &w.kmh) != 4) continue;
    w.side = (side | 0x20) == 'l' ? -1 : 1;
    g_wall.list.push_back(w);
  }
}

double Tilt() { return std::acos(std::clamp(F(kCar + 0x84), -1.0, 1.0)) * 57.29578; }  // of the car, degrees

void Walls(Pad& pad, uint64_t step, int area, int section, double kmh, double place, double half, double along) {
  WallTest& w = g_wall;
  const double fell = w.last_kmh - kmh;
  w.last_kmh = kmh;
  if (w.phase) {
    w.tilt = std::max(w.tilt, Tilt());
    w.backwards = std::max(w.backwards, -along);
  }
  if (w.phase == 0 && w.next < w.list.size()) {
    const Wall& test = w.list[w.next];
    if (g_run.checkpoints == test.checkpoints && area == 0 && section >= test.section) {
      w.phase = 1;
      w.since = step;
      w.tilt = w.backwards = 0;
    }
  }
  if (w.phase == 1) {
    const Wall& test = w.list[w.next];
    pad.stick = test.side;
    pad.gas = kmh < test.kmh;
    pad.brake = kmh > test.kmh + 15;
    if (fell > 8 || (place * test.side > half - 2.5 && step - w.since > 20) || step - w.since > 300) {
      w.at_kmh = kmh + std::max(fell, 0.0);
      w.phase = 2;
      w.touched = w.since = step;
    }
  } else if (w.phase == 2) {
    pad.stick = w.list[w.next].side;
    pad.gas = true;
    pad.brake = false;
    if (step - w.since > 120) w.phase = 3, w.since = step;
  } else if (w.phase == 3) {
    pad.stick = -w.list[w.next].side;
    pad.gas = false;
    pad.brake = true;
    if (step - w.since > 120) w.phase = 4, w.since = step;
  } else if (w.phase == 4 && ((kmh > 80 && std::abs(place) < half - 3) || step - w.since > 1200)) {
    const Wall& test = w.list[w.next];
    REXLOG_INFO("Test driver: wall {} at section {} {}, {:.0f} km/h: {} {:.1f} s after letting go ({:.1f} s after the touch), "
                "most tilt {:.0f} degrees, backwards up to {:.0f} km/h", w.next + 1, test.section, test.side < 0 ? "left" : "right",
                w.at_kmh, kmh > 80 ? "away at 80 km/h" : "STILL SLOW", double(step - w.since) / 60, double(step - w.touched) / 60,
                w.tilt, w.backwards);
    w.phase = 0;
    ++w.next;
  }
  // Stuck without a test: two seconds under 25 km/h on the gas. Back for a second and a half, wheel away from the edge.
  if (w.phase == 0 && !g_run.over && step - g_run.start > 600 && kmh < 25) ++w.slow;
  else w.slow = 0;
  if (w.slow > 120) {
    w.back = step + 90;
    w.slow = 0;
    w.back_side = place > 0 ? -1 : 1;
    REXLOG_INFO("Test driver: stuck in area {}, section {}, place {:.1f} of {:.1f}: back and on", area, section, place, half);
  }
  if (step < w.back) {
    pad.stick = w.back_side;
    pad.gas = false;
    pad.brake = true;
  }
}

Pad Think(uint64_t step) {
  Pad pad;
  const V at{F(kCar + 0x14), F(kCar + 0x1C)}, right{F(kCar + 0x70), F(kCar + 0x78)}, ahead{-F(kCar + 0x90), -F(kCar + 0x98)};
  const double kmh = F(kCar + 0x1F8), speed = kmh * kUnits;
  const int area = U32(kCar + 92) == 1 ? 1 : 0, section = U16(kCar + 100);
  const auto depth = size_t(g_run.checkpoints);
  const uint32_t stage = U32(kStage);
  const bool goal_next = stage && U32(stage + 0x2C) == 0xFFFFFFFFu && U32(stage + 0x30) == 0xFFFFFFFFu;

  // The fork ahead: its way by the checkpoints passed; kept while the car is in it.
  static const std::string route = REXCVAR_GET(outrun_test_driver);
  int turn = 0;
  if (!goal_next && depth < route.size()) turn = (route[depth] | 0x20) == 'r' ? 1 : (route[depth] | 0x20) == 'l' ? -1 : 0;
  if (area == 1) turn = g_roads[1].turn;
  Build(g_roads[0], 0, 0);
  Build(g_roads[1], 1, turn);

  // The nearest point of this area's road around the car's section, then the way from there on.
  const auto& points = g_roads[size_t(area)].points;
  if (points.empty()) return pad;
  const Frame frame = FrameOf(area);
  size_t nearest = 0;
  double best = 1e18;
  for (size_t i = 0; i < points.size(); ++i) {
    if (std::abs(points[i].section - section) > 12) continue;
    const double d = Length(frame.Out(points[i].middle) - at);
    if (d < best) best = d, nearest = i;
  }
  if (best > 1e17) return pad;
  g_way.clear();
  const double reach = 60 + speed * 3.5;
  AddRoad(area, nearest, reach);
  if (g_way.back().from < reach) AddRoad(1 - area, 0, reach);
  if (const int frames = REXCVAR_GET(outrun_test_driver_goal_frames);
      frames > 0 && !g_run.frames && goal_next && area == 0 && points.size() - nearest < 15) {
    g_run.frames = true;
    REXLOG_INFO("Test driver: {} frames from here", frames);
    rex::cvar::SetFlagByName("outrun_test_one_step", "true");
    rex::cvar::SetFlagByName("gpu_native_interp_dump", std::to_string(frames));
  }
  if (area == 0) Join(depth, goal_next, points.size() - nearest);
  Shots(area, double(nearest) / double(points.size()));
  const double place = Dot(at - g_way[0].at, g_way[0].side);  // the car's place across the road

  // Slower cars in the way: the line moves aside for them.
  std::vector<double> aside(g_way.size(), 0.0);
  int traffic = 0;
  for (uint32_t slot = 8; slot < 32; ++slot) {
    if ((U8(kSlotFlags + slot) & 3) != 2) continue;
    const uint32_t car = U32(kSlots + slot * kSlotStride);
    if (car < 0x82000000u) continue;
    const V other{F(car + 0x14), F(car + 0x1C)};
    if (Dot(other - at, ahead) < -4 || Length(other - at) > reach) continue;
    size_t where = 0;
    double least = 1e18;
    for (size_t i = 0; i < g_way.size(); ++i) {
      const double d = Length(g_way[i].at - other);
      if (d < least) least = d, where = i;
    }
    const Ahead& w = g_way[where];
    const double theirs = Dot(other - w.at, w.side);
    if (theirs < w.left - 6 || theirs > w.right + 6) continue;
    // Where the car gets to it, with the other one's own speed.
    const double its = Length({F(car + 0x20), F(car + 0x28)}) * 60, closing = speed - its, gap = w.from;
    if (closing < 4 || gap / closing > 3.0) continue;
    const double meet = gap + gap / closing * its;
    ++traffic;
    for (size_t i = 0; i < g_way.size(); ++i) {
      if (g_way[i].from < meet - 30 - speed * 0.35 || g_way[i].from > meet + 12) continue;
      const double line = g_way[i].line + aside[i];
      if (std::abs(line - theirs) >= g_tune.room) continue;
      const double by_left = theirs - g_tune.room, by_right = theirs + g_tune.room;
      const bool left_fits = by_left > g_way[i].left + 2, right_fits = by_right < g_way[i].right - 2;
      const bool go_left = left_fits && (!right_fits || std::abs(by_left - place) < std::abs(by_right - place));
      if (!left_fits && !right_fits) continue;
      aside[i] = (go_left ? by_left : by_right) - g_way[i].line;
    }
  }

  // Over and back gently: a unit aside in every 9 along the way, corners rounded off.
  if (traffic) {
    const std::vector<double> want = aside;
    for (size_t i = 0; i < aside.size(); ++i)
      for (size_t k = 0; k < want.size(); ++k) {
        const double reached = std::max(0.0, std::abs(want[k]) - std::abs(g_way[i].from - g_way[k].from) / 9);
        if (reached > std::abs(aside[i])) aside[i] = std::copysign(reached, want[k]);
      }
    const std::vector<double> edged = aside;
    for (size_t i = 0; i < aside.size(); ++i) {
      double sum = 0;
      int count = 0;
      for (size_t k = i > 4 ? i - 4 : 0; k < edged.size() && k <= i + 4; ++k) sum += edged[k], ++count;
      const double most = std::max(0.0, g_way[i].right - 2);
      aside[i] = std::clamp(g_way[i].line + sum / count, -most, most) - g_way[i].line;
    }
  }

  // The point to steer to.
  const double look = std::max(g_tune.look_least, g_tune.look * speed);
  size_t to = 0;
  while (to + 1 < g_way.size() && g_way[to].from < look) ++to;
  V target = g_way[to].at + g_way[to].side * (g_way[to].line + aside[to]);
  if (g_way[to].from < look && to > 0) {  // (the way ends: straight on)
    const V d = g_way[to].at - g_way[to - 1].at;
    if (Length(d) > 0.1) target = target + d * ((look - g_way[to].from) / Length(d));
  }
  const V d = target - at;
  const double angle = std::atan2(Dot(d, right), Dot(d, ahead));
  const double turning = g_run.heading.x || g_run.heading.z
                             ? std::asin(std::clamp(Dot(ahead, V{-g_run.heading.z, g_run.heading.x}), -1.0, 1.0)) * 60 : 0;
  g_run.heading = ahead;
  // The circle through that point: the turning it needs, over what full stick gives.
  const double needs = 2 * speed * std::sin(std::clamp(angle, -1.5, 1.5)) / std::max(Length(d), 5.0);
  const double gives = g_tune.steer * std::pow(200 / std::max(kmh, 80.0), 0.75);
  pad.stick = std::clamp(needs / gives * g_tune.gain - turning * g_tune.damp, -1.0, 1.0);

  // The speed the bends ahead allow, with braking in time.
  double allowed = g_tune.top;
  const auto line = [&](size_t i) { return g_way[i].at + g_way[i].side * (g_way[i].line + aside[i]); };
  for (size_t i = 3; i + 3 < g_way.size(); ++i) {
    const V a = line(i) - line(i - 3), b = line(i + 3) - line(i);
    const double la = Length(a), lb = Length(b);
    if (la < 1 || lb < 1) continue;
    const double bend = std::abs(std::asin(std::clamp((a.x * b.z - a.z * b.x) / (la * lb), -1.0, 1.0))) / ((la + lb) / 2);
    if (bend < 1e-5) continue;
    // Turning at v km/h: bend * v * units = grip * (v / grip_at) ^ -fall
    const double fits = std::pow(g_tune.grip * std::pow(g_tune.grip_at, g_tune.grip_fall) / (bend * kUnits),
                                 1 / (1 + g_tune.grip_fall));
    const double v = std::sqrt(fits * fits * kUnits * kUnits + 2 * g_tune.brake * std::max(0.0, g_way[i].from - 8)) / kUnits;
    allowed = std::min(allowed, v);
  }
  pad.gas = kmh < allowed + g_tune.lift;
  pad.brake = kmh > allowed + g_tune.press;
  Walls(pad, step, area, section, kmh, place, g_way[0].right, Dot({F(kCar + 0x20), F(kCar + 0x28)}, ahead) * 60 / kUnits);

  if (g_run.file && step % 6 == 0)
    std::fprintf(g_run.file, "%.2f,%d,%d,%d,%.1f,%.2f,%.2f,%.2f,%.1f,%.3f,%d,%d,%.3f,%.1f,%d,%.1f,%.1f,%.3f,%.1f,%.1f\n",
                 double(step - g_run.start) / 60, int(depth), area, section, kmh, place, g_way[0].line, g_way[0].right,
                 allowed, pad.stick, pad.gas, pad.brake, turning, double(U32(kCountdown)) / 60, traffic, at.x, at.z,
                 needs, F(kCar + 0x18), Tilt());
  return pad;
}

// The countdown at each checkpoint, at the goal, or where it ran out.
void Watch(uint64_t step) {
  const uint32_t left = U32(kCountdown);
  const double race = double(step - g_run.start) / 60;
  if (left > 100000) return;
  if (!g_run.goal && left > g_run.left + 60 && race > 20) {
    ++g_run.checkpoints;
    REXLOG_INFO("Test driver: checkpoint {}: {:.2f} s left, {:.2f} s after it; {:.1f} s since the start; {}", g_run.checkpoints,
                g_run.left / 60.0, left / 60.0, race, Longest());
  }
  if (!g_run.goal && U8(kGoalReached) == 1 && race > 20) {
    g_run.goal = true;
    REXLOG_INFO("Test driver: goal, {:.2f} s left; {:.1f} s since the start; {}", left / 60.0, race, Longest());
    REXLOG_INFO("Test driver: race over");
  }
  if (!g_run.goal && !g_run.over && left == 0 && g_run.left && race > 20) {
    g_run.over = true;
    REXLOG_INFO("Test driver: time ran out in stage {}, section {}; {:.1f} s since the start; {}", g_run.checkpoints + 1,
                U16(kCar + 100), race, Longest());
    REXLOG_INFO("Test driver: race over");
  }
  g_run.left = left;
}
}  // namespace

void Drive(rex::input::X_INPUT_STATE& state) {
  static const bool on = !REXCVAR_GET(outrun_test_driver).empty();
  if (!on) return;
  static std::mutex mutex;  // (the pad is read from the game's thread and the menus')
  std::lock_guard lock(mutex);
  static uint64_t last = 0;
  static Pad pad;
  const bool race = outrun::bindings::RaceNow();
  const uint64_t step = g_game_steps.load(std::memory_order_relaxed);
  if (!race) {
    if (g_run.on && step > last + 120) {  // (a pause is shorter in these tests)
      if (g_run.file) std::fclose(g_run.file);
      g_run = {};
    }
    return;
  }
  if (step != last) {  // (the game asks for the pad more than once a step)
    last = step;
    if (!g_run.on) {
      ReadTuning();
      ReadWalls();
      g_run.on = true;
      g_run.start = step;
      wchar_t exe[32768]{};
      GetModuleFileNameW(nullptr, exe, 32768);
      static int races = 0;
      const std::string name = ++races == 1 ? "test-driver.csv" : "test-driver-" + std::to_string(races) + ".csv";
      const auto path = std::filesystem::path(exe).parent_path() / "logs" / name;
      std::error_code error;
      std::filesystem::create_directories(path.parent_path(), error);
      g_run.file = std::fopen(path.string().c_str(), "w");
      if (g_run.file)
        std::fputs("time,depth,area,section,kmh,place,line,half,allowed,stick,gas,brake,turning,left,traffic,x,z,needs,y,tilt\n", g_run.file);
    }
    static std::chrono::steady_clock::time_point before{};
    const auto now = std::chrono::steady_clock::now();
    if (const double ms = std::chrono::duration<double, std::milli>(now - before).count(); g_run.start != step && ms > g_run.longest) {
      g_run.longest = ms;
      g_run.longest_section = U16(kCar + 100);
    }
    before = now;
    pad = Think(step);
    Watch(step);
  }
  if (g_run.goal) return;  // (the game drives on by itself; the stick would move the menus after it)
  state.gamepad.thumb_lx = int16_t(std::lround(pad.stick * 32767));
  state.gamepad.right_trigger = pad.gas ? 255 : 0;
  state.gamepad.left_trigger = pad.brake ? 255 : 0;
}

[[maybe_unused]] static const bool registered = [] {
  outrun::test_script::driveHandler = &Drive;
  return true;
}();
}  // namespace outrun::test_driver
