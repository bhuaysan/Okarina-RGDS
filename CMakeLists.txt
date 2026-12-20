cmake_minimum_required(VERSION 3.20)
project(romtool LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# `cmake --build build` without a number: Ninja would start more compilers than the host has
# threads. tools/jobs.sh has the number; it is read when CMake configures. (Ninja only: make
# starts one at a time by itself.)
execute_process(COMMAND sh "${CMAKE_SOURCE_DIR}/tools/jobs.sh" OUTPUT_VARIABLE OKARINA_JOBS
                OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
set_property(GLOBAL PROPERTY JOB_POOLS compile=${OKARINA_JOBS})
set(CMAKE_JOB_POOL_COMPILE compile)
set(CMAKE_JOB_POOL_LINK compile)

add_executable(romtool romtool/src/romtool.cpp)
target_compile_options(romtool PRIVATE -Wall -Wextra -Werror)
set_target_properties(romtool PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")

# romtool's core as the app's import compiles it (romtool/src/romcore.h, ROADMAP item 144): the
# same source without its main, with the app's -fno-exceptions -fno-rtti, as build/romcore/t_romcore.
add_executable(romtool_t_romcore tests/romtool/t_romcore.cpp romtool/src/romtool.cpp)
target_include_directories(romtool_t_romcore PRIVATE romtool/src)
target_compile_definitions(romtool_t_romcore PRIVATE ROMTOOL_NO_MAIN)
target_compile_options(romtool_t_romcore PRIVATE -Wall -Wextra -Werror -fno-exceptions -fno-rtti)
set_target_properties(romtool_t_romcore PROPERTIES OUTPUT_NAME t_romcore
                      RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/romcore")

# runtime/pica: the PICA200 command processor (ROADMAP D13, D16). Host code, 64-bit here and
# later Android arm64: no exceptions, no RTTI (AGENTS.md §6), no GL in it yet.
add_library(pica STATIC runtime/pica/pica.cpp runtime/pica/draw.cpp runtime/pica/transfer.cpp
            runtime/pica/vsh.cpp runtime/pica/combiner.cpp)
target_sources(pica PRIVATE runtime/pica/texture.cpp)  # card 073, texture decoders
target_sources(pica PRIVATE runtime/pica/texunit.cpp)  # card 074-a, texture units
target_sources(pica PRIVATE runtime/pica/fog.cpp)  # card 076, fog
target_sources(pica PRIVATE runtime/pica/lighting.cpp)  # item 136, fragment lighting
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

# The program list (ROADMAP item 141, runtime/pica/replay/shaderlist.h): no GL, so it is its own
# library beside pica_gl; the app compiles it with the rest of runtime/pica/replay (app/build.sh).
add_library(pica_list STATIC runtime/pica/replay/shaderlist.cpp)
target_include_directories(pica_list PUBLIC runtime/pica/replay)
target_link_libraries(pica_list PUBLIC pica)
target_compile_options(pica_list PRIVATE -Wall -Wextra -Werror -fno-exceptions -fno-rtti)
target_link_libraries(pica_t_shaderlist PRIVATE pica_list)
# shader-list: the list on the host (`shader-list <rom>:<offset>:<size>`), its words for the ROM
# check against tools/material-sweep.py, and its check against a --capture recording.
add_executable(shader-list tools/shader-list.cpp)
target_link_libraries(shader-list PRIVATE pica_list)
target_compile_options(shader-list PRIVATE -Wall -Wextra -Werror -fno-exceptions -fno-rtti)
set_target_properties(shader-list PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")

# pica-replay (cards 060-a, 060-b): the host tool that replays a --capture recording through
# runtime/pica headless and writes and compares PNGs (ROADMAP D13-D15). Host only, 64-bit. Its one
# outside dependency is the system's Mesa EGL and GLES 3.2 (D15), found through pkg-config: a host
# without them fails here, by name, not in a test.
find_package(PkgConfig REQUIRED)
pkg_check_modules(MESA_GLES REQUIRED IMPORTED_TARGET egl glesv2)
# Its GL half (card 067-a) is a library, so that tests/pica/g_<name>.cpp, the tests that need a
# GL context, link it too; they are built as build/pica/g_<name> and run like the t_ tests.
add_library(pica_gl STATIC runtime/pica/replay/png.cpp runtime/pica/replay/egl.cpp
            runtime/pica/replay/targets.cpp runtime/pica/replay/pipeline.cpp
            runtime/pica/replay/vshader.cpp runtime/pica/replay/fshader.cpp
            runtime/pica/replay/textures.cpp runtime/pica/replay/profile.cpp
            runtime/pica/replay/hud.cpp runtime/pica/replay/pairlink.cpp
            runtime/pica/replay/calls.cpp runtime/pica/replay/glcompat.cpp
            runtime/pica/replay/persist.cpp runtime/pica/replay/kept.cpp)
target_include_directories(pica_gl PUBLIC runtime/pica/replay)
target_link_libraries(pica_gl PUBLIC pica PkgConfig::MESA_GLES)
target_compile_options(pica_gl PRIVATE -Wall -Wextra -Werror -fno-exceptions -fno-rtti)
add_executable(pica-replay runtime/pica/replay/main.cpp runtime/pica/replay/replay.cpp)
target_link_libraries(pica-replay PRIVATE pica_gl)
target_compile_options(pica-replay PRIVATE -Wall -Wextra -Werror -fno-exceptions -fno-rtti)
set_target_properties(pica-replay PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
# material-judge (ROADMAP item 132, sweep c): the renderer's combiner and fragment checks on the
# register words tools/material-sweep.py decodes from the RomFS's materials. No GL.
add_executable(material-judge tools/material-judge.cpp)
target_link_libraries(material-judge PRIVATE pica)
target_compile_options(material-judge PRIVATE -Wall -Wextra -Werror -fno-exceptions -fno-rtti)
set_target_properties(material-judge PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
# ctxb-decode: one RomFS .ctxb texture to raw RGBA through runtime/pica's decoder, for
# tools/extract-ui-assets.py (HUD and menu textures for upscaling). No GL.
add_executable(ctxb-decode tools/ctxb-decode.cpp)
target_link_libraries(ctxb-decode PRIVATE pica)
target_compile_options(ctxb-decode PRIVATE -Wall -Wextra -Werror -fno-exceptions -fno-rtti)
set_target_properties(ctxb-decode PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
# pica-live (round 078-b): the boundary's reader on the host, the app's loop without a window.
add_executable(pica-live runtime/pica/replay/live.cpp runtime/pica/replay/replay.cpp)
target_link_libraries(pica-live PRIVATE pica_gl)
target_compile_options(pica-live PRIVATE -Wall -Wextra -Werror -fno-exceptions -fno-rtti)
set_target_properties(pica-live PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
file(GLOB PICA_GL_TESTS CONFIGURE_DEPENDS tests/pica/g_*.cpp)
foreach(src ${PICA_GL_TESTS})
  get_filename_component(name ${src} NAME_WE)
  add_executable(pica_${name} ${src})
  # Round 115: g_session drives the replay's session (replay.h), which lives in replay.cpp; so
  # does g_leftout (item 158, the player's mode).
  if(name STREQUAL "g_session" OR name STREQUAL "g_leftout")
    target_sources(pica_${name} PRIVATE runtime/pica/replay/replay.cpp)
  endif()
  if(name STREQUAL "g_textures")
    target_link_options(pica_${name} PRIVATE -Wl,--wrap=realloc)
  elseif(name STREQUAL "g_cache_alloc")
    target_link_options(pica_${name} PRIVATE -Wl,--wrap=calloc,--wrap=realloc,--wrap=free)
  endif()
  target_link_libraries(pica_${name} PRIVATE pica_gl)
  target_compile_options(pica_${name} PRIVATE -Wall -Wextra -Werror -fno-exceptions -fno-rtti)
  set_target_properties(pica_${name} PROPERTIES OUTPUT_NAME ${name}
                        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/pica")
endforeach()

# The boundary between the guest and the app (runtime/shared/boundary.h, ROADMAP D17, round 078):
# one host program per tests/boundary/t_<name>.cpp, built as build/boundary/t_<name> and run by
# tests/run.sh with a scratch directory.
file(GLOB BOUNDARY_TESTS CONFIGURE_DEPENDS tests/boundary/t_*.cpp)
foreach(src ${BOUNDARY_TESTS})
  get_filename_component(name ${src} NAME_WE)
  add_executable(boundary_${name} ${src})
  target_include_directories(boundary_${name} PRIVATE runtime/shared)
  target_compile_options(boundary_${name} PRIVATE -Wall -Wextra -Werror -fno-exceptions -fno-rtti)
  set_target_properties(boundary_${name} PROPERTIES OUTPUT_NAME ${name}
                        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/boundary")
endforeach()

# The app's audio resampler (app/jni/resample.h, round 104): the header the app's AAudio callback
# uses, built for the host as build/app/t_resample and run by tests/run.sh.
add_executable(app_t_resample tests/app/t_resample.cpp)
target_include_directories(app_t_resample PRIVATE app/jni)
target_compile_options(app_t_resample PRIVATE -Wall -Wextra -Werror -fno-exceptions -fno-rtti)
target_link_libraries(app_t_resample PRIVATE m)
set_target_properties(app_t_resample PROPERTIES OUTPUT_NAME t_resample
                      RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/app")

# The app's audio sink (app/jni/audio.cpp, round 105): the file the app runs, compiled against the
# AAudio and liblog stand-ins in tests/app/fake/ (tests/app/fake.h), as build/app/t_audio_sink.
add_executable(app_t_audio_sink tests/app/t_audio_sink.cpp tests/app/fake_audio.cpp app/jni/audio.cpp)
target_include_directories(app_t_audio_sink PRIVATE tests/app/fake tests/app app/jni)
target_compile_options(app_t_audio_sink PRIVATE -Wall -Wextra -Werror -fno-exceptions -fno-rtti)
target_link_libraries(app_t_audio_sink PRIVATE pthread)
set_target_properties(app_t_audio_sink PROPERTIES OUTPUT_NAME t_audio_sink
                      RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/app")

# The app's private-directory check (app/jni/private_dir.h, round 128).
add_executable(app_t_private_dir tests/app/t_private_dir.cpp)
target_include_directories(app_t_private_dir PRIVATE app/jni)
target_compile_options(app_t_private_dir PRIVATE -Wall -Wextra -Werror -fno-exceptions -fno-rtti)
set_target_properties(app_t_private_dir PROPERTIES OUTPUT_NAME t_private_dir
                      RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/app")

# The recording of an owner's play (app/jni/record.h, round 150), as build/app/t_record.
add_executable(app_t_record tests/app/t_record.cpp)
target_include_directories(app_t_record PRIVATE app/jni)
target_compile_options(app_t_record PRIVATE -Wall -Wextra -Werror -fno-exceptions -fno-rtti)
set_target_properties(app_t_record PROPERTIES OUTPUT_NAME t_record
                      RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/app")

# R3's counter (app/jni/counter.h, round 150), as build/app/t_counter.
add_executable(app_t_counter tests/app/t_counter.cpp)
target_include_directories(app_t_counter PRIVATE app/jni)
target_compile_options(app_t_counter PRIVATE -Wall -Wextra -Werror -fno-exceptions -fno-rtti)
set_target_properties(app_t_counter PROPERTIES OUTPUT_NAME t_counter
                      RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/app")

# The stick clicks and their savestate chords (app/jni/chord.h, ROADMAP item 131), as build/app/t_chord.
add_executable(app_t_chord tests/app/t_chord.cpp)
target_include_directories(app_t_chord PRIVATE app/jni)
target_compile_options(app_t_chord PRIVATE -Wall -Wextra -Werror -fno-exceptions -fno-rtti)
set_target_properties(app_t_chord PROPERTIES OUTPUT_NAME t_chord
                      RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/app")

# The in-game menu without the run (app/jni/menu.h) and its screenshot's PNG (app/jni/png_store.h),
# as build/app/t_menu; with the guest's title table, which the menu's languages are compared to.
add_executable(app_t_menu tests/app/t_menu.cpp app/linux/text.cpp runtime/guest/title.cpp)
target_include_directories(app_t_menu PRIVATE app/jni runtime/guest)
target_compile_options(app_t_menu PRIVATE -Wall -Wextra -Werror -fno-exceptions -fno-rtti)
set_target_properties(app_t_menu PROPERTIES OUTPUT_NAME t_menu
                      RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/app")

# The on-time count (app/jni/ontime.h, round 151), as build/app/t_ontime.
add_executable(app_t_ontime tests/app/t_ontime.cpp)
target_include_directories(app_t_ontime PRIVATE app/jni)
target_compile_options(app_t_ontime PRIVATE -Wall -Wextra -Werror -fno-exceptions -fno-rtti)
set_target_properties(app_t_ontime PROPERTIES OUTPUT_NAME t_ontime
                      RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/app")

# Aiming by motion's pure half (app/jni/motion_core.cpp, ROADMAP item 128), as build/app/t_motion.
add_executable(app_t_motion tests/app/t_motion.cpp app/jni/motion_core.cpp)
target_include_directories(app_t_motion PRIVATE app/jni)
target_compile_options(app_t_motion PRIVATE -Wall -Wextra -Werror -fno-exceptions -fno-rtti)
target_link_libraries(app_t_motion PRIVATE m)
set_target_properties(app_t_motion PROPERTIES OUTPUT_NAME t_motion
                      RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/app")

# The app's blit (app/jni/blit.h, round 149): its placement and its shaders run on the host's GLES
# 3.2 and read back, as build/app/g_blit.
add_executable(app_g_blit tests/app/g_blit.cpp)
target_include_directories(app_g_blit PRIVATE app/jni)
target_link_libraries(app_g_blit PRIVATE pica_gl)
target_compile_options(app_g_blit PRIVATE -Wall -Wextra -Werror -fno-exceptions -fno-rtti)
set_target_properties(app_g_blit PROPERTIES OUTPUT_NAME g_blit
                      RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/app")

# Item 141 slice 2: the stamp, the link pool and the first start's order (app/jni/shader_prep.h).
add_executable(app_t_shader_prep tests/app/t_shader_prep.cpp)
target_include_directories(app_t_shader_prep PRIVATE app/jni)
target_compile_options(app_t_shader_prep PRIVATE -Wall -Wextra -Werror -fno-exceptions -fno-rtti)
target_link_libraries(app_t_shader_prep PRIVATE pthread)
set_target_properties(app_t_shader_prep PROPERTIES OUTPUT_NAME t_shader_prep
                      RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/app")

# The touch mapping (app/jni/input.h touch_pixel, round 149), as build/app/t_touch.
add_executable(app_t_touch tests/app/t_touch.cpp)
target_include_directories(app_t_touch PRIVATE app/jni)
target_compile_options(app_t_touch PRIVATE -Wall -Wextra -Werror -fno-exceptions -fno-rtti)
target_link_libraries(app_t_touch PRIVATE m)
set_target_properties(app_t_touch PROPERTIES OUTPUT_NAME t_touch
                      RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/app")

# okarina-linux's glue on the host (ROADMAP item 147, D63): the panels' choice and presents over
# a fake device (app/linux/kms.cpp), and the command line (app/linux/cli.cpp), as build/app/
# t_linux_kms and t_linux_cli. The program itself is cross-built for aarch64 (tools/linux/build.sh).
add_executable(app_t_linux_kms tests/app/t_linux_kms.cpp app/linux/kms.cpp)
target_include_directories(app_t_linux_kms PRIVATE app/linux app/jni)
target_compile_options(app_t_linux_kms PRIVATE -Wall -Wextra -Werror -fno-exceptions -fno-rtti)
set_target_properties(app_t_linux_kms PROPERTIES OUTPUT_NAME t_linux_kms
                      RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/app")
add_executable(app_t_linux_clock tests/app/t_linux_clock.cpp app/linux/platform_linux.cpp
               app/linux/kms.cpp)
target_include_directories(app_t_linux_clock PRIVATE app/linux app/jni)
target_compile_options(app_t_linux_clock PRIVATE -Wall -Wextra -Werror -fno-exceptions -fno-rtti)
set_target_properties(app_t_linux_clock PROPERTIES OUTPUT_NAME t_linux_clock
                      RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/app")
# okarina-linux's log, its ring and its thread (tests/app/t_linux_log.cpp), as build/app/t_linux_log.
add_executable(app_t_linux_log tests/app/t_linux_log.cpp app/linux/log_ring.cpp)
target_include_directories(app_t_linux_log PRIVATE app/linux app/jni)
target_compile_options(app_t_linux_log PRIVATE -Wall -Wextra -Werror -fno-exceptions -fno-rtti)
target_link_libraries(app_t_linux_log PRIVATE pthread)
set_target_properties(app_t_linux_log PROPERTIES OUTPUT_NAME t_linux_log
                      RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/app")
# The guest's log and recording on a disk that hangs (app/jni/guest_file.h), as build/app/t_guest_file.
add_executable(app_t_guest_file tests/app/t_guest_file.cpp)
target_include_directories(app_t_guest_file PRIVATE app/jni)
target_compile_options(app_t_guest_file PRIVATE -Wall -Wextra -Werror -fno-exceptions -fno-rtti)
target_link_libraries(app_t_guest_file PRIVATE pthread)
set_target_properties(app_t_guest_file PROPERTIES OUTPUT_NAME t_guest_file
                      RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/app")
# The core on okarina-linux's platform over a fake DRM device (tests/app/t_linux_core.cpp): app.cpp
# with platform_linux.cpp, kms.cpp and the Linux stand-ins, EGL and the replay the fakes' as t_app's.
add_executable(app_t_linux_core tests/app/t_linux_core.cpp tests/app/fake_platform.cpp
               tests/app/fake_audio.cpp app/jni/app.cpp app/jni/motion_core.cpp
               app/linux/platform_linux.cpp app/linux/kms.cpp app/linux/standins.cpp
               app/linux/audio_alsa.cpp app/jni/input_core.cpp app/linux/text.cpp)
target_include_directories(app_t_linux_core PRIVATE tests/app/fake tests/app app/jni app/linux
                           runtime/pica runtime/pica/replay)
target_compile_options(app_t_linux_core PRIVATE -Wall -Wextra -Werror -fno-exceptions -fno-rtti)
target_link_libraries(app_t_linux_core PRIVATE pthread)
set_target_properties(app_t_linux_core PROPERTIES OUTPUT_NAME t_linux_core
                      RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/app")
# okarina-linux's audio sink over a fake ALSA PCM (tests/app/t_linux_audio.cpp, item 147 slice 4).
add_executable(app_t_linux_audio tests/app/t_linux_audio.cpp app/linux/audio_alsa.cpp)
target_include_directories(app_t_linux_audio PRIVATE app/linux app/jni)
target_compile_options(app_t_linux_audio PRIVATE -Wall -Wextra -Werror -fno-exceptions -fno-rtti)
target_link_libraries(app_t_linux_audio PRIVATE pthread)
set_target_properties(app_t_linux_audio PROPERTIES OUTPUT_NAME t_linux_audio
                      RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/app")
# okarina-linux's input over fake evdev devices (tests/app/t_linux_evdev.cpp, item 147 slice 3):
# the reader and its mapping into the portable input half and the boundary's input sample.
add_executable(app_t_linux_evdev tests/app/t_linux_evdev.cpp app/linux/evdev.cpp
               app/jni/input_core.cpp)
target_include_directories(app_t_linux_evdev PRIVATE app/linux app/jni)
target_compile_options(app_t_linux_evdev PRIVATE -Wall -Wextra -Werror -fno-exceptions -fno-rtti)
target_link_libraries(app_t_linux_evdev PRIVATE pthread m)
set_target_properties(app_t_linux_evdev PROPERTIES OUTPUT_NAME t_linux_evdev
                      RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/app")
# Falsify round 305: the edges t_linux_evdev leaves open (tests/app/t_linux_evdev_edges.cpp).
add_executable(app_t_linux_evdev_edges tests/app/t_linux_evdev_edges.cpp app/linux/evdev.cpp
               app/jni/input_core.cpp)
target_include_directories(app_t_linux_evdev_edges PRIVATE app/linux app/jni)
target_compile_options(app_t_linux_evdev_edges PRIVATE -Wall -Wextra -Werror -fno-exceptions
                       -fno-rtti)
target_link_libraries(app_t_linux_evdev_edges PRIVATE pthread m)
set_target_properties(app_t_linux_evdev_edges PROPERTIES OUTPUT_NAME t_linux_evdev_edges
                      RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/app")
# okarina-linux's text on a panel (tests/app/t_linux_text.cpp, item 167): the font, wrap, drawing.
add_executable(app_t_linux_text tests/app/t_linux_text.cpp app/linux/text.cpp)
target_include_directories(app_t_linux_text PRIVATE app/linux)
target_compile_options(app_t_linux_text PRIVATE -Wall -Wextra -Werror -fno-exceptions -fno-rtti)
set_target_properties(app_t_linux_text PROPERTIES OUTPUT_NAME t_linux_text
                      RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/app")
# okarina-linux's first-start links, the parts without a device (tests/app/t_linux_prelink.cpp,
# item 168): the RomFS spec, the build's identity, the panels' texts.
add_executable(app_t_linux_prelink tests/app/t_linux_prelink.cpp app/linux/prelink.cpp)
target_include_directories(app_t_linux_prelink PRIVATE app/linux app/jni)
target_compile_options(app_t_linux_prelink PRIVATE -Wall -Wextra -Werror -fno-exceptions -fno-rtti)
set_target_properties(app_t_linux_prelink PROPERTIES OUTPUT_NAME t_linux_prelink
                      RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/app")
# Falsify round 320: the links before play (app/jni/shader_link.cpp) on a stand-in EGL, GL,
# fshader and vshader, with the real program list over a synthetic RomFS (tests/app/t_shader_link.cpp).
add_executable(app_t_shader_link tests/app/t_shader_link.cpp app/jni/shader_link.cpp)
target_include_directories(app_t_shader_link PRIVATE app/jni runtime/pica/replay tests/pica)
# shader_link.cpp: o.why (256) takes the 1200-byte cache path; host GCC at -O2 warns of the cut.
target_compile_options(app_t_shader_link PRIVATE -Wall -Wextra -Werror -Wno-format-truncation
                       -fno-exceptions -fno-rtti)
target_link_libraries(app_t_shader_link PRIVATE pica_list pthread)
set_target_properties(app_t_shader_link PROPERTIES OUTPUT_NAME t_shader_link
                      RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/app")
add_executable(app_t_linux_cli tests/app/t_linux_cli.cpp app/linux/cli.cpp app/linux/message.cpp)
target_include_directories(app_t_linux_cli PRIVATE app/linux app/jni)
target_compile_options(app_t_linux_cli PRIVATE -Wall -Wextra -Werror -fno-exceptions -fno-rtti)
set_target_properties(app_t_linux_cli PROPERTIES OUTPUT_NAME t_linux_cli
                      RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/app")
# okarina-import, the BananaOS launcher's helper (app/linux/import_cache.h), built for the host
# as build/app/okarina-import for tests/app/check-banana.sh; the device's is cross-built with
# okarina-linux (tools/linux/build.sh).
add_executable(app_okarina_import app/linux/import_main.cpp app/linux/import_cache.cpp
               romtool/src/romtool.cpp)
target_include_directories(app_okarina_import PRIVATE app/linux romtool/src)
target_compile_definitions(app_okarina_import PRIVATE ROMTOOL_NO_MAIN)
target_compile_options(app_okarina_import PRIVATE -Wall -Wextra -Werror -fno-exceptions -fno-rtti)
set_target_properties(app_okarina_import PROPERTIES OUTPUT_NAME okarina-import
                      RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/app")

# The app's run (app/jni/app.cpp with audio.cpp and input.cpp, round 105): compiled against the
# stand-ins in tests/app/fake/ (EGL, JNI, the native window, AAudio, liblog, the sensors and their
# looper; GLES is the host's header with stub definitions), as build/app/t_app; the guest it starts is build/app/fake_guest.
add_executable(app_fake_guest tests/app/fake_guest.cpp)
target_compile_options(app_fake_guest PRIVATE -Wall -Wextra -Werror -fno-exceptions -fno-rtti)
set_target_properties(app_fake_guest PROPERTIES OUTPUT_NAME fake_guest
                      RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/app")
add_executable(app_t_app tests/app/t_app.cpp tests/app/fake_audio.cpp tests/app/fake_platform.cpp
               tests/app/fake_sensor.cpp app/jni/app.cpp app/jni/app_android.cpp app/jni/audio.cpp
               app/jni/input.cpp app/jni/input_core.cpp
               app/jni/motion.cpp app/jni/motion_core.cpp app/jni/import.cpp
               romtool/src/romtool.cpp app/linux/text.cpp)
target_include_directories(app_t_app PRIVATE tests/app/fake tests/app app/jni runtime/pica
                           runtime/pica/replay romtool/src)
target_compile_definitions(app_t_app PRIVATE ROMTOOL_NO_MAIN)  # romtool's core, as the APK has it
target_compile_options(app_t_app PRIVATE -Wall -Wextra -Werror -fno-exceptions -fno-rtti)
target_link_libraries(app_t_app PRIVATE pthread)
target_link_options(app_t_app PRIVATE -Wl,--wrap=malloc,--wrap=realloc,--wrap=free)
set_target_properties(app_t_app PROPERTIES OUTPUT_NAME t_app
                      RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/app")
# ROADMAP item 158 (D59): the same, built as the release build is (app/build.sh --template sets
# OOT3D_PLAYER_MODE): the player's mode, as build/app/t_app_player.
add_executable(app_t_app_player tests/app/t_app.cpp tests/app/fake_audio.cpp
               tests/app/fake_platform.cpp tests/app/fake_sensor.cpp app/jni/app.cpp
               app/jni/app_android.cpp
               app/jni/audio.cpp app/jni/input.cpp app/jni/input_core.cpp app/jni/motion.cpp app/jni/motion_core.cpp
               app/jni/import.cpp romtool/src/romtool.cpp app/linux/text.cpp)
target_include_directories(app_t_app_player PRIVATE tests/app/fake tests/app app/jni runtime/pica
                           runtime/pica/replay romtool/src)
target_compile_definitions(app_t_app_player PRIVATE ROMTOOL_NO_MAIN OOT3D_PLAYER_MODE=1)
target_compile_options(app_t_app_player PRIVATE -Wall -Wextra -Werror -fno-exceptions -fno-rtti)
target_link_libraries(app_t_app_player PRIVATE pthread)
target_link_options(app_t_app_player PRIVATE -Wl,--wrap=malloc,--wrap=realloc,--wrap=free)
set_target_properties(app_t_app_player PROPERTIES OUTPUT_NAME t_app_player
                      RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/app")

# The guest process (runtime/guest + runtime/hle, 32-bit, built with the NDK by
# tools/build-guest.sh) is part of the build (round 106): a source of it newer than
# build/guest/guest rebuilds it, so a stale guest cannot survive `cmake --build`. Its
# dependencies are every file under the guest's source directories (globbed, so a new file is
# one at once) and the build script. Without the NDK there is no target; tools/preflight.sh
# names that as a skip.
set(GUEST_NDK "$ENV{ANDROID_NDK}")
if(NOT GUEST_NDK)
  set(GUEST_NDK "$ENV{HOME}/Tools/android-sdk/ndk/27.2.12479018")
endif()
set(GUEST_CXX "${GUEST_NDK}/toolchains/llvm/prebuilt/linux-x86_64/bin/armv7a-linux-androideabi34-clang++")
if(EXISTS "${GUEST_CXX}")
  file(GLOB_RECURSE GUEST_SOURCES CONFIGURE_DEPENDS
       runtime/guest/* runtime/hle/* runtime/shared/*)
  add_custom_command(
    OUTPUT "${CMAKE_BINARY_DIR}/guest/guest"
    COMMAND ${CMAKE_COMMAND} -E env "ANDROID_NDK=${GUEST_NDK}"
            sh "${CMAKE_SOURCE_DIR}/tools/build-guest.sh" "${CMAKE_BINARY_DIR}/guest"
    DEPENDS ${GUEST_SOURCES} "${CMAKE_SOURCE_DIR}/tools/build-guest.sh"
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    COMMENT "guest process (tools/build-guest.sh)"
    VERBATIM)
  add_custom_target(guest ALL DEPENDS "${CMAKE_BINARY_DIR}/guest/guest")
else()
  message(STATUS "guest process: no NDK compiler at ${GUEST_CXX}; build/guest/guest is not built")
endif()
