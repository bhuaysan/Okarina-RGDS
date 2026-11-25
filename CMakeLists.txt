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
