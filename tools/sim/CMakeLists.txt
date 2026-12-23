cmake_minimum_required(VERSION 3.16)
project(wled_fx_sim CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Without this CMake passes no optimisation flag at all, and an unoptimised
# build of 238 effects over a 16384 pixel canvas is slow enough to change what
# is practical to run. RelWithDebInfo keeps the line numbers the sanitizers
# need. Pass -DCMAKE_BUILD_TYPE=Debug to override.
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "Build type" FORCE)
endif()

# golden.txt has to match on every machine. A GCC that targets x86-64-v3, as on
# GitHub's ubuntu-26.04 image, or ARM turns a * b + c into one instruction that
# rounds once instead of twice, and 3D Cube then draws a few pixels differently.
add_compile_options(-ffp-contract=off)

option(WLED_FX_SANITIZE "Build the simulator with the address and undefined behaviour sanitizers" OFF)

set(ENGINE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../../components/wled_fx)

file(GLOB ENGINE_SOURCES ${ENGINE_DIR}/wf_*.cpp)

# The effect group table is built explicitly rather than by static initialisers,
# so that the same code works inside ESPHome where the sources become a static
# library. ESPHome's codegen emits this into main.cpp; here CMake writes it out
# from the same `#define WLED_FX_GROUP_<ID>` convention. The simulator always
# builds every effect, so no allow-list filtering is needed.
file(GLOB EFFECT_SOURCES ${ENGINE_DIR}/wf_effects_*.cpp)
set(GROUP_DECLS "")
set(GROUP_REFS "")
set(GROUP_COUNT 0)
foreach(effect_file ${EFFECT_SOURCES})
    file(READ ${effect_file} effect_text)
    string(REGEX MATCHALL "#define[ \t]+WLED_FX_GROUP_[A-Za-z0-9_]+" group_defines "${effect_text}")
    foreach(group_define ${group_defines})
        string(REGEX REPLACE "#define[ \t]+WLED_FX_GROUP_" "" group_id "${group_define}")
        string(APPEND GROUP_DECLS "extern const EffectGroup EFFECT_GROUP_${group_id};\n")
        if(GROUP_COUNT GREATER 0)
            string(APPEND GROUP_REFS ", ")
        endif()
        string(APPEND GROUP_REFS "&EFFECT_GROUP_${group_id}")
        math(EXPR GROUP_COUNT "${GROUP_COUNT} + 1")
    endforeach()
endforeach()
if(GROUP_COUNT EQUAL 0)
    message(FATAL_ERROR "No effect groups found in ${ENGINE_DIR}")
endif()
configure_file(groups_generated.cpp.in ${CMAKE_CURRENT_BINARY_DIR}/groups_generated.cpp @ONLY)
message(STATUS "wled_fx: linking ${GROUP_COUNT} effect group(s)")

# The allocation test registers five probe effects of its own next to the real
# ones, so it gets the same table with one more group on the end. The variables
# are only borrowed for the second configure_file.
set(REAL_GROUP_DECLS "${GROUP_DECLS}")
set(REAL_GROUP_REFS "${GROUP_REFS}")
set(REAL_GROUP_COUNT ${GROUP_COUNT})
string(APPEND GROUP_DECLS "extern const EffectGroup EFFECT_GROUP_ALLOC_PROBE;\n")
string(APPEND GROUP_REFS ", &EFFECT_GROUP_ALLOC_PROBE")
math(EXPR GROUP_COUNT "${GROUP_COUNT} + 1")
configure_file(groups_generated.cpp.in ${CMAKE_CURRENT_BINARY_DIR}/groups_alloc_test.cpp @ONLY)
# The pacing test's probe, whose frames take as long as the test says, the same way.
set(GROUP_DECLS "${REAL_GROUP_DECLS}extern const EffectGroup EFFECT_GROUP_PACING_PROBE;\n")
set(GROUP_REFS "${REAL_GROUP_REFS}, &EFFECT_GROUP_PACING_PROBE")
math(EXPR GROUP_COUNT "${REAL_GROUP_COUNT} + 1")
configure_file(groups_generated.cpp.in ${CMAKE_CURRENT_BINARY_DIR}/groups_pacing_test.cpp @ONLY)
set(GROUP_DECLS "${REAL_GROUP_DECLS}")
set(GROUP_REFS "${REAL_GROUP_REFS}")
set(GROUP_COUNT ${REAL_GROUP_COUNT})

