// OutRun - traffic car detail (docs/VEHICLE-DETAIL.md), and the player car drawer, which marks a race for
// Button Mapping (input_bindings.cpp)
// and gives the steering wheel the car's speed (wheel_input.h).
//
// How the game picks a traffic car's model (read from the XBLA build's code and data, 23 Dec 2026):
//  - Each vehicle type has five models (table 0x82560D30, 68 bytes a type, first word -> five records):
//    roughly 1300, 550, 200, 35 and 10 polygons. The first four have a dark patch under the car
//    (obj_vshadow, file 186); the fifth has none. The shadow a car casts is separate (sub_820FF1B0 below).
//  - Once a game tick sub_82167A18 stores each car's camera-space depth (car +768, metres, ahead is
//    negative) and sub_82167B88 picks the model (car byte +808): the next one from 40, 50, 85 and 130 m
//    ahead (types 31 and 39, long vehicles, 35 m later; type 40, a truck, 25 m later). sub_82167DB0 then
//    simplifies further while the cars' total is over 12000 polygons.
//  - sub_821C8CB8 draws a car that is fewer than 60 track sections (480 m) ahead and 3 behind, through
//    sub_821C8F20, which switches on the byte. Cars are only created about 50 sections ahead, so that limit
//    stays as it is.
// Vehicle Detail (High, Ultra) moves those distances out and ignores the polygon total. It changes the byte only while the
// car is drawn, so the game's own state, traffic and physics are untouched. It also makes the race's shadow map cover more
// road, so cars further away cast shadows. Original (0) changes nothing.
#include "vehicle_detail.h"

#include "generated/default/outrun_init.h"
#include "input_bindings.h"
#include "wheel_input.h"
#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <algorithm>
#include <atomic>
#include <array>
#include <bit>
#include <cstdint>
#include <cstring>
#include <map>
#include <mutex>
#include <utility>

REXCVAR_DEFINE_INT32(outrun_vehicle_detail, 0, "OutRun/Graphics",
                     "Vehicle detail: 0 Original, 1 High, 2 Ultra (traffic cars keep their detailed models, and cast "
                     "shadows, further away)")
    .range(0, 2);
REXCVAR_DEFINE_INT32(outrun_car_shadows, 0, "OutRun/Graphics",
                     "Car shadows: 0 Original, 1 High, 2 Ultra (the cars' cast shadows drawn from a larger shadow map, "
                     "filtered; native renderer)")
    .range(0, 2);
REXCVAR_DEFINE_DOUBLE(outrun_test_vehicle_scale, 0.0, "OutRun/Diagnostics",
                      "Test: multiply the traffic model distances by this instead of the Vehicle Detail preset "
                      "(0 = the preset); never set in a release");
REXCVAR_DEFINE_BOOL(outrun_test_vehicle_log, false, "OutRun/Diagnostics",
                    "Test: log the traffic, character and car drawers' model choices when they change");
REXCVAR_DEFINE_DOUBLE(outrun_test_shadow_reach, 0.0, "OutRun/Diagnostics",
                      "Test: cars' cast shadows reach this many metres ahead of the player's car (0 = the preset)");
REXCVAR_DEFINE_DOUBLE(outrun_test_shadow_half_width, 0.0, "OutRun/Diagnostics",
                      "Test: half the width in metres of the strip that has cast shadows (0 = the preset)");
REXCVAR_DEFINE_INT32(outrun_test_shadow_map, 0, "OutRun/Diagnostics",
                     "Test: draw the race's shadow map this many times larger each way (0 = the preset)")
    .range(0, 4);

