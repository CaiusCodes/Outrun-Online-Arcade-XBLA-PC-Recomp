// OutRun - Vehicle Detail and Car Shadows: what the renderer needs to know of them (vehicle_detail.cpp,
// docs/VEHICLE-DETAIL.md, docs/CAR-SHADOWS.md).
#pragma once

#include <cstdint>

namespace outrun::vehicle_detail {
// Pixels of the race's shadow map per pixel of the game's 1024x1024 at this Render Scale: the Render Scale itself, or more
// where Vehicle Detail makes the map cover more road and Car Shadows makes it sharper (at most 4096 a side unless the
// Render Scale asks for more). preset -1: the current settings.
uint32_t ShadowMapScale(uint32_t render_scale, int preset = -1);
// The same for a map this many times the game's per Render Scale step (warm_pipelines: every size a setting can ask for).
uint32_t ShadowMapScaleFor(uint32_t render_scale, uint32_t map);
// Car Shadows (Settings): 0 Original, 1 High, 2 Ultra. High and Ultra draw the shadow map 2x / 4x larger each way and
// filter it in the shaders that read it (native_shaders.cpp car_shadow_filter). Native renderer only.
int CarShadows();
}  // namespace outrun::vehicle_detail
