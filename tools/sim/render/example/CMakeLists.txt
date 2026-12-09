# Another CMake project linking the render library, the way wled_fx_render.h
# says to. CI builds it and checks its frames against the simulator's.
#
#     cmake -S tools/sim/render/example -B build-render -G Ninja
#     cmake --build build-render
#     build-render/render_example --size 64x32 --out frames
cmake_minimum_required(VERSION 3.16)
project(wled_fx_render_example C CXX)

add_subdirectory(../.. wled_fx EXCLUDE_FROM_ALL)

add_executable(render_example main.c)
target_link_libraries(render_example PRIVATE wled_fx::render)