namespace {
std::mutex g_log_mutex;
std::map<uint32_t, uint32_t> g_characters;           // instance index -> type | flags << 16
std::map<uint32_t, uint32_t> g_cars;                 // car address -> slot | mode << 8 | model set << 16
std::map<uint32_t, uint32_t> g_character_models;     // type -> model table entry
std::map<uint32_t, uint32_t> g_traffic;              // car index -> type | game's model << 8 | drawn << 16

// How far the model distances move out per preset (chosen by testing; docs/VEHICLE-DETAIL.md).
constexpr std::array<float, 3> kDetailScale = {1.0f, 2.0f, 12.0f};

// How far ahead of the player's car (metres) cars cast shadows, half the width of that strip, and how many times larger the
// shadow map is drawn so that near shadows keep their detail (docs/VEHICLE-DETAIL.md). {0, 0, 1} = the game's own.
struct ShadowReach {
  float ahead, half_width;
  uint32_t map;
};
constexpr std::array<ShadowReach, 3> kShadows = {{{0, 0, 1}, {130, 32, 2}, {250, 56, 4}}};
constexpr uint32_t kLargestMap = 4;  // 4096x4096 (a larger one only if the Render Scale asks for it)
// Car Shadows Ultra: 8192x8192 on cards with 8 GB or more of their own memory (a 32-bit depth map of 256 MB). Without it,
// from Render Scale 2x High and Ultra both met the 4096 cap and drew the same map.
constexpr uint32_t kUltraLargestMap = 8;
constexpr uint64_t kUltraMapMemory = 8ull << 30;
std::atomic<uint64_t> g_video_memory{0};

int Preset() { return std::clamp(REXCVAR_GET(outrun_vehicle_detail), 0, 2); }
// Car Shadows: how many times larger each way the shadow map is drawn on top of Vehicle Detail's (docs/CAR-SHADOWS.md).
constexpr std::array<uint32_t, 3> kCarShadowMap = {1, 2, 4};
// (The Classic renderer keeps the game's map: it cannot draw a larger one.)
ShadowReach Shadows(int preset) {
  static const bool native = rex::cvar::GetFlagByName("gpu_native") != "false";
  if (!native) return kShadows[0];
  ShadowReach s = kShadows[size_t(preset)];
  if (const double v = REXCVAR_GET(outrun_test_shadow_reach); v > 0.0) s.ahead = float(v);
  if (const double v = REXCVAR_GET(outrun_test_shadow_half_width); v > 0.0) s.half_width = float(v);
  if (const int v = REXCVAR_GET(outrun_test_shadow_map); v > 0) s.map = uint32_t(v);
  return s;
}

float LoadFloat(const uint8_t* base, uint32_t a) {
  uint32_t v;
  std::memcpy(&v, base + a, 4);
  v = __builtin_bswap32(v);
  float f;
  std::memcpy(&f, &v, 4);
  return f;
}

// sub_82167B88's choice with its distances multiplied by scale.
uint8_t ModelAt(float depth, int type, float scale) {
  if (!(depth <= 5.0f)) return 4;  // behind the camera
  const float longer = type == 31 || type == 39 ? 35.0f : type == 40 ? 25.0f : 0.0f;
  const float ahead = -depth / scale;
  if (ahead >= 130.0f + longer) return 4;
  if (ahead >= 85.0f + longer) return 3;
  if (ahead >= 50.0f + longer) return 2;
  if (ahead >= 40.0f + longer) return 1;
  return 0;
}
}  // namespace

int outrun::vehicle_detail::CarShadows() {
  static const bool native = rex::cvar::GetFlagByName("gpu_native") != "false";
  return native ? std::clamp(REXCVAR_GET(outrun_car_shadows), 0, 2) : 0;
}

void outrun::vehicle_detail::SetVideoMemory(uint64_t bytes) { g_video_memory = bytes; }

uint32_t outrun::vehicle_detail::LargestMapPossible() {
  return g_video_memory.load() >= kUltraMapMemory ? kUltraLargestMap : kLargestMap;
}

uint32_t outrun::vehicle_detail::ShadowMapScaleFor(uint32_t render_scale, uint32_t map, uint32_t largest) {
  if (!largest) largest = CarShadows() == 2 ? LargestMapPossible() : kLargestMap;
  return std::max(render_scale, std::min(render_scale * map, largest));
}

uint32_t outrun::vehicle_detail::ShadowMapScale(uint32_t render_scale, int preset) {
  const uint32_t map = Shadows(preset < 0 ? Preset() : std::min(preset, 2)).map;
  return ShadowMapScaleFor(render_scale, map * kCarShadowMap[size_t(CarShadows())]);
}

// Traffic car drawer (r3 = car: +0 index, +17 type, +768 depth, +808 model).
REX_HOOK_RAW(sub_821C8F20) {
  const uint32_t car = ctx.r3.u32, index = REX_LOAD_U32(car);
  const double test = REXCVAR_GET(outrun_test_vehicle_scale);
  const float scale = test > 0.0 ? float(test) : kDetailScale[size_t(Preset())];
  const uint8_t model = base[car + 808];
  const int type = int8_t(base[car + 17]);
  uint8_t drawn = model;
  // The game picks a model only for cars 8-31; the first eight keep theirs.
  if (scale != 1.0f && index >= 8 && index < 32 && model <= 4)
    drawn = std::min(model, ModelAt(LoadFloat(base, car + 768), type, scale));
  if (REXCVAR_GET(outrun_test_vehicle_log)) {
    const uint32_t key = uint32_t(type & 0xFF) | uint32_t(model) << 8 | uint32_t(drawn) << 16;
    std::lock_guard lock(g_log_mutex);
    auto [it, fresh] = g_traffic.try_emplace(index, key);
    if (fresh || it->second != key)
      REXLOG_INFO("vehicle-log traffic car={} type={} depth={:.1f} model={} drawn={}{}", index, type,
                  LoadFloat(base, car + 768), model, drawn, fresh ? " (new)" : "");
    it->second = key;
  }
  if (drawn == model) {
    __imp__sub_821C8F20(ctx, base);
    return;
  }
  base[car + 808] = drawn;
  __imp__sub_821C8F20(ctx, base);
  base[car + 808] = model;
}

