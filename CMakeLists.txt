cmake_minimum_required(VERSION 3.20)
project(romtool LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_executable(romtool romtool/src/romtool.cpp)
target_compile_options(romtool PRIVATE -Wall -Wextra -Werror)
set_target_properties(romtool PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")

# The ISA decoder's fixture test. Hand-encoded words, no ROM, no assembler: it
# must build warning-clean, because a decoder that warns is a decoder nobody
# reads the output of.
add_executable(decode_test recomp/decode_test.cpp recomp/isa.cpp)
target_include_directories(decode_test PRIVATE recomp)
target_compile_options(decode_test PRIVATE -Wall -Wextra -Werror)
set_target_properties(decode_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")

# The Thumb-1 decoder's fixture test: same discipline, own table, and a 32-bit first halfword
# is refused by name rather than paired with a second one. Test only; the loop cap is real.
add_executable(thumb_decode_test recomp/thumb_decode_test.cpp recomp/thumb.cpp)
target_include_directories(thumb_decode_test PRIVATE recomp)
target_compile_options(thumb_decode_test PRIVATE -Wall -Wextra -Werror)
set_target_properties(thumb_decode_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")

# The VFPv2 decoder's fixture test, plus the refusals that carry this slice.
add_executable(vfp_decode_test recomp/vfp_decode_test.cpp recomp/vfp.cpp)
target_include_directories(vfp_decode_test PRIVATE recomp)
target_compile_options(vfp_decode_test PRIVATE -Wall -Wextra -Werror)
set_target_properties(vfp_decode_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")

# The differential harness: the block interpreter against the qemu ARM11 oracle. qemu-arm is
# a run-time dependency only, so the harness refuses loudly instead of passing quietly.
add_executable(diff_test recomp/diff_test.cpp recomp/interp.cpp recomp/isa.cpp)
target_include_directories(diff_test PRIVATE recomp)
target_compile_options(diff_test PRIVATE -Wall -Wextra -Werror)
set_target_properties(diff_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")

# runtime/pica: the PICA200 command processor (ROADMAP D13, D16). Host code, 64-bit here and
# later Android arm64: no exceptions, no RTTI (AGENTS.md section 3), no GL in it yet.
add_library(pica STATIC runtime/pica/pica.cpp)
target_include_directories(pica PUBLIC runtime/pica)
target_compile_options(pica PRIVATE -Wall -Wextra -Werror -fno-exceptions -fno-rtti)

# Its tests: one host program per tests/pica/t_<name>.cpp, built as build/pica/t_<name> and run
# by tests/run.sh. Adding the file is all it takes.
file(GLOB PICA_TESTS CONFIGURE_DEPENDS tests/pica/t_*.cpp)
foreach(src ${PICA_TESTS})
  get_filename_component(name ${src} NAME_WE)
  add_executable(pica_${name} ${src})
  target_link_libraries(pica_${name} PRIVATE pica)
  target_compile_options(pica_${name} PRIVATE -Wall -Wextra -Werror -fno-exceptions -fno-rtti)
  set_target_properties(pica_${name} PROPERTIES OUTPUT_NAME ${name}
                        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/pica")
endforeach()

# pica-replay (cards 060-a, 060-b): the host tool that replays a --capture recording through
# runtime/pica headless and writes and compares PNGs (ROADMAP D13-D15). Host only, 64-bit. Its one
# outside dependency is the system's Mesa EGL and GLES 3.2 (D15), found through pkg-config: a host
# without them fails here, by name, not in a test.
find_package(PkgConfig REQUIRED)
pkg_check_modules(MESA_GLES REQUIRED IMPORTED_TARGET egl glesv2)
add_executable(pica-replay runtime/pica/replay/main.cpp runtime/pica/replay/png.cpp
               runtime/pica/replay/egl.cpp runtime/pica/replay/replay.cpp)
target_link_libraries(pica-replay PRIVATE pica PkgConfig::MESA_GLES)
target_compile_options(pica-replay PRIVATE -Wall -Wextra -Werror -fno-exceptions -fno-rtti)
set_target_properties(pica-replay PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
