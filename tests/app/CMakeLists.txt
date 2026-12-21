# core603_demo: the smallest game on the core (no set, no ROM; the window
# opens on the ROMs screen), so core603's CI builds the window and the
# headless tool for Windows (MinGW-w64) and Android (the NDK, the APK
# template android/) the way a game does. Built from this folder by
# ../../tools/build_windows.sh and ../../tools/build_android.sh (core603.conf).
cmake_minimum_required(VERSION 3.20)
project(core603_demo CXX C)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
add_compile_options(-ffp-contract=off)
if(WIN32)
  add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN _USE_MATH_DEFINES)
  add_link_options(-static)
endif()
option(D2_FETCH_SDL "Fetch and build SDL3 (static) instead of the system's" OFF)
option(D2_HEADLESS_ONLY "Build only the headless tool, without SDL" OFF)
set(CORE603_TESTS OFF CACHE BOOL "" FORCE)   # the core's tests are built by its own CI job

add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../.. core603)

add_executable(core603_demo_headless headless_main.cpp ${CORE603_WIN_RC})
target_link_libraries(core603_demo_headless core603_headless core603_ui)

if(D2_HEADLESS_ONLY)
  return()
endif()
if(ANDROID)
  # SDL's Java activity loads libmain.so and calls SDL_main (SDL_main.h renames main)
  add_library(core603_demo SHARED main.cpp)
  set_target_properties(core603_demo PROPERTIES OUTPUT_NAME main)
  add_dependencies(core603_demo hook_impl main_hook)   # libadrenotools' hooks, put in the APK beside it
else()
  add_executable(core603_demo main.cpp ${CORE603_WIN_RC})
endif()
if(WIN32)
  set_target_properties(core603_demo PROPERTIES WIN32_EXECUTABLE ON)
endif()
target_link_libraries(core603_demo core603_app)
target_compile_options(core603_demo PRIVATE -Wall -Wextra -Wno-missing-field-initializers -Wno-unused-parameter)
if(D2_FETCH_SDL AND NOT ANDROID)
  target_link_options(core603_demo PRIVATE -static-libstdc++ -static-libgcc)
endif()
