# outrun - ReXGlue Recompiled Project
#
# SDK boilerplate lives in generated/rexglue.cmake.

cmake_minimum_required(VERSION 3.25)
option(OUTRUN_SPATIAL_FILTERS "Build against coherent spatial-filter renderer" OFF)
if(OUTRUN_SPATIAL_FILTERS)
    add_compile_definitions(REX_HAS_FIDELITYFX_SDK=1)
endif()
project(outrun LANGUAGES CXX)

# Release builds name no folder of the PC they were built on: source paths in
# the binary (__FILE__ in asserts and logs) are made relative, and the PDB is
# named without its folder.
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    add_compile_options("-ffile-prefix-map=${CMAKE_SOURCE_DIR}=outrun")
    foreach(_or_dir IN ITEMS OUTRUN_SDK_PREFIX OUTRUN_PLUME_DIR OUTRUN_XENOSRECOMP_DIR)
        if(${_or_dir})
            get_filename_component(_or_name "${${_or_dir}}" NAME)
            add_compile_options("-ffile-prefix-map=${${_or_dir}}=${_or_name}")
        endif()
    endforeach()
endif()
if(WIN32)
    add_link_options("LINKER:/PDBALTPATH:%_PDB%")
endif()

# Development SDK overlay headers must match the selected runtime DLL cohort.
set(OUTRUN_TIMING_SDK_HEADERS "" CACHE PATH "Frame pacing SDK overlay headers")
if(OUTRUN_TIMING_SDK_HEADERS)
    include_directories(BEFORE "${OUTRUN_TIMING_SDK_HEADERS}")
    add_compile_definitions(OUTRUN_PASSIVE_DIALOGS=1)
endif()

include(CTest)
if(BUILD_TESTING)
    add_executable(renderer_query_clock_test tests/renderer_query_clock_test.cpp)
    target_compile_features(renderer_query_clock_test PRIVATE cxx_std_17)
    target_include_directories(renderer_query_clock_test PRIVATE src)
    target_link_libraries(renderer_query_clock_test PRIVATE d3d12 dxgi)
    add_test(NAME renderer_query_clock_headless COMMAND renderer_query_clock_test)
    set_tests_properties(renderer_query_clock_headless PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 20)
    add_executable(renderer_query_submission_test tests/renderer_query_submission_test.cpp)
    target_compile_features(renderer_query_submission_test PRIVATE cxx_std_17)
    target_include_directories(renderer_query_submission_test PRIVATE src)
    add_test(NAME renderer_query_submission_budget COMMAND renderer_query_submission_test)
    add_executable(renderer_fence_wait_test tests/renderer_fence_wait_test.cpp)
    target_compile_features(renderer_fence_wait_test PRIVATE cxx_std_17)
    target_include_directories(renderer_fence_wait_test PRIVATE src)
    add_test(NAME renderer_fence_completion_event COMMAND renderer_fence_wait_test)
    set_tests_properties(renderer_fence_completion_event PROPERTIES TIMEOUT 10)
    add_executable(renderer_query_barrier_test tests/renderer_query_barrier_test.cpp)
    target_compile_features(renderer_query_barrier_test PRIVATE cxx_std_17)
    target_include_directories(renderer_query_barrier_test PRIVATE src)
    add_test(NAME renderer_query_barrier COMMAND renderer_query_barrier_test)
    set_tests_properties(renderer_query_barrier PROPERTIES TIMEOUT 10)
    add_executable(button_pulse_test tests/button_pulse_test.cpp)
    target_include_directories(button_pulse_test PRIVATE src)
    add_test(NAME keyboard_button_pulse COMMAND button_pulse_test)
    add_executable(vertex_locations_test tests/vertex_locations_test.cpp)
    target_include_directories(vertex_locations_test PRIVATE src)
    add_test(NAME vulkan_vertex_locations COMMAND vertex_locations_test)
    add_executable(log_privacy_test tests/log_privacy_test.cpp)
    target_compile_features(log_privacy_test PRIVATE cxx_std_17)
    target_include_directories(log_privacy_test PRIVATE src)
    add_test(NAME log_privacy_user_folder COMMAND log_privacy_test)
endif()

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(OUTRUN_SDK_PREFIX "${CMAKE_CURRENT_SOURCE_DIR}/out/sdk-install" CACHE PATH "Outrun's pinned SDK install prefix")
if(NOT EXISTS "${OUTRUN_SDK_PREFIX}/lib/cmake/rexglue/rexglueConfig.cmake")
    message(FATAL_ERROR "Outrun's pinned SDK install is missing at ${OUTRUN_SDK_PREFIX}; run tools/Setup-Sdk.ps1")
endif()
set(CMAKE_FIND_USE_PACKAGE_REGISTRY OFF)
set(rexglue_DIR "${OUTRUN_SDK_PREFIX}/lib/cmake/rexglue" CACHE PATH "Outrun's pinned ReXGlue package" FORCE)
list(PREPEND CMAKE_PREFIX_PATH "${OUTRUN_SDK_PREFIX}")
function(outrun_check_sdk_dependency_dirs)
    foreach(_package SDL3 Snappy fmt spdlog utf8cpp)
        if(DEFINED ${_package}_DIR AND NOT "${${_package}_DIR}" STREQUAL "")
            cmake_path(IS_PREFIX OUTRUN_SDK_PREFIX "${${_package}_DIR}" NORMALIZE _is_local)
            if(NOT _is_local)
                message(FATAL_ERROR "${_package}_DIR points outside Outrun's pinned SDK: ${${_package}_DIR}. Clear stale package cache entries with cmake -U '*_DIR' --preset win-amd64-release")
            endif()
        endif()
    endforeach()
endfunction()
outrun_check_sdk_dependency_dirs()

include(generated/rexglue.cmake)
outrun_check_sdk_dependency_dirs()

# Read-only capability inventory for the exact runtime shipped with this port.
add_executable(runtime_settings_probe EXCLUDE_FROM_ALL tools/runtime_settings_probe.cpp)
add_executable(audio_sample_probe EXCLUDE_FROM_ALL tools/audio_sample_probe.cpp)
target_link_libraries(audio_sample_probe PRIVATE rex::runtime)
add_executable(audio_context_merge_probe EXCLUDE_FROM_ALL tools/audio_context_merge_probe.cpp)
target_link_libraries(audio_context_merge_probe PRIVATE rex::runtime)
add_executable(audio_declick_replay EXCLUDE_FROM_ALL tools/audio_declick_replay.cpp)
target_include_directories(audio_declick_replay PRIVATE src)
target_link_libraries(runtime_settings_probe PRIVATE rex::runtime)

# Private, read-only executable inspection; never included in release payloads.
add_executable(menu_image_probe EXCLUDE_FROM_ALL tools/menu_image_probe.cpp)
target_link_libraries(menu_image_probe PRIVATE rex::runtime)

