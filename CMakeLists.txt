cmake_minimum_required(VERSION 3.20)
project(StreetRod64 C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

option(SR_BUILD_VIEWER "Build the SDL3 image viewer" ON)
option(SR_BUILD_TESTS "Build tests" ON)

if(MSVC)
  add_compile_options(/W4 /D_CRT_SECURE_NO_WARNINGS)
else()
  add_compile_options(-Wall -Wextra)
endif()

# Data formats: no dependencies, shared by the tools, the viewer and the game.
add_library(srdata STATIC
  src/data/adlib.c
  src/data/exepack.c
  src/data/lib.c
  src/data/png.c
  src/data/file.c)
target_include_directories(srdata PUBLIC src)

add_executable(srtool tools/srtool.c)
target_link_libraries(srtool PRIVATE srdata)

if(SR_BUILD_VIEWER)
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
  add_executable(srviewer src/viewer/main.c)
  target_link_libraries(srviewer PRIVATE srdata ${SR_SDL_TARGET})
endif()

if(SR_BUILD_TESTS)
  enable_testing()
  add_executable(test_data tests/test_data.c)
  target_link_libraries(test_data PRIVATE srdata)
  add_test(NAME data COMMAND test_data)
  # Tests against real game files run only when SR_GAME_DIR points at them.
  if(DEFINED ENV{SR_GAME_DIR})
    add_test(NAME game_files COMMAND test_data $ENV{SR_GAME_DIR})
  endif()
endif()