# Heap allocation counting (alloc_count.cpp). The wrap options put a counter in
# front of malloc, calloc and realloc for every object in the target, and
# alloc_count.cpp replaces global operator new and delete on top of malloc, so
# between them every allocation the engine and the effects make is counted,
# under the sanitizers as well. The static runtime is for MinGW, whose shared
# libstdc++ DLL would keep calling its own operator new from the std::string
# and std::vector code compiled into it, where the replacement cannot reach.
set(ALLOC_COUNT_LINK_OPTIONS -Wl,--wrap=malloc -Wl,--wrap=calloc -Wl,--wrap=realloc)
if(MINGW)
    list(APPEND ALLOC_COUNT_LINK_OPTIONS -static-libstdc++ -static-libgcc)
endif()

add_executable(wled_fx_sim
    main.cpp
    alloc_count.cpp
    png_writer.cpp
    ${CMAKE_CURRENT_BINARY_DIR}/groups_generated.cpp
    ${ENGINE_SOURCES}
)

# WLED_FX_HOST_BUILD swaps the platform shim over to the standard library, and
# WLED_FX_ALL_EFFECTS compiles in every registered effect.
target_compile_definitions(wled_fx_sim PRIVATE WLED_FX_HOST_BUILD WLED_FX_ALL_EFFECTS)
target_include_directories(wled_fx_sim PRIVATE ${ENGINE_DIR})
target_compile_options(wled_fx_sim PRIVATE -Wall -Wextra -Wno-unused-parameter)
target_link_options(wled_fx_sim PRIVATE ${ALLOC_COUNT_LINK_OPTIONS})

if(WLED_FX_SANITIZE)
    target_compile_options(wled_fx_sim PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer -g)
    target_link_options(wled_fx_sim PRIVATE -fsanitize=address,undefined)
endif()

# The audio processing core is framework free, so the same pipeline the firmware
# runs can be fed synthetic PCM here. It needs no effects and no canvas, so it
# gets its own small executable rather than a flag on the simulator.
add_executable(wled_fx_audio_test
    audio_test.cpp
    ${ENGINE_DIR}/wf_audio.cpp
    ${ENGINE_DIR}/wf_audio_core.cpp
    ${ENGINE_DIR}/wf_fft.cpp
    ${ENGINE_DIR}/wf_math.cpp
    ${ENGINE_DIR}/wf_platform.cpp
)
target_compile_definitions(wled_fx_audio_test PRIVATE WLED_FX_HOST_BUILD)
target_include_directories(wled_fx_audio_test PRIVATE ${ENGINE_DIR})
target_compile_options(wled_fx_audio_test PRIVATE -Wall -Wextra -Wno-unused-parameter)

if(WLED_FX_SANITIZE)
    target_compile_options(wled_fx_audio_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer -g)
    target_link_options(wled_fx_audio_test PRIVATE -fsanitize=address,undefined)
endif()

# Benchmark and golden-frame check. Same sources, no images, no sanitizers by
# default: it exists to be built twice at two optimisation levels and compared,
# and to hash every pixel of every frame so a speed change that moved one is
# caught. See tools/sim/bench.cpp.
add_executable(wled_fx_bench
    bench.cpp
    ${CMAKE_CURRENT_BINARY_DIR}/groups_generated.cpp
    ${ENGINE_SOURCES}
)
target_compile_definitions(wled_fx_bench PRIVATE WLED_FX_HOST_BUILD WLED_FX_ALL_EFFECTS)
target_include_directories(wled_fx_bench PRIVATE ${ENGINE_DIR})
target_compile_options(wled_fx_bench PRIVATE -Wall -Wextra -Wno-unused-parameter)

# Behaviour tests: the questions a contact sheet cannot answer, such as which
# way a scrolling effect moves and whether a control leaks into the next effect.
add_executable(wled_fx_effect_test
    effect_test.cpp
    ${CMAKE_CURRENT_BINARY_DIR}/groups_generated.cpp
    ${ENGINE_SOURCES}
)
target_compile_definitions(wled_fx_effect_test PRIVATE WLED_FX_HOST_BUILD WLED_FX_ALL_EFFECTS)
target_include_directories(wled_fx_effect_test PRIVATE ${ENGINE_DIR})
target_compile_options(wled_fx_effect_test PRIVATE -Wall -Wextra -Wno-unused-parameter)

if(WLED_FX_SANITIZE)
    target_compile_options(wled_fx_effect_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer -g)
    target_link_options(wled_fx_effect_test PRIVATE -fsanitize=address,undefined)
endif()