add_executable(leaderboard_runtime_probe EXCLUDE_FROM_ALL tools/leaderboard_runtime_probe.cpp src/leaderboards.cpp)
target_include_directories(leaderboard_runtime_probe PRIVATE src "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(leaderboard_runtime_probe PRIVATE rex::runtime)

add_executable(pc_menu_patch_probe EXCLUDE_FROM_ALL tools/pc_menu_patch_probe.cpp src/pc_menu_patch.cpp src/multiplayer_menu_patch.cpp src/frontend_patch.cpp src/extra_menu.cpp)
target_include_directories(pc_menu_patch_probe PRIVATE src)
target_link_libraries(pc_menu_patch_probe PRIVATE rex::runtime)

# Run Prepare-RegisterPacketTest.py after building the experimental overlay.
add_executable(renderer_register_packet_test EXCLUDE_FROM_ALL tests/renderer_register_packet_test.cpp)
target_include_directories(renderer_register_packet_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/out")
target_link_libraries(renderer_register_packet_test PRIVATE rex::runtime)

if(BUILD_TESTING)
    add_executable(keyboard_runtime_test tests/keyboard_runtime_test.cpp src/input_bindings.cpp src/menu_pointer.cpp src/audio_diagnostics.cpp src/audio_pcm_capture.cpp)
    target_include_directories(keyboard_runtime_test PRIVATE src "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(keyboard_runtime_test PRIVATE rex::runtime)
    add_test(NAME keyboard_runtime_bindings COMMAND keyboard_runtime_test)
    add_executable(log_writer_test tests/log_writer_test.cpp)
    target_include_directories(log_writer_test PRIVATE src)
    target_link_libraries(log_writer_test PRIVATE rex::runtime)
    add_test(NAME log_writer_slow_drive COMMAND log_writer_test)
    set_tests_properties(log_writer_slow_drive PROPERTIES TIMEOUT 30)
endif()

# Sources
set(OUTRUN_SOURCES
    src/main.cpp
    src/audio_diagnostics.cpp
    src/audio_pcm_capture.cpp
    src/audio_sound_hooks.cpp
    src/audio_notification_isolation.cpp
    src/audio_queue_trace.cpp
    src/audio_loop_suppression.cpp
    src/audio_transition_trace.cpp
    src/audio_start_volume.cpp
    src/audio_voice_properties.cpp
    src/callout_hold.cpp
    src/shader_compiler.cpp
    src/extra_courses.cpp
    src/extra_routes.cpp
    src/extra_records.cpp
    src/extra_voices.cpp
    src/voice_keep_confirm.cpp
    src/keyboard_context.cpp
    src/player_log.cpp
    src/log_privacy.cpp
    src/config_recovery.cpp
    src/crash_report.cpp
    src/gpu_hang_watch.cpp
    src/controller_prompts.cpp
    src/menu_affordances.cpp
    src/build_label.cpp
    src/keyboard_prompt.cpp
    src/ui_font.cpp
    src/busy_panel.cpp
    src/restart_prompt.cpp
    src/texture_dump_panel.cpp
    src/exit_game.cpp
    src/gpu_preference.cpp
    src/gpu_wait_hook.cpp
    src/gpu_wait_backoff.cpp
    src/menu_pointer.cpp
    src/menu_hover_animation.cpp
    src/frontend_patch.cpp
    src/leaderboards.cpp
    src/pc_menu.cpp
    src/pc_menu_patch.cpp
    src/extra_menu.cpp  # extra courses: main menu entries
    src/pc_settings_store.cpp
    src/local_session_search.cpp
    src/lan_discovery.cpp
    src/multiplayer_menu_patch.cpp
    src/multiplayer_options.cpp
    src/multiplayer_settings.cpp
    src/multiplayer_ping.cpp
    src/test_capture.cpp
    src/test_driver.cpp
    src/test_sound.cpp
    src/audio_barrier.cpp
    src/file_trace.cpp
    src/boot_wait.cpp
    src/inflate_watch.cpp
    src/file_reader_fixes.cpp
    src/ultrawide.cpp
    src/vehicle_detail.cpp
    src/wheel_input.cpp
    src/input_bindings.cpp
    src/bindings_prompt.cpp
    src/kenney_icons.cpp
    src/pad_icons.cpp
    src/injected_input.cpp
    src/recomp_achievements.cpp
    src/hitch_recorder.cpp
    src/stage_preload.cpp
)
# Help & Options > Check for Updates / Setup: WinHTTP and the Windows launcher;
# on Linux curl and "OutRun Online Arcade.sh --update" (resources/outrun_update.py).
list(APPEND OUTRUN_SOURCES src/update_prompt.cpp)

# The release version: the title screen (src/build_label.cpp), the build label
# and the executable's file version (src/outrun.rc.in).
set(OUTRUN_VERSION "0.9.6")
# The file version is four numbers: X.Y[.Z] and a letter as the fourth (0.9.1 = 0,9,1,0; a letter suffix such as 0.9a = 0,9,0,1).
string(REGEX MATCH "^([0-9]+)\.([0-9]+)(\.([0-9]+))?([a-z]?)" _or_v "${OUTRUN_VERSION}")
set(_or_patch "${CMAKE_MATCH_4}")
if(_or_patch STREQUAL "")
    set(_or_patch 0)
endif()
set(_or_letter 0)
if(NOT "${CMAKE_MATCH_5}" STREQUAL "")
    string(FIND "abcdefghijklmnopqrstuvwxyz" "${CMAKE_MATCH_5}" _or_letter)
    math(EXPR _or_letter "${_or_letter} + 1")
endif()
set(OUTRUN_VERSION_COMMAS "${CMAKE_MATCH_1},${CMAKE_MATCH_2},${_or_patch},${_or_letter}")
if(WIN32)
    enable_language(RC)
    configure_file(src/outrun.rc.in "${CMAKE_CURRENT_BINARY_DIR}/outrun.rc" @ONLY)
    add_executable(outrun WIN32 ${OUTRUN_SOURCES})
    target_sources(outrun PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/outrun.rc")
    # UTF-8 as the process code page: folders with non-English letters (src/outrun-utf8.manifest).
    target_sources(outrun PRIVATE src/outrun-utf8.manifest)
else()
    add_executable(outrun ${OUTRUN_SOURCES})
endif()

rexglue_setup_target(outrun GPU_PLUGINS xenos)
if(APPLE)
    # macOS file systems are case-insensitive: with the project root as a -I
    # path, its VERSION file stands in for the standard <version> header. The
    # root is needed only for "generated/..." includes: -iquote.
    get_target_property(_or_incs outrun INCLUDE_DIRECTORIES)
    list(REMOVE_ITEM _or_incs "${CMAKE_CURRENT_SOURCE_DIR}")
    set_target_properties(outrun PROPERTIES INCLUDE_DIRECTORIES "${_or_incs}")
    target_compile_options(outrun PRIVATE "-iquote${CMAKE_CURRENT_SOURCE_DIR}")
endif()

# Controller prompts (src/pad_icons.cpp): Kenney's Input Prompts icon fonts and their maps
# (res/prompts/kenney, CC0), written out as kenney_icons_data.cpp so they are built into the executable
# and nothing extra ships (as the Breakdown port does).
set(KENNEY_DIR ${CMAKE_CURRENT_SOURCE_DIR}/res/prompts/kenney)
set(KENNEY_CPP ${CMAKE_CURRENT_BINARY_DIR}/kenney/kenney_icons_data.cpp)
set(kenney_out "// generated from res/prompts/kenney by CMakeLists.txt\n#include <cstddef>\nnamespace outrun::kenney::data {\n")
string(REPEAT "[0-9a-f]" 64 kenney_row)
foreach(kenney_set keyboard_mouse xbox_series playstation_series nintendo_switch steam_deck)
    foreach(kenney_kind ttf map)
        if(kenney_kind STREQUAL "ttf")
            set(kenney_file ${KENNEY_DIR}/${kenney_set}.ttf)
        else()
            set(kenney_file ${KENNEY_DIR}/${kenney_set}_map.txt)
        endif()
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${kenney_file})
        file(READ ${kenney_file} kenney_hex HEX)
        string(REGEX REPLACE "(${kenney_row})" "\\1\n" kenney_hex "${kenney_hex}")
        string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," kenney_hex "${kenney_hex}")
        set(kenney_name ${kenney_set}_${kenney_kind})
        string(APPEND kenney_out "extern const unsigned char ${kenney_name}[] = {\n${kenney_hex}0};\n"
                                 "extern const size_t ${kenney_name}_size = sizeof(${kenney_name}) - 1;\n")
    endforeach()
endforeach()
string(APPEND kenney_out "}  // namespace outrun::kenney::data\n")
file(WRITE ${KENNEY_CPP}.new "${kenney_out}")
configure_file(${KENNEY_CPP}.new ${KENNEY_CPP} COPYONLY)
target_sources(outrun PRIVATE ${KENNEY_CPP})
if(WIN32)
    target_link_libraries(outrun PRIVATE ws2_32 iphlpapi xinput9_1_0 winhttp bcrypt)
    # Player log (src/player_log.cpp): adapter and driver, controller names, F8 screenshots.
    target_link_libraries(outrun PRIVATE dxgi dinput8 dxguid gdiplus)
else()
    # Linux (src/win32_compat.h): SDL3 for the pad, keys and window, dlopen/dlsym.
    # (atomic: std::atomic of the menu pointer's structs, which are not lock-free)
    if(APPLE)
        # macOS: no separate libatomic (compiler-rt has the helpers); Cocoa for SDL's windows.
        target_link_libraries(outrun PRIVATE ${CMAKE_DL_LIBS})
    else()
        target_link_libraries(outrun PRIVATE ${CMAKE_DL_LIBS} atomic)
    endif()
    # One SDL for the whole game: librexruntime.so has SDL3 built in and exports it, but the
    # installed rex::runtime target also hands the static libSDL3.a to the executable, which
    # then had a second, uninitialised SDL (its Vulkan calls jumped to address 0). The game
    # uses SDL's headers only and links against the runtime's copy.
    get_target_property(_or_rt_libs rex::runtime INTERFACE_LINK_LIBRARIES)
    list(REMOVE_ITEM _or_rt_libs SDL3::SDL3-static SDL3::SDL3)
    set_target_properties(rex::runtime PROPERTIES INTERFACE_LINK_LIBRARIES "${_or_rt_libs}")
    target_include_directories(outrun PRIVATE "${OUTRUN_SDK_PREFIX}/include")
endif()

# Help & Options > Check for Updates (src/outrun_update.h, docs/UPDATES.md): the
# GitHub repository ("owner/name") whose latest release is offered, and the
# release ZIP's name before its version. Keep both equal to
# setup/portable/Updater.cs. An empty repository leaves only the
# OUTRUN_UPDATE_API test override.
set(OUTRUN_UPDATE_REPO "CaiusCodes/Outrun-Online-Arcade-XBLA-PC-Recomp" CACHE STRING "GitHub owner/name for Check for Updates")
set(OUTRUN_UPDATE_ZIP_PREFIX "Outrun-Online-Arcade-XBLA-PC-Recomp-v" CACHE STRING "Release ZIP name before its version")
target_compile_definitions(outrun PRIVATE "OUTRUN_UPDATE_REPO=\"${OUTRUN_UPDATE_REPO}\""
    "OUTRUN_UPDATE_ZIP_PREFIX=\"${OUTRUN_UPDATE_ZIP_PREFIX}\"")

# RecompLauncher achievements (src/recomp_achievements.cpp, docs/RECOMPLAUNCHER.md):
# Recomp Achievements' prebuilt rl-achievements 1.2.0 (https://github.com/elripalda/RecompAchievements,
# Recomp Achievements License 1.0, free for games; packaging/licenses/LICENSE-RecompAchievements.txt).
# Unpacked release ZIPs in out/dependencies/recomp-achievements/v1.2.0. Without them the game
# builds as before: ReXGlue's unlock file only, and the popup setting still applies.
if(WIN32)
    set(_or_rl_platform windows-x64)
    set(_or_rl_libname rl_achievements.lib)
elseif(APPLE)
    set(_or_rl_platform macos-universal)
    set(_or_rl_libname librl_achievements.a)
else()
    set(_or_rl_platform linux-x64)
    set(_or_rl_libname librl_achievements.a)
endif()
set(OUTRUN_RL_ACHIEVEMENTS_DIR
    "${CMAKE_CURRENT_SOURCE_DIR}/out/dependencies/recomp-achievements/v1.2.0/rl-achievements-${_or_rl_platform}/rl-achievements"
    CACHE PATH "rl-achievements release folder (include/, lib/) for this platform")
if(EXISTS "${OUTRUN_RL_ACHIEVEMENTS_DIR}/lib/${_or_rl_libname}" AND
   EXISTS "${OUTRUN_RL_ACHIEVEMENTS_DIR}/include/rl_achievements.h")
    add_library(outrun_rl_achievements STATIC IMPORTED)
    set_target_properties(outrun_rl_achievements PROPERTIES
        IMPORTED_LOCATION "${OUTRUN_RL_ACHIEVEMENTS_DIR}/lib/${_or_rl_libname}"
        INTERFACE_INCLUDE_DIRECTORIES "${OUTRUN_RL_ACHIEVEMENTS_DIR}/include"
        INTERFACE_COMPILE_DEFINITIONS "OUTRUN_HAS_RL_ACHIEVEMENTS=1")
    if(WIN32)
        # (the release library is built with its RetroAchievements part, which uses WinHTTP)
        set_property(TARGET outrun_rl_achievements PROPERTY INTERFACE_LINK_LIBRARIES winhttp)
    else()
        find_package(Threads REQUIRED)
        set_property(TARGET outrun_rl_achievements PROPERTY INTERFACE_LINK_LIBRARIES Threads::Threads m)
    endif()
    target_link_libraries(outrun PRIVATE outrun_rl_achievements)
    message(STATUS "RecompLauncher achievements: ${OUTRUN_RL_ACHIEVEMENTS_DIR}")
    if(BUILD_TESTING AND WIN32)
        add_executable(recomp_achievements_test tests/recomp_achievements_test.cpp)
        target_include_directories(recomp_achievements_test PRIVATE src)
        target_link_libraries(recomp_achievements_test PRIVATE outrun_rl_achievements)
        add_test(NAME recomp_achievements_channel COMMAND recomp_achievements_test)
        set_tests_properties(recomp_achievements_channel PROPERTIES TIMEOUT 20)
    endif()
else()
    message(WARNING "RecompLauncher achievements: no rl-achievements in ${OUTRUN_RL_ACHIEVEMENTS_DIR}; "
                    "building without (set OUTRUN_RL_ACHIEVEMENTS_DIR)")
endif()

# Extra music (src/extra_music.cpp): OutRun 2006: Coast 2 Coast's other tracks from the player's own copy. The OGG
# decoder is stb_vorbis.c (https://github.com/nothings/stb, public domain or MIT); a build without that file offers none.
# The original Xbox disc has them as WMA files, which Windows' own decoder plays; other systems offer none from an image.
# OutRun 2's disc has ADX files, for every system.
target_sources(outrun PRIVATE src/extra_music.cpp src/extra_music_adx.cpp src/extra_music_menu.cpp src/extra_music_radio.cpp
               src/extra_music_stream.cpp src/extra_music_vorbis.cpp src/extra_music_wma.cpp src/radio_title_art.cpp)
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/stb/stb_vorbis.c")
    set_property(SOURCE src/extra_music_vorbis.cpp APPEND PROPERTY COMPILE_DEFINITIONS OUTRUN_HAS_STB_VORBIS)
    set_property(SOURCE src/extra_music_vorbis.cpp APPEND PROPERTY COMPILE_OPTIONS -w)  # (stb's own code)
else()
    message(WARNING "Extra music: no third_party/stb/stb_vorbis.c; building without an OGG decoder")
endif()
if(BUILD_TESTING)
    add_executable(extra_music_test tests/extra_music_test.cpp src/extra_music_adx.cpp src/extra_music_menu.cpp
                   src/extra_music_stream.cpp src/extra_music_vorbis.cpp src/extra_music_wma.cpp src/radio_title_art.cpp)
    target_include_directories(extra_music_test PRIVATE src)
    target_link_libraries(extra_music_test PRIVATE rex::runtime)
    add_test(NAME extra_music COMMAND extra_music_test)
    set_tests_properties(extra_music PROPERTIES TIMEOUT 60)
    add_executable(extra_menu_texts_test tests/extra_menu_texts_test.cpp)
    target_include_directories(extra_menu_texts_test PRIVATE src)
    add_test(NAME extra_menu_texts COMMAND extra_menu_texts_test)
    # The courses in reverse (src/extra_reverse.h)
    add_executable(extra_reverse_test tests/extra_reverse_test.cpp)
    target_include_directories(extra_reverse_test PRIVATE src)
    add_test(NAME extra_reverse COMMAND extra_reverse_test)
    add_executable(extra_voices_test tests/extra_voices_test.cpp)
    target_include_directories(extra_voices_test PRIVATE src)
    add_test(NAME extra_voices COMMAND extra_voices_test)
    # (end of the courses in reverse)
endif()

# Extra courses from the player's own copies (src/courses, docs/LINUX-COURSES.md): the converter, and adding and removing
# them. Windows Setup has its own (setup/portable); the Windows game program has none of this, but for test builds
# (OUTRUN_COURSES_SCREEN=ON puts the in-game screen on the Setup card there too).
find_package(Threads REQUIRED)
add_library(outrun_courses STATIC EXCLUDE_FROM_ALL src/courses/command.cpp src/courses/convert.cpp src/courses/course_sets.cpp
            src/courses/disc_image.cpp src/courses/files.cpp src/courses/find.cpp src/courses/install.cpp
            src/courses/model_check.cpp src/courses/pc_model.cpp src/courses/screen.cpp src/courses/stage_files.cpp
            src/courses/texts.cpp src/courses/xbox_model.cpp src/courses/zlib.cpp)
target_include_directories(outrun_courses PUBLIC src)
target_link_libraries(outrun_courses PUBLIC Threads::Threads)
if(WIN32)
    option(OUTRUN_COURSES_SCREEN "Test builds: the extra courses' in-game screen on Windows too" OFF)
else()
    set(OUTRUN_COURSES_SCREEN ON)
    # The course commands (outrun --add-courses ...) come before the SDK's main, which is built under another name.
    target_sources(outrun PRIVATE src/courses_main.cpp)
    set_property(SOURCE "${REXGLUE_SHARE_DIR}/windowed_app_main_sdl.cpp" APPEND PROPERTY COMPILE_DEFINITIONS main=outrun_sdk_main)
endif()
if(OUTRUN_COURSES_SCREEN)
    target_sources(outrun PRIVATE src/courses_prompt.cpp)
    target_compile_definitions(outrun PRIVATE OUTRUN_COURSES_SCREEN=1)
    target_link_libraries(outrun PRIVATE outrun_courses)
endif()
# The converter on its own, to compare it with Windows Setup's (tools/courses/compare.md). Not part of a release.
add_executable(courses_tool EXCLUDE_FROM_ALL tools/courses/courses_tool.cpp)
target_link_libraries(courses_tool PRIVATE outrun_courses)
if(NOT MSVC)  # (no multiply-add in one step, which some processors round differently: the same files on every computer)
    set_property(SOURCE src/courses/xbox_model.cpp APPEND PROPERTY COMPILE_OPTIONS -ffp-contract=off)
endif()
if(BUILD_TESTING)
    add_executable(courses_convert_test tests/courses_convert_test.cpp)
    target_link_libraries(courses_convert_test PRIVATE outrun_courses)
    add_test(NAME courses_convert COMMAND courses_convert_test "${CMAKE_CURRENT_BINARY_DIR}/courses-convert-test")
    add_executable(courses_install_test tests/courses_install_test.cpp)
    target_link_libraries(courses_install_test PRIVATE outrun_courses)
    add_test(NAME courses_install COMMAND courses_install_test "${CMAKE_CURRENT_BINARY_DIR}/courses-install-test")
    add_executable(courses_screen_test tests/courses_screen_test.cpp)
    target_link_libraries(courses_screen_test PRIVATE outrun_courses)
    add_test(NAME courses_screen COMMAND courses_screen_test "${CMAKE_CURRENT_BINARY_DIR}/courses-screen-test")
    set_tests_properties(courses_convert courses_install courses_screen PROPERTIES TIMEOUT 300)
    find_package(Python3 COMPONENTS Interpreter)
    if(Python3_FOUND)
        add_test(NAME courses_texts COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/tools/courses/make_texts.py" --check)
    endif()
endif()

# Title screen build label (src/build_label.cpp): version, commit count, hash and
# date, refreshed at every build (tools/BuildInfo.cmake; rewritten only on change).
# OUTRUN_VERSION is set above, with the executable's version resource.
set(_or_label "${CMAKE_CURRENT_BINARY_DIR}/generated_include/outrun_build_label.h")
add_custom_target(outrun_build_label
    COMMAND ${CMAKE_COMMAND} "-DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}" "-DOUT=${_or_label}"
        "-DVERSION=${OUTRUN_VERSION}" -P "${CMAKE_CURRENT_SOURCE_DIR}/tools/BuildInfo.cmake"
    BYPRODUCTS "${_or_label}")
add_dependencies(outrun outrun_build_label)
target_compile_definitions(outrun PRIVATE "OUTRUN_VERSION_TEXT=\"${OUTRUN_VERSION}\"")
target_include_directories(outrun PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated_include")

# Native renderer (gpu_native, src/native_gpu.cpp; native/README.md): Plume (MIT)
# for Direct3D 12 and XenosRecomp's shader recompiler (MIT) with Microsoft's DXC
# (dxcompiler.dll + dxil.dll, redistributable). Upstream clones in
# out/dependencies (tools/Get-NativeRendererDeps.ps1) with patches/plume.patch and
# patches/xenosrecomp.patch applied. The native-probe research hooks
# (src/native_probe.cpp) overlap these hooks and are not built with them.
option(OUTRUN_NATIVE_RENDERER "Build the native Plume renderer into outrun.exe" ON)
if(NOT OUTRUN_NATIVE_RENDERER)
    # The test pad's and keyboard context's counters live in native_gpu.cpp.
    target_sources(outrun PRIVATE src/native_fallback.cpp)
endif()
if(WIN32 AND OUTRUN_NATIVE_RENDERER)
    set(OUTRUN_PLUME_DIR "${CMAKE_CURRENT_SOURCE_DIR}/out/dependencies/plume" CACHE PATH "Plume checkout")
    set(OUTRUN_XENOSRECOMP_DIR "${CMAKE_CURRENT_SOURCE_DIR}/out/dependencies/XenosRecomp" CACHE PATH "XenosRecomp checkout")
    if(NOT EXISTS "${OUTRUN_PLUME_DIR}/plume_d3d12.cpp" OR
       NOT EXISTS "${OUTRUN_XENOSRECOMP_DIR}/thirdparty/dxc-bin/bin/x64/dxcompiler.dll")
        message(FATAL_ERROR "Native renderer libraries missing: run tools/Get-NativeRendererDeps.ps1, "
                            "or configure with -DOUTRUN_NATIVE_RENDERER=OFF")
    endif()
    # Its own object library, so the libraries' include paths and definitions
    # stay off the generated code (no full rebuild when the renderer changes).
    add_library(outrun_native OBJECT src/native_gpu.cpp src/native_shaders.cpp src/native_vk_output.cpp)
    target_compile_features(outrun_native PRIVATE cxx_std_23)
    target_include_directories(outrun_native PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src"
        "${REXGLUE_ENTRYPOINT_INCLUDE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/generated_include")
    # The project root for "generated/..." includes only: as a -I path the root's
    # VERSION file stood in for the standard <version> header (case-insensitive
    # file system) and broke clean builds.
    target_compile_options(outrun_native PRIVATE "-iquote${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(outrun_native PRIVATE rex::runtime)
    rexglue_apply_target_settings(outrun_native)
    target_link_libraries(outrun PRIVATE outrun_native)
    target_compile_definitions(outrun PRIVATE OUTRUN_HAS_NATIVE=1)  # (build_label.cpp names the renderer)
    # Direct3D 12 and Vulkan backends: the renderer uses the API the SDK presenter
    # runs on (gpu = d3d12 or vulkan; native/README.md).
    add_library(outrun_plume STATIC
        "${OUTRUN_PLUME_DIR}/plume_d3d12.cpp"
        "${OUTRUN_PLUME_DIR}/plume_vulkan.cpp"
        "${OUTRUN_PLUME_DIR}/contrib/D3D12MemoryAllocator/src/D3D12MemAlloc.cpp")
    target_include_directories(outrun_plume PUBLIC
        "${OUTRUN_PLUME_DIR}"
        "${OUTRUN_PLUME_DIR}/contrib/D3D12MemoryAllocator/include"
        "${OUTRUN_PLUME_DIR}/contrib/volk"
        "${OUTRUN_PLUME_DIR}/contrib/VulkanMemoryAllocator/include")
    # Plume's Vulkan headers ahead of the SDK's older copy, in Plume and in the
    # renderer (which also includes the SDK's Vulkan presenter headers).
    target_include_directories(outrun_plume BEFORE PUBLIC "${OUTRUN_PLUME_DIR}/contrib/Vulkan-Headers/include")
    target_include_directories(outrun_native BEFORE PRIVATE "${OUTRUN_PLUME_DIR}/contrib/Vulkan-Headers/include")
    # The SDK's Vulkan presenter headers include renderdoc_app.h (installed in include/renderdoc).
    # The renderer uses it too: a test script word captures one frame when RenderDoc is attached.
    set_property(SOURCE src/native_vk_output.cpp src/native_gpu.cpp APPEND PROPERTY INCLUDE_DIRECTORIES
                 "${OUTRUN_SDK_PREFIX}/include/renderdoc")
    target_compile_definitions(outrun_plume PUBLIC WIN32_LEAN_AND_MEAN NOMINMAX)
    # The SDK already links volk (volk.lib): Plume's Vulkan backend uses that copy.
    target_compile_definitions(outrun_plume PRIVATE PLUME_EXTERNAL_VOLK)
    target_compile_options(outrun_plume PRIVATE -w)
    target_link_libraries(outrun_plume PUBLIC d3d12 dxgi dxguid d3dcompiler)
    target_link_libraries(outrun_native PRIVATE outrun_plume)
    # Guest memory is read inside __try blocks that must catch a bad page.
    set_property(SOURCE src/native_gpu.cpp APPEND PROPERTY COMPILE_OPTIONS -fasync-exceptions)
    set_property(SOURCE src/native_gpu.cpp src/native_shaders.cpp APPEND PROPERTY COMPILE_DEFINITIONS _CRT_SECURE_NO_WARNINGS)
    set(_or_xr "${OUTRUN_XENOSRECOMP_DIR}/XenosRecomp")
    set(_or_dxc "${OUTRUN_XENOSRECOMP_DIR}/thirdparty/dxc-bin")
    add_library(outrun_xenosrecomp STATIC "${_or_xr}/shader_recompiler.cpp")
    target_include_directories(outrun_xenosrecomp PUBLIC
        "${_or_xr}"
        "${_or_dxc}/inc"
        "${OUTRUN_XENOSRECOMP_DIR}/thirdparty/smol-v/source"
        "${OUTRUN_XENOSRECOMP_DIR}/thirdparty/zstd/lib"
        "${OUTRUN_XENOSRECOMP_DIR}/thirdparty/xxHash")
    target_precompile_headers(outrun_xenosrecomp PRIVATE "${_or_xr}/pch.h")
    target_compile_definitions(outrun_xenosrecomp PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX)
    target_compile_options(outrun_xenosrecomp PRIVATE -w -fms-extensions)
    target_link_libraries(outrun_xenosrecomp PUBLIC fmt::fmt)
    target_link_libraries(outrun_native PRIVATE outrun_xenosrecomp)
    # XenosRecomp's shared definitions, prepended to every translated shader.
    file(READ "${_or_xr}/shader_common.h" _or_shader_common)
    file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/generated_include/outrun_shader_common.inc"
        CONTENT "// Generated from XenosRecomp/shader_common.h by CMakeLists.txt.\nR\"ORSC(@_or_shader_common@)ORSC\"\n"
        @ONLY)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_or_xr}/shader_common.h")
    # native_pipelines.bin: the pipelines of the title, menus, car select and the
    # first stages (shader hashes and render state only), made in the background
    # at boot so a first race does not compile them (native/README.md).
    add_custom_command(TARGET outrun POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${_or_dxc}/bin/x64/dxcompiler.dll" "${_or_dxc}/bin/x64/dxil.dll"
            "${CMAKE_CURRENT_SOURCE_DIR}/native/native_pipelines.bin" "$<TARGET_FILE_DIR:outrun>")
    # Settings > HUD = HD: the redrawn HUD art (tools/hud-art/make_hud_art.py), beside the exe in hud.
    add_custom_command(TARGET outrun POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/native/hud" "$<TARGET_FILE_DIR:outrun>/hud")
elseif((CMAKE_SYSTEM_NAME STREQUAL "Linux" OR APPLE) AND OUTRUN_NATIVE_RENDERER)
    # macOS uses this path too: Plume's Vulkan backend on MoltenVK, and the
    # macOS libdxcompiler.dylib that XenosRecomp ships (lib/arm64, universal).
    # The same renderer on Linux: Plume's Vulkan backend only (SDL windows:
    # PLUME_SDL_VULKAN_ENABLED, the SDK's volk), XenosRecomp, and DXC's
    # libdxcompiler.so (HLSL -> SPIR-V; no dxil needed), staged beside the
    # game. Frames reach the SDK's Vulkan presenter through system memory
    # (src/native_vk_output.cpp), as on Windows with gpu = vulkan.
    set(OUTRUN_PLUME_DIR "${CMAKE_CURRENT_SOURCE_DIR}/out/dependencies/plume" CACHE PATH "Plume checkout")
    set(OUTRUN_XENOSRECOMP_DIR "${CMAKE_CURRENT_SOURCE_DIR}/out/dependencies/XenosRecomp" CACHE PATH "XenosRecomp checkout")
    set(_or_xr "${OUTRUN_XENOSRECOMP_DIR}/XenosRecomp")
    set(_or_dxc "${OUTRUN_XENOSRECOMP_DIR}/thirdparty/dxc-bin")
    if(APPLE)
        set(_or_dxc_lib "${_or_dxc}/lib/arm64/libdxcompiler.dylib")
    else()
        set(_or_dxc_lib "${_or_dxc}/lib/x64/libdxcompiler.so")
        if(OUTRUN_DXC_LIB)  # another CPU's build of it (docs/LINUX-ARM64.md)
            set(_or_dxc_lib "${OUTRUN_DXC_LIB}")
        endif()
    endif()
    if(NOT EXISTS "${OUTRUN_PLUME_DIR}/plume_vulkan.cpp" OR NOT EXISTS "${_or_dxc_lib}")
        message(FATAL_ERROR "Native renderer libraries missing (Plume, XenosRecomp with dxc-bin), "
                            "or configure with -DOUTRUN_NATIVE_RENDERER=OFF")
    endif()
    add_library(outrun_native OBJECT src/native_gpu.cpp src/native_shaders.cpp src/native_vk_output.cpp src/guarded_read.cpp)
    target_compile_features(outrun_native PRIVATE cxx_std_23)
    target_include_directories(outrun_native PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src"
        "${REXGLUE_ENTRYPOINT_INCLUDE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/generated_include")
    target_compile_options(outrun_native PRIVATE "-iquote${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(outrun_native PRIVATE rex::runtime)
    rexglue_apply_target_settings(outrun_native)
    target_link_libraries(outrun PRIVATE outrun_native)
    target_compile_definitions(outrun PRIVATE OUTRUN_HAS_NATIVE=1)
    add_library(outrun_plume STATIC "${OUTRUN_PLUME_DIR}/plume_vulkan.cpp")
    set_property(TARGET outrun_plume PROPERTY POSITION_INDEPENDENT_CODE ON)
    if(APPLE)
        # Plume's Cocoa window helpers (used by its Vulkan swap chain on macOS).
        enable_language(OBJCXX)
        target_sources(outrun_plume PRIVATE "${OUTRUN_PLUME_DIR}/plume_apple.mm")
        target_link_libraries(outrun_plume PUBLIC "-framework Cocoa" "-framework QuartzCore" "-framework Metal" "-framework IOKit" "-framework CoreFoundation")
    endif()
    target_include_directories(outrun_plume PUBLIC
        "${OUTRUN_PLUME_DIR}"
        "${OUTRUN_PLUME_DIR}/contrib/volk"
        "${OUTRUN_PLUME_DIR}/contrib/VulkanMemoryAllocator/include")
    target_include_directories(outrun_plume BEFORE PUBLIC "${OUTRUN_PLUME_DIR}/contrib/Vulkan-Headers/include")
    target_include_directories(outrun_native BEFORE PRIVATE "${OUTRUN_PLUME_DIR}/contrib/Vulkan-Headers/include")
    set_property(SOURCE src/native_vk_output.cpp src/native_gpu.cpp APPEND PROPERTY INCLUDE_DIRECTORIES
                 "${OUTRUN_SDK_PREFIX}/include/renderdoc")
    target_compile_definitions(outrun_plume PUBLIC PLUME_SDL_VULKAN_ENABLED)
    # The SDK links volk (libvolk.a) into the game: Plume's Vulkan backend uses that copy.
    target_compile_definitions(outrun_plume PRIVATE PLUME_EXTERNAL_VOLK)
    target_compile_options(outrun_plume PRIVATE -w)
    target_include_directories(outrun_plume PRIVATE "${OUTRUN_SDK_PREFIX}/include")  # (SDL3: the runtime's copy, see above)
    target_link_libraries(outrun_plume PUBLIC ${CMAKE_DL_LIBS})
    target_link_libraries(outrun_native PRIVATE outrun_plume)
    add_library(outrun_xenosrecomp STATIC "${_or_xr}/shader_recompiler.cpp")
    set_property(TARGET outrun_xenosrecomp PROPERTY POSITION_INDEPENDENT_CODE ON)
    target_include_directories(outrun_xenosrecomp PUBLIC
        "${_or_xr}"
        "${_or_dxc}/inc"
        "${OUTRUN_XENOSRECOMP_DIR}/thirdparty/smol-v/source"
        "${OUTRUN_XENOSRECOMP_DIR}/thirdparty/zstd/lib"
        "${OUTRUN_XENOSRECOMP_DIR}/thirdparty/xxHash")
    target_precompile_headers(outrun_xenosrecomp PRIVATE "${_or_xr}/pch.h")
    target_compile_options(outrun_xenosrecomp PRIVATE -w -fms-extensions)
    target_link_libraries(outrun_xenosrecomp PUBLIC fmt::fmt)
    target_link_libraries(outrun_native PRIVATE outrun_xenosrecomp)
    # DXC's WinAdapter.h declares its COM interfaces with __declspec(uuid(...)).
    set_property(SOURCE src/native_shaders.cpp APPEND PROPERTY COMPILE_OPTIONS -fms-extensions)
    file(READ "${_or_xr}/shader_common.h" _or_shader_common)
    file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/generated_include/outrun_shader_common.inc"
        CONTENT "// Generated from XenosRecomp/shader_common.h by CMakeLists.txt.\nR\"ORSC(@_or_shader_common@)ORSC\"\n"
        @ONLY)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_or_xr}/shader_common.h")
    add_custom_command(TARGET outrun POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${_or_dxc_lib}"
            "${CMAKE_CURRENT_SOURCE_DIR}/native/native_pipelines.bin" "$<TARGET_FILE_DIR:outrun>")
    add_custom_command(TARGET outrun POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/native/hud" "$<TARGET_FILE_DIR:outrun>/hud")
endif()

# Help & Options > Textures (src/texture_packs.cpp): texture dumps, texture packs and AI textures. The upscaler
# (src/ai_upscale.cpp) runs PBRify SPAN 4x (third_party/pbrify, CC0, built into the exe: src/ai_model.h) with ncnn
# (BSD-3; cmake/ncnn.cmake), on the GPU through Vulkan or on the CPU.
if(OUTRUN_NATIVE_RENDERER)
    include(cmake/ncnn.cmake)
    add_library(outrun_texture_packs STATIC src/texture_packs.cpp src/ai_upscale.cpp src/texture_dump_all.cpp)
    target_compile_features(outrun_texture_packs PRIVATE cxx_std_23)
    target_include_directories(outrun_texture_packs PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_compile_definitions(outrun_texture_packs PRIVATE XXH_INLINE_ALL)
    target_link_libraries(outrun_texture_packs PRIVATE rex::runtime ncnn)
    rexglue_apply_target_settings(outrun_texture_packs)
    if(NOT WIN32)
        set_property(TARGET outrun_texture_packs PROPERTY POSITION_INDEPENDENT_CODE ON)
    endif()
    target_link_libraries(outrun_native PRIVATE outrun_texture_packs)
    target_link_libraries(outrun PRIVATE outrun_texture_packs)
    if(BUILD_TESTING)  # the stand-alone checks (no game): keys, dumps, packs, AI made and cached
        add_executable(texture_packs_test EXCLUDE_FROM_ALL tests/texture_packs_test.cpp src/texture_packs.cpp src/texture_dump_all.cpp
                       src/ai_upscale.cpp)
        target_compile_definitions(texture_packs_test PRIVATE OUTRUN_TEXPACKS_STANDALONE XXH_INLINE_ALL)
        target_include_directories(texture_packs_test PRIVATE src)
        target_link_libraries(texture_packs_test PRIVATE rex::runtime ncnn)
        add_executable(ai_tool EXCLUDE_FROM_ALL tests/ai_tool.cpp src/texture_packs.cpp src/ai_upscale.cpp)
        target_compile_definitions(ai_tool PRIVATE OUTRUN_TEXPACKS_STANDALONE XXH_INLINE_ALL)
        target_include_directories(ai_tool PRIVATE src)
        target_link_libraries(ai_tool PRIVATE rex::runtime ncnn)
    endif()
endif()

if(BUILD_TESTING)
    add_executable(gpu_wait_backoff_test tests/gpu_wait_backoff_test.cpp src/gpu_wait_hook.cpp)
    target_include_directories(gpu_wait_backoff_test PRIVATE src "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(gpu_wait_backoff_test PRIVATE rex::runtime)
    add_test(NAME gpu_wait_backoff_scope COMMAND gpu_wait_backoff_test)
    add_executable(gpu_wait_host_test tests/gpu_wait_host_test.cpp src/gpu_wait_backoff.cpp)
    target_include_directories(gpu_wait_host_test PRIVATE src)
    add_test(NAME gpu_wait_host_timer COMMAND gpu_wait_host_test)
    set_tests_properties(gpu_wait_host_timer PROPERTIES TIMEOUT 5)
    add_executable(audio_declick_test tests/audio_declick_test.cpp)
    # Exercise the exact local SDK driver with process-local SDL virtual devices.
    # Installed-SDK-only builds do not require a source checkout for this test.
    set(_sdl_driver_source "${CMAKE_CURRENT_SOURCE_DIR}/out/dependencies/rexglue-sdk/src/input/sdl/sdl_input_driver.cpp")
    if(EXISTS "${_sdl_driver_source}")
        add_executable(sdl_controller_polling_test tests/sdl_controller_polling_test.cpp "${_sdl_driver_source}")
        target_link_libraries(sdl_controller_polling_test PRIVATE rex::runtime)
        add_test(NAME sdl_controller_worker COMMAND sdl_controller_polling_test)
        set_tests_properties(sdl_controller_worker PROPERTIES TIMEOUT 20)
    endif()
    add_executable(runtime_shortcuts_test tests/runtime_shortcuts_test.cpp)
    target_include_directories(runtime_shortcuts_test PRIVATE src)
    target_link_libraries(runtime_shortcuts_test PRIVATE rex::runtime)
    add_test(NAME runtime_shortcut_gate COMMAND runtime_shortcuts_test)
    add_executable(frame_timing_log_test tests/frame_timing_log_test.cpp)
    target_include_directories(frame_timing_log_test PRIVATE src)
    target_link_libraries(frame_timing_log_test PRIVATE rex::runtime)
    add_test(NAME frame_timing_idle_stream COMMAND frame_timing_log_test)
    add_executable(audio_start_volume_test tests/audio_start_volume_test.cpp src/audio_start_volume.cpp)
    target_include_directories(audio_start_volume_test PRIVATE src "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(audio_start_volume_test PRIVATE rex::runtime)
    add_test(NAME audio_initial_volume_order COMMAND audio_start_volume_test)
    add_executable(steering_audio_test tests/steering_audio_test.cpp src/steering_audio.cpp)
    target_include_directories(steering_audio_test PRIVATE src "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(steering_audio_test PRIVATE rex::runtime)
    add_test(NAME steering_audio_scope COMMAND steering_audio_test)
    add_executable(wheel_core_test tests/wheel_core_test.cpp)
    target_include_directories(wheel_core_test PRIVATE src)
    add_test(NAME wheel_core COMMAND wheel_core_test)
    add_executable(audio_loop_suppression_test tests/audio_loop_suppression_test.cpp src/audio_loop_suppression.cpp)
    target_include_directories(audio_loop_suppression_test PRIVATE src "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(audio_loop_suppression_test PRIVATE rex::runtime)
    add_test(NAME audio_loop_suppression COMMAND audio_loop_suppression_test)
    add_executable(audio_transition_trace_test tests/audio_transition_trace_test.cpp src/audio_transition_trace.cpp)
    target_include_directories(audio_transition_trace_test PRIVATE src "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(audio_transition_trace_test PRIVATE rex::runtime)
    add_test(NAME audio_transition_passthrough COMMAND audio_transition_trace_test)
    add_executable(audio_engine_attack_test tests/audio_engine_attack_test.cpp)
    target_include_directories(audio_engine_attack_test PRIVATE src)
    add_test(NAME audio_engine_attack COMMAND audio_engine_attack_test)
    add_executable(audio_sample_mute_test tests/audio_sample_mute_test.cpp src/audio_sample_mute.cpp src/audio_diagnostics.cpp)
    target_include_directories(audio_sample_mute_test PRIVATE src "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(audio_sample_mute_test PRIVATE rex::runtime)
    add_test(NAME audio_sample_isolation COMMAND audio_sample_mute_test)
    target_include_directories(audio_declick_test PRIVATE src)
    add_test(NAME audio_declick COMMAND audio_declick_test)
    add_executable(audio_pcm_capture_test tests/audio_pcm_capture_test.cpp src/audio_pcm_capture.cpp src/audio_diagnostics.cpp)
    target_include_directories(audio_pcm_capture_test PRIVATE src)
    target_link_libraries(audio_pcm_capture_test PRIVATE rex::runtime)
    add_test(NAME audio_pcm_capture COMMAND audio_pcm_capture_test)
    add_test(NAME audio_pcm_coasting_capture COMMAND audio_pcm_capture_test --coast)
    add_test(NAME audio_pcm_rolling_capture COMMAND audio_pcm_capture_test --rolling)
    add_executable(audio_notification_isolation_test tests/audio_notification_isolation_test.cpp src/audio_notification_isolation.cpp src/audio_start_volume.cpp)
    target_include_directories(audio_notification_isolation_test PRIVATE src "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(audio_notification_isolation_test PRIVATE rex::runtime)
    add_test(NAME audio_notification_isolation COMMAND audio_notification_isolation_test)
    add_executable(audio_voice_properties_test tests/audio_voice_properties_test.cpp src/audio_voice_properties.cpp)
    target_include_directories(audio_voice_properties_test PRIVATE src "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(audio_voice_properties_test PRIVATE rex::runtime)
    add_test(NAME audio_voice_properties COMMAND audio_voice_properties_test)
    add_executable(audio_hold_rules_test tests/audio_hold_rules_test.cpp)
    target_include_directories(audio_hold_rules_test PRIVATE src)
    add_test(NAME audio_hold_rules COMMAND audio_hold_rules_test)
    add_executable(audio_start_latency_test tests/audio_start_latency_test.cpp)
    target_include_directories(audio_start_latency_test PRIVATE src)
    add_test(NAME audio_start_latency COMMAND audio_start_latency_test)
    add_executable(crash_report_test tests/crash_report_test.cpp src/crash_report.cpp)
    target_include_directories(crash_report_test PRIVATE src)
    add_test(NAME crash_report COMMAND crash_report_test)
    add_executable(menu_pointer_geometry_test tests/menu_pointer_geometry_test.cpp)
    target_include_directories(menu_pointer_geometry_test PRIVATE src)
    add_test(NAME menu_pointer_geometry COMMAND menu_pointer_geometry_test)
    add_executable(menu_pointer_protocol_test tests/menu_pointer_protocol_test.cpp src/menu_pointer.cpp)
    target_include_directories(menu_pointer_protocol_test PRIVATE src "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(menu_pointer_protocol_test PRIVATE rex::runtime)
    add_test(NAME menu_pointer_protocol COMMAND menu_pointer_protocol_test)
    add_executable(controller_prompts_test tests/controller_prompts_test.cpp src/controller_prompts.cpp)
    target_include_directories(controller_prompts_test PRIVATE src "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(controller_prompts_test PRIVATE rex::runtime)
    add_test(NAME controller_prompt_visibility COMMAND controller_prompts_test)
    add_executable(steam_key_guard_test tests/steam_key_guard_test.cpp)
    target_include_directories(steam_key_guard_test PRIVATE src)
    target_link_libraries(steam_key_guard_test PRIVATE rex::runtime)
    add_test(NAME steam_desktop_keys COMMAND steam_key_guard_test)
    # Manual probe for the isolated aspect runtime; not a default regression
    # until its SDK correction has been validated and promoted.
    add_executable(video_aspect_probe tests/video_aspect_probe.cpp)
    target_link_libraries(video_aspect_probe PRIVATE rex::runtime)
    add_executable(menu_hover_test tests/menu_hover_test.cpp src/menu_pointer.cpp)
    target_include_directories(menu_hover_test PRIVATE src "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(menu_hover_test PRIVATE rex::runtime)
    add_test(NAME menu_hover_selection COMMAND menu_hover_test)
    add_executable(audio_trace_budget_test tests/audio_trace_budget_test.cpp)
    target_include_directories(audio_trace_budget_test PRIVATE src)
    add_test(NAME audio_trace_late_event_budget COMMAND audio_trace_budget_test)
    add_executable(audio_queue_trace_test tests/audio_queue_trace_test.cpp src/audio_queue_trace.cpp)
    target_include_directories(audio_queue_trace_test PRIVATE src "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(audio_queue_trace_test PRIVATE rex::runtime)
    add_test(NAME audio_queue_trace_passthrough COMMAND audio_queue_trace_test)
    add_executable(menu_hover_animation_test tests/menu_hover_animation_test.cpp src/menu_pointer.cpp src/menu_hover_animation.cpp)
    target_include_directories(menu_hover_animation_test PRIVATE src "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(menu_hover_animation_test PRIVATE rex::runtime)
    add_test(NAME menu_hover_animation_isolation COMMAND menu_hover_animation_test)
    add_executable(multiplayer_settings_test tests/multiplayer_settings_test.cpp src/multiplayer_settings.cpp)
    add_executable(first_save_test tests/first_save_test.cpp src/frontend_patch.cpp)
    target_include_directories(first_save_test PRIVATE src)
    target_link_libraries(first_save_test PRIVATE rex::runtime)
    add_test(NAME first_save_preservation COMMAND first_save_test)
    add_executable(empty_leaderboard_test tests/empty_leaderboard_test.cpp)
    target_include_directories(empty_leaderboard_test PRIVATE src)
    add_test(NAME empty_leaderboard COMMAND empty_leaderboard_test)
    target_include_directories(multiplayer_settings_test PRIVATE src)
    add_test(NAME multiplayer_settings COMMAND multiplayer_settings_test)
    add_executable(multiplayer_ping_test tests/multiplayer_ping_test.cpp src/multiplayer_ping.cpp)
    target_include_directories(multiplayer_ping_test PRIVATE src)
    target_link_libraries(multiplayer_ping_test PRIVATE ws2_32)
    add_test(NAME multiplayer_ping COMMAND multiplayer_ping_test)
    set_tests_properties(multiplayer_ping PROPERTIES TIMEOUT 12)
    add_executable(local_session_search_test tests/local_session_search_test.cpp)
    target_include_directories(local_session_search_test PRIVATE src)
    add_test(NAME local_session_search COMMAND local_session_search_test)
    add_executable(lan_discovery_test tests/lan_discovery_test.cpp src/lan_discovery.cpp)
    target_include_directories(lan_discovery_test PRIVATE src)
    target_link_libraries(lan_discovery_test PRIVATE ws2_32 iphlpapi)
    add_test(NAME lan_discovery COMMAND lan_discovery_test)
    set_tests_properties(lan_discovery PROPERTIES TIMEOUT 12)
    add_executable(pc_settings_store_test tests/pc_settings_store_test.cpp src/pc_settings_store.cpp)
    target_include_directories(pc_settings_store_test PRIVATE src)
    add_test(NAME pc_settings_persistence COMMAND pc_settings_store_test)
    add_executable(input_bindings_test tests/input_bindings_test.cpp)
    target_include_directories(input_bindings_test PRIVATE src)
    add_test(NAME input_bindings_rules COMMAND input_bindings_test)
    add_executable(graphics_api_test tests/graphics_api_test.cpp)
    target_include_directories(graphics_api_test PRIVATE src)
    add_test(NAME graphics_api_auto COMMAND graphics_api_test)
    add_executable(native_hud_table_test tests/native_hud_table_test.cpp)
    target_include_directories(native_hud_table_test PRIVATE src)
    add_test(NAME native_hud_languages COMMAND native_hud_table_test "${CMAKE_CURRENT_SOURCE_DIR}/native/hud")
    add_executable(renderer_work_queue_test tests/renderer_work_queue_test.cpp)
    target_include_directories(renderer_work_queue_test PRIVATE src)
    add_test(NAME renderer_work_queue COMMAND renderer_work_queue_test)
    set_tests_properties(renderer_work_queue PROPERTIES TIMEOUT 10)
endif()

# Keep optimized builds diagnosable. PDBs stay in the build tree, outside the setup payload.
if(OUTRUN_SPATIAL_FILTERS)
    add_executable(spatial_filters_test EXCLUDE_FROM_ALL tests/spatial_filters_test.cpp)
    target_link_libraries(spatial_filters_test PRIVATE rex::runtime)
    target_include_directories(spatial_filters_test PRIVATE out/dependencies/rexglue-sdk/thirdparty/renderdoc out/dependencies/rexglue-sdk/thirdparty/vulkan-headers/include)
endif()

if(WIN32 AND CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    target_compile_options(outrun PRIVATE -g -gcodeview)
    # The renderer and its libraries link into outrun.exe too: give them debug info as well, so crash
    # reports and profiles name their functions (without it every renderer frame showed as the nearest
    # exported hook, e.g. sub_82286760). Debug info only: the generated code is the same.
    foreach(_or_dbg IN ITEMS outrun_native outrun_plume outrun_xenosrecomp)
        if(TARGET ${_or_dbg})
            target_compile_options(${_or_dbg} PRIVATE -g -gcodeview)
        endif()
    endforeach()
    target_link_options(outrun PRIVATE "LINKER:/DEBUG")
    # Link map beside outrun.exe (crash reports give outrun.exe+offset); kept
    # with each build's local output, not part of the release ZIP.
    target_link_options(outrun PRIVATE "LINKER:/MAP:$<TARGET_FILE_DIR:outrun>/outrun.map")
endif()