// The race's shadow map (sub_820FEF78): 1024x1024, centred 24 m ahead of the player's car, 96 m long and 32 m wide along
// the car's heading, so cars more than about 72 m ahead cast no shadow. r4 = the settings, copied to the stack from
// 0x8258F078: centre (-24, ahead is negative), distance to the light 92, half length 48, half width 16.
REX_HOOK_RAW(sub_820FF1B0) {
  const ShadowReach s = Shadows(Preset());
  const uint32_t p = ctx.r4.u32;
  const auto put = [&](uint32_t at, float v) {
    uint32_t u;
    std::memcpy(&u, &v, 4);
    REX_STORE_U32(at, u);
  };
  if (LoadFloat(base, p) == -24.0f && LoadFloat(base, p + 8) == 48.0f) {  // (the race's settings, not the car view's)
    if (s.ahead > 0.0f) {
      const float half = (s.ahead + 24.0f) * 0.5f;  // still from 24 m behind the car
      put(p, 24.0f - half);
      put(p + 4, std::max(92.0f, 92.0f * half / 48.0f));  // (a low sun: the far end stays in front of the light)
      put(p + 8, half);
    }
    if (s.half_width > 0.0f) put(p + 12, s.half_width);
  }
  __imp__sub_820FF1B0(ctx, base);
}

// Character drawer: drivers, passengers and people beside the road (r4 = draw record: +0 instance index, +4 flags,
// +8 type; model = table[type] at 0x828939B8). Until 23 Dec 2026 this was taken for the traffic drawer.
REX_HOOK_RAW(sub_821F47D8) {
  if (REXCVAR_GET(outrun_test_vehicle_log)) {
    const uint32_t rec = ctx.r4.u32;
    const uint32_t index = REX_LOAD_U32(rec), flags = REX_LOAD_U32(rec + 4), type = REX_LOAD_U32(rec + 8);
    const uint32_t model = type < 64 ? REX_LOAD_U32(0x828939B8 + type * 4) : 0;
    std::lock_guard lock(g_log_mutex);
    const uint32_t key = (type & 0xFFFF) | (flags & 0xFFFF0000u);
    auto [it, fresh] = g_characters.try_emplace(index, key);
    if (fresh || it->second != key)
      REXLOG_INFO("vehicle-log character index={} type={} flags={:08X} model={:08X}{}", index, type, flags, model,
                  fresh ? " (new)" : "");
    it->second = key;
    auto [mt, mfresh] = g_character_models.try_emplace(type, model);
    if (!mfresh && mt->second != model) REXLOG_INFO("vehicle-log character model of type {} now {:08X}", type, model);
    mt->second = model;
  }
  __imp__sub_821F47D8(ctx, base);
}

// Car drawer (r3 = car, r4 = its slot; model set = table[slot] at 0x82072B30; car+4 low two bits = mode).
REX_HOOK_RAW(sub_821CFF20) {
  outrun::bindings::NoteCarDrawn();
  // The car's speed in km/h: a big-endian float at car + 0x1F8 (the speedometer's number;
  // single player: car 8281CCE0, slot 0). docs/WHEEL.md, speed-based centering.
  if (ctx.r3.u32 && (ctx.r4.u32 & 0xFF) == 0 && outrun::wheel::Enabled())
    outrun::wheel::NoteSpeed(std::bit_cast<float>(REX_LOAD_U32(ctx.r3.u32 + 0x1F8)));
  if (REXCVAR_GET(outrun_test_vehicle_log) && ctx.r3.u32) {
    const uint32_t car = ctx.r3.u32, slot = ctx.r4.u32 & 0xFF;
    const uint32_t mode = REX_LOAD_U16(car + 4) & 3;
    const uint32_t set = slot < 16 ? REX_LOAD_U32(0x82072B30 + slot * 4) : 0;
    std::lock_guard lock(g_log_mutex);
    const uint32_t key = slot | mode << 8 | (set & 0xFFFF) << 16;
    auto [it, fresh] = g_cars.try_emplace(car, key);
    if ((fresh || it->second != key) && set >= 0x82000000u)
      REXLOG_INFO("vehicle-log car={:08X} slot={} mode={} set={:08X} models 4:{} 24:{} 96:{} 100:{}", car, slot, mode,
                  set, REX_LOAD_U32(set + 4), REX_LOAD_U32(set + 24), int32_t(REX_LOAD_U32(set + 96)),
                  int32_t(REX_LOAD_U32(set + 100)));
    it->second = key;
  }
  __imp__sub_821CFF20(ctx, base);
}