# Zero allocation per frame: the counter's own self-test, probe effects that
# must trip the rule the simulator applies, and every effect change to the next
# effect and back. See tools/sim/alloc_test.cpp.
add_executable(wled_fx_alloc_test
    alloc_test.cpp
    alloc_count.cpp
    ${CMAKE_CURRENT_BINARY_DIR}/groups_alloc_test.cpp
    ${ENGINE_SOURCES}
)
target_compile_definitions(wled_fx_alloc_test PRIVATE WLED_FX_HOST_BUILD WLED_FX_ALL_EFFECTS)
target_include_directories(wled_fx_alloc_test PRIVATE ${ENGINE_DIR})
target_compile_options(wled_fx_alloc_test PRIVATE -Wall -Wextra -Wno-unused-parameter)
target_link_options(wled_fx_alloc_test PRIVATE ${ALLOC_COUNT_LINK_OPTIONS})

if(WLED_FX_SANITIZE)
    target_compile_options(wled_fx_alloc_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer -g)
    target_link_options(wled_fx_alloc_test PRIVATE -fsanitize=address,undefined)
endif()

# The stated C++ surface, components/wled_fx/api.h. Compiles the Game Day
# fixture, a copy of that firmware's lambda calls written against api.h, so a
# change that would break it fails here first, and checks every effect and
# palette name against lists read out of WLED's source (expected_names.py).
# It links wled_fx.cpp for the real WledFxController; the few ESPHome headers
# that needs come from esphome_stub/, and the display front end, which needs
# the rest of ESPHome, is left out by not defining USE_DISPLAY.
add_executable(wled_fx_api_test
    api_test.cpp
    gameday_fixture.cpp
    ${ENGINE_DIR}/wled_fx.cpp
    ${CMAKE_CURRENT_BINARY_DIR}/groups_generated.cpp
    ${ENGINE_SOURCES}
)
target_compile_definitions(wled_fx_api_test PRIVATE WLED_FX_HOST_BUILD WLED_FX_ALL_EFFECTS
    WLED_FX_EXPECTED_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
target_include_directories(wled_fx_api_test PRIVATE ${ENGINE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/esphome_stub)
target_compile_options(wled_fx_api_test PRIVATE -Wall -Wextra -Wno-unused-parameter)

if(WLED_FX_SANITIZE)
    target_compile_options(wled_fx_api_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer -g)
    target_link_options(wled_fx_api_test PRIVATE -fsanitize=address,undefined)
endif()

# Custom palettes, "Team" to "Team 4": the gradient WLED would build from the
# same stops, worked out by hand in the test, and the names, IDs and fallback
# that keep a build which never sets one on today's 72. Built like the API test
# above, for the real WledFxController.
add_executable(wled_fx_palette_test
    custom_palette_test.cpp
    ${ENGINE_DIR}/wled_fx.cpp
    ${CMAKE_CURRENT_BINARY_DIR}/groups_generated.cpp
    ${ENGINE_SOURCES}
)
target_compile_definitions(wled_fx_palette_test PRIVATE WLED_FX_HOST_BUILD WLED_FX_ALL_EFFECTS)
target_include_directories(wled_fx_palette_test PRIVATE ${ENGINE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/esphome_stub)
target_compile_options(wled_fx_palette_test PRIVATE -Wall -Wextra -Wno-unused-parameter)

if(WLED_FX_SANITIZE)
    target_compile_options(wled_fx_palette_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer -g)
    target_link_options(wled_fx_palette_test PRIVATE -fsanitize=address,undefined)
endif()

# The display front end's lifecycle (start, stop, autostart, on_start and
# on_stop, the main loop interval while running) and reset_control(). Unlike
# the target above this defines USE_DISPLAY, so wled_fx.cpp builds the real
# WledFxDisplay, against the Component, Application and Display stubs in
# esphome_stub/; the test drives the main loop and the clock itself.
add_executable(wled_fx_lifecycle_test
    lifecycle_test.cpp
    ${ENGINE_DIR}/wled_fx.cpp
    ${CMAKE_CURRENT_BINARY_DIR}/groups_generated.cpp
    ${ENGINE_SOURCES}
)
target_compile_definitions(wled_fx_lifecycle_test PRIVATE WLED_FX_HOST_BUILD WLED_FX_ALL_EFFECTS USE_DISPLAY)
target_include_directories(wled_fx_lifecycle_test PRIVATE ${ENGINE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/esphome_stub)
target_compile_options(wled_fx_lifecycle_test PRIVATE -Wall -Wextra -Wno-unused-parameter)

if(WLED_FX_SANITIZE)
    target_compile_options(wled_fx_lifecycle_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer -g)
    target_link_options(wled_fx_lifecycle_test PRIVATE -fsanitize=address,undefined)
endif()

# render_scale and mirror on the display front end: the smaller canvas, the
# blocks and reflections it is enlarged into, and the edge cases against
# tables worked out by hand. Built like the lifecycle test above.
add_executable(wled_fx_render_scale_test
    render_scale_test.cpp
    ${ENGINE_DIR}/wled_fx.cpp
    ${CMAKE_CURRENT_BINARY_DIR}/groups_generated.cpp
    ${ENGINE_SOURCES}
)
target_compile_definitions(wled_fx_render_scale_test PRIVATE WLED_FX_HOST_BUILD WLED_FX_ALL_EFFECTS USE_DISPLAY)
target_include_directories(wled_fx_render_scale_test PRIVATE ${ENGINE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/esphome_stub)
target_compile_options(wled_fx_render_scale_test PRIVATE -Wall -Wextra -Wno-unused-parameter)

if(WLED_FX_SANITIZE)
    target_compile_options(wled_fx_render_scale_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer -g)
    target_link_options(wled_fx_render_scale_test PRIVATE -fsanitize=address,undefined)
endif()

# The LVGL layer (wled_fx_lvgl.cpp): the RGB565 it writes into a canvas's draw
# buffer, the canvas it makes on a page, z-order, opacity, and that a hidden,
# stopped or switched off layer renders and allocates nothing. Built with
# USE_LVGL against the LVGL 9 stub in esphome_stub/lvgl.h; see lvgl_test.cpp.
add_executable(wled_fx_lvgl_test
    lvgl_test.cpp
    alloc_count.cpp
    ${ENGINE_DIR}/wled_fx.cpp
    ${ENGINE_DIR}/wled_fx_lvgl.cpp
    ${CMAKE_CURRENT_BINARY_DIR}/groups_generated.cpp
    ${ENGINE_SOURCES}
)
target_compile_definitions(wled_fx_lvgl_test PRIVATE WLED_FX_HOST_BUILD WLED_FX_ALL_EFFECTS USE_DISPLAY USE_LVGL USE_LVGL_CANVAS)
target_include_directories(wled_fx_lvgl_test PRIVATE ${ENGINE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/esphome_stub)
target_compile_options(wled_fx_lvgl_test PRIVATE -Wall -Wextra -Wno-unused-parameter)
target_link_options(wled_fx_lvgl_test PRIVATE ${ALLOC_COUNT_LINK_OPTIONS})

if(WLED_FX_SANITIZE)
    target_compile_options(wled_fx_lvgl_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer -g)
    target_link_options(wled_fx_lvgl_test PRIVATE -fsanitize=address,undefined)
endif()

# The render library: wled_fx_render.h, a plain C call that renders an effect
# into a buffer, for another program to link. Same engine, same effects and
# the simulator's preview timing, so its frames are the gallery's. Another
# CMake project takes it with add_subdirectory(<this folder> ... EXCLUDE_FROM_ALL)
# and target_link_libraries(... wled_fx::render); render/example/ is one.
add_library(wled_fx_render STATIC
    render/wled_fx_render.cpp
    ${CMAKE_CURRENT_BINARY_DIR}/groups_generated.cpp
    ${ENGINE_SOURCES}
)
add_library(wled_fx::render ALIAS wled_fx_render)
target_compile_definitions(wled_fx_render PRIVATE WLED_FX_HOST_BUILD WLED_FX_ALL_EFFECTS)
target_include_directories(wled_fx_render
    PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/render
    PRIVATE ${ENGINE_DIR})
target_compile_options(wled_fx_render PRIVATE -Wall -Wextra -Wno-unused-parameter)
set_target_properties(wled_fx_render PROPERTIES POSITION_INDEPENDENT_CODE ON)

# Frame pacing on the display front end: skip_late_frames, the runaway guard,
# the throttle and the skipped frame count, against a simulated clock that a
# probe effect moves on by however long the test says its frame takes. See
# tools/sim/pacing_test.cpp.
add_executable(wled_fx_pacing_test
    pacing_test.cpp
    alloc_count.cpp
    ${ENGINE_DIR}/wled_fx.cpp
    ${CMAKE_CURRENT_BINARY_DIR}/groups_pacing_test.cpp
    ${ENGINE_SOURCES}
)
target_compile_definitions(wled_fx_pacing_test PRIVATE WLED_FX_HOST_BUILD WLED_FX_ALL_EFFECTS USE_DISPLAY)
target_include_directories(wled_fx_pacing_test PRIVATE ${ENGINE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/esphome_stub)
target_compile_options(wled_fx_pacing_test PRIVATE -Wall -Wextra -Wno-unused-parameter)
target_link_options(wled_fx_pacing_test PRIVATE ${ALLOC_COUNT_LINK_OPTIONS})

if(WLED_FX_SANITIZE)
    target_compile_options(wled_fx_pacing_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer -g)
    target_link_options(wled_fx_pacing_test PRIVATE -fsanitize=address,undefined)
endif()

# One-shot playback (WledFxController::play_once()) on the display front end,
# built like the lifecycle test above: frame 129 of a 3 s one-shot at 43 fps,
# the state that comes back, a second call, the fades, until_dark against probe
# effects of its own (in the probe slot of the allocation test's group table),
# and no allocation across 50 one-shots.
add_executable(wled_fx_one_shot_test
    one_shot_test.cpp
    alloc_count.cpp
    ${ENGINE_DIR}/wled_fx.cpp
    ${CMAKE_CURRENT_BINARY_DIR}/groups_alloc_test.cpp
    ${ENGINE_SOURCES}
)
target_compile_definitions(wled_fx_one_shot_test PRIVATE WLED_FX_HOST_BUILD WLED_FX_ALL_EFFECTS USE_DISPLAY)
target_include_directories(wled_fx_one_shot_test PRIVATE ${ENGINE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/esphome_stub)
target_compile_options(wled_fx_one_shot_test PRIVATE -Wall -Wextra -Wno-unused-parameter)
target_link_options(wled_fx_one_shot_test PRIVATE ${ALLOC_COUNT_LINK_OPTIONS})

if(WLED_FX_SANITIZE)
    target_compile_options(wled_fx_one_shot_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer -g)
    target_link_options(wled_fx_one_shot_test PRIVATE -fsanitize=address,undefined)
endif()

# Crossfades between effects (Engine::set_transition_ms()) through the display
# front end, built like the one-shot test: the midpoint frame against the two
# effects rendered alone, the ramp, RGB565, a change during a crossfade, no
# allocation per crossfade, and the second canvas's size at large geometries.
add_executable(wled_fx_crossfade_test
    crossfade_test.cpp
    alloc_count.cpp
    ${ENGINE_DIR}/wled_fx.cpp
    ${CMAKE_CURRENT_BINARY_DIR}/groups_generated.cpp
    ${ENGINE_SOURCES}
)
target_compile_definitions(wled_fx_crossfade_test PRIVATE WLED_FX_HOST_BUILD WLED_FX_ALL_EFFECTS USE_DISPLAY)
target_include_directories(wled_fx_crossfade_test PRIVATE ${ENGINE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/esphome_stub)
target_compile_options(wled_fx_crossfade_test PRIVATE -Wall -Wextra -Wno-unused-parameter)
target_link_options(wled_fx_crossfade_test PRIVATE ${ALLOC_COUNT_LINK_OPTIONS})

if(WLED_FX_SANITIZE)
    target_compile_options(wled_fx_crossfade_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer -g)
    target_link_options(wled_fx_crossfade_test PRIVATE -fsanitize=address,undefined)
endif()

# The output stage (wf_output.h and the display front end's write_frame_()):
# the ordered dither into RGB565, checked against a converter and a Bayer
# matrix written out again in the test. Built like the lifecycle test, with
# USE_DISPLAY against the stubs in esphome_stub/.
add_executable(wled_fx_output_test
    output_test.cpp
    ${ENGINE_DIR}/wled_fx.cpp
    ${CMAKE_CURRENT_BINARY_DIR}/groups_generated.cpp
    ${ENGINE_SOURCES}
)
target_compile_definitions(wled_fx_output_test PRIVATE WLED_FX_HOST_BUILD WLED_FX_ALL_EFFECTS USE_DISPLAY)
target_include_directories(wled_fx_output_test PRIVATE ${ENGINE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/esphome_stub)
target_compile_options(wled_fx_output_test PRIVATE -Wall -Wextra -Wno-unused-parameter)

if(WLED_FX_SANITIZE)
    target_compile_options(wled_fx_output_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer -g)
    target_link_options(wled_fx_output_test PRIVATE -fsanitize=address,undefined)
endif()
