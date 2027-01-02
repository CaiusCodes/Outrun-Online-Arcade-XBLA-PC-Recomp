// OutRun - Vehicle Detail and Car Shadows: what the renderer needs to know of them (vehicle_detail.cpp,
// docs/VEHICLE-DETAIL.md, docs/CAR-SHADOWS.md).
#pragma once

#include <cstdint>

namespace outrun::vehicle_detail {
// Pixels of the race's shadow map per pixel of the game's 1024x1024 at this Render Scale: the Render Scale itself, or more
// where Vehicle Detail makes the map cover more road and Car Shadows makes it sharper (at most 4096 a side unless the
// Render Scale asks for more; 8192 for Car Shadows Ultra on a card with 8 GB of its own memory). preset -1: the current
// settings.
uint32_t ShadowMapScale(uint32_t render_scale, int preset = -1);
// The same for a map this many times the game's per Render Scale step, capped at largest (0: the current settings' cap;
// warm_pipelines passes LargestMapPossible() for every size a setting can ask for).
uint32_t ShadowMapScaleFor(uint32_t render_scale, uint32_t map, uint32_t largest = 0);
uint32_t LargestMapPossible();
// The graphics card's own memory (native renderer, at start): Car Shadows Ultra's 8192 map needs 8 GB.
void SetVideoMemory(uint64_t bytes);
// Car Shadows (Settings): 0 Original, 1 High, 2 Ultra. High and Ultra draw the shadow map 2x / 4x larger each way and
// filter it in the shaders that read it (native_shaders.cpp car_shadow_filter). Native renderer only.
int CarShadows();
}  // namespace outrun::vehicle_detail
