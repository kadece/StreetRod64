cmake_minimum_required(VERSION 3.20)
project(StreetRod64 C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

option(SR_BUILD_VIEWER "Build the SDL3 image viewer" ON)
option(SR_BUILD_PLATFORM "Build the SDL3 platform layer (srplat) and hwdemo" ON)
option(SR_WITH_OPL "AdLib emulation with Nuked-OPL3 (LGPL 2.1+)" ON)
option(SR_BUILD_TESTS "Build tests" ON)

# Warnings for our own targets only (not for SDL built from source).
function(sr_warnings)
  foreach(t ${ARGN})
    if(MSVC)
      target_compile_options(${t} PRIVATE /W4)
      target_compile_definitions(${t} PRIVATE _CRT_SECURE_NO_WARNINGS)
    else()
      target_compile_options(${t} PRIVATE -Wall -Wextra)
    endif()
  endforeach()
endfunction()

# Data formats: no dependencies, shared by the tools, the viewer and the game.
add_library(srdata STATIC
  src/data/exepack.c
  src/data/lib.c
  src/data/png.c
  src/data/file.c)
target_include_directories(srdata PUBLIC src)

add_executable(srtool tools/srtool.c)
target_link_libraries(srtool PRIVATE srdata)
sr_warnings(srdata srtool)

# Virtual PC hardware for the translated game code. Plain C, no SDL, so the
# device models can be tested headless.
add_library(srhw STATIC
  src/platform/hw.c
  src/platform/video.c
  src/platform/timer.c
  src/platform/keyboard.c
  src/platform/sound.c
  src/platform/pcm.c
  src/platform/joystick.c
  src/platform/mouse.c
  src/platform/files.c
  src/platform/int86.c
  src/platform/settings.c)
target_include_directories(srhw PUBLIC src/platform)
if(NOT MSVC)
  target_link_libraries(srhw PUBLIC m)
endif()
sr_warnings(srhw)
if(SR_WITH_OPL)
  add_library(nukedopl3 STATIC third_party/nuked-opl3/opl3.c)
  if(MSVC)
    target_compile_options(nukedopl3 PRIVATE /W0)
  else()
    target_compile_options(nukedopl3 PRIVATE -w)
  endif()
  target_link_libraries(srhw PRIVATE nukedopl3)
  if(MSVC)
    target_compile_definitions(nukedopl3 PRIVATE _CRT_SECURE_NO_WARNINGS)
  endif()
  target_compile_definitions(srhw PRIVATE SR_WITH_OPL)
endif()

if(SR_BUILD_VIEWER OR SR_BUILD_PLATFORM)
  find_package(SDL3 CONFIG QUIET)
  if(SDL3_FOUND)
    set(SR_SDL_TARGET SDL3::SDL3)
  else()
    message(STATUS "SDL3 not found, fetching it (static build)")
    include(FetchContent)
    set(SDL_SHARED OFF CACHE BOOL "" FORCE)
    set(SDL_STATIC ON CACHE BOOL "" FORCE)
    set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(SDL3
      GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
      GIT_TAG release-3.2.0
      GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(SDL3)
    set(SR_SDL_TARGET SDL3::SDL3-static)
  endif()
endif()

if(SR_BUILD_VIEWER)
  add_executable(srviewer src/viewer/main.c)
  target_link_libraries(srviewer PRIVATE srdata ${SR_SDL_TARGET})
  sr_warnings(srviewer)
endif()

if(SR_BUILD_PLATFORM)
  # The game links srplat and defines game_main(); srplat owns main().
  # An OBJECT library, so main()/WinMain always end up in the executable
  # (from a static archive nothing would pull them in).
  add_library(srplat OBJECT src/platform/frontend_sdl.c)
  target_link_libraries(srplat PUBLIC srhw ${SR_SDL_TARGET})
  add_executable(hwdemo WIN32 tools/hwdemo.c)
  target_link_libraries(hwdemo PRIVATE srplat)
  sr_warnings(srplat hwdemo)
endif()

if(SR_BUILD_TESTS)
  enable_testing()
  add_executable(test_data tests/test_data.c)
  target_link_libraries(test_data PRIVATE srdata)
  add_test(NAME data COMMAND test_data)
  add_executable(test_hw tests/test_hw.c)
  target_link_libraries(test_hw PRIVATE srhw srdata)
  sr_warnings(test_data test_hw)
  add_test(NAME hw COMMAND test_hw ${CMAKE_CURRENT_BINARY_DIR}/test_hw_out)
  # Tests against real game files run only when SR_GAME_DIR points at them.
  if(DEFINED ENV{SR_GAME_DIR})
    add_test(NAME game_files COMMAND test_data $ENV{SR_GAME_DIR})
  endif()
endif()
