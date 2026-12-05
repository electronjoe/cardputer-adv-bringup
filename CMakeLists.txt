# Host build: the app + simulated HAL + tests, compiled for this computer.
# The device firmware is a separate ESP-IDF project in firmware/.
#
#   cmake -S . -B build/host -G Ninja && cmake --build build/host && ctest --test-dir build/host
#
# (Or just `make check-fast`.)
cmake_minimum_required(VERSION 3.20)
project(cardputer_host CXX C)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Debug)
endif()

# Sanitizers. ASan from Nix's LLVM deadlocks at process start on macOS 26
# (its init re-enters malloc via dyld), so macOS gets UBSan only and Linux CI
# runs ASan + UBSan. Override with -DSANITIZE=<list> or -DSANITIZE= to disable.
if(APPLE)
  set(SANITIZE "undefined" CACHE STRING "Comma-separated -fsanitize= list (empty = off)")
else()
  set(SANITIZE "address,undefined" CACHE STRING "Comma-separated -fsanitize= list (empty = off)")
endif()
if(SANITIZE)
  add_compile_options(-fsanitize=${SANITIZE} -fno-sanitize-recover=all -fno-omit-frame-pointer)
  add_link_options(-fsanitize=${SANITIZE})
endif()

# --- M5GFX (third_party/M5GFX, pinned submodule) ---------------------------
# On desktop, M5GFX needs a platform backend to compile. We only draw into
# in-memory canvases (M5Canvas), so no window or device is ever opened:
#  - Linux: the framebuffer backend (system headers only, no SDL).
#  - macOS: the SDL backend. (Nix's SDL2 is sdl2-compat, which loads SDL3 at
#    process start; that fails on Linux CI, hence the split.)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  set(M5GFX_PLATFORM_DEFINE LGFX_LINUX_FB)
  set(M5GFX_PLATFORM_LIBS pthread)
else()
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(SDL2 REQUIRED IMPORTED_TARGET sdl2)
  set(M5GFX_PLATFORM_DEFINE LGFX_SDL)
  set(M5GFX_PLATFORM_LIBS PkgConfig::SDL2)
endif()

file(GLOB_RECURSE M5GFX_SOURCES CONFIGURE_DEPENDS
     ${CMAKE_SOURCE_DIR}/third_party/M5GFX/src/*.cpp
     ${CMAKE_SOURCE_DIR}/third_party/M5GFX/src/*.c)
# M5GFX.cpp is the physical-display class (board detection, panel setup). The
# host only uses in-memory canvases, and that file assumes SDL on every desktop.
list(FILTER M5GFX_SOURCES EXCLUDE REGEX "/src/M5GFX\\.cpp$")
add_library(m5gfx STATIC ${M5GFX_SOURCES})
target_include_directories(m5gfx SYSTEM PUBLIC ${CMAKE_SOURCE_DIR}/third_party/M5GFX/src)
target_compile_definitions(m5gfx PUBLIC ${M5GFX_PLATFORM_DEFINE})
# Third-party: no warnings, no sanitizers (it does intentional misaligned 16-bit
# stores, fine on the ESP32 and Apple silicon but UB to UBSan).
target_compile_options(m5gfx PRIVATE -w -fno-sanitize=all)
target_link_libraries(m5gfx PUBLIC ${M5GFX_PLATFORM_LIBS})

# --- Our code ----------------------------------------------------------------
set(WARNINGS -Wall -Wextra -Werror)

# Portable app logic. Same sources are compiled into the firmware.
add_library(app STATIC src/app/app.cpp src/app/keymap.cpp)
target_include_directories(app PUBLIC src)
target_link_libraries(app PUBLIC m5gfx)
target_compile_options(app PRIVATE ${WARNINGS})

# Host-side HAL, PNG and scenario runner.
add_library(sim STATIC src/sim/png.cpp src/sim/scenario.cpp)
target_include_directories(sim PUBLIC src)
target_link_libraries(sim PUBLIC app)
target_compile_options(sim PRIVATE ${WARNINGS})

add_executable(cardputer-sim src/sim/main.cpp)
target_link_libraries(cardputer-sim PRIVATE sim)
target_compile_options(cardputer-sim PRIVATE ${WARNINGS})

# --- Tests -------------------------------------------------------------------
enable_testing()

file(GLOB UNIT_TESTS CONFIGURE_DEPENDS test/unit/test_*.cpp)
foreach(src ${UNIT_TESTS})
  get_filename_component(name ${src} NAME_WE)
  add_executable(${name} ${src} test/unit/check_main.cpp)
  target_link_libraries(${name} PRIVATE sim)
  target_compile_options(${name} PRIVATE ${WARNINGS})
  add_test(NAME unit.${name} COMMAND ${name})
endforeach()

# Each test/e2e/*.scenario renders snapshots compared against test/e2e/goldens/.
file(GLOB SCENARIOS CONFIGURE_DEPENDS test/e2e/*.scenario)
set(E2E_OUT ${CMAKE_BINARY_DIR}/e2e)
file(MAKE_DIRECTORY ${E2E_OUT})
foreach(scenario ${SCENARIOS})
  get_filename_component(name ${scenario} NAME_WE)
  add_test(NAME e2e.${name}
           COMMAND cardputer-sim ${scenario} --out ${E2E_OUT}
                   --golden ${CMAKE_SOURCE_DIR}/test/e2e/goldens --scale 4)
endforeach()

# Everything here runs in milliseconds; a hang should fail fast, not stall CI.
get_property(ALL_TESTS DIRECTORY PROPERTY TESTS)
set_tests_properties(${ALL_TESTS} PROPERTIES TIMEOUT 20)
