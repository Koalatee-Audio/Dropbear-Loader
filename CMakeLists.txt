cmake_minimum_required(VERSION 3.21)

project(DropbearLoader VERSION 0.6.4 LANGUAGES C CXX)

enable_testing()

# Optional AddressSanitizer build used by the CI sanitizer job (architecture
# review item 1.3). Off by default so normal builds are unaffected.
option(DROPBEAR_ASAN "Build with AddressSanitizer" OFF)
if(DROPBEAR_ASAN AND MSVC)
  add_compile_options(/fsanitize=address /Zi)
  add_link_options(/INCREMENTAL:NO)
endif()

# ---------------------------------------------------------------------------
# iPlug2
# ---------------------------------------------------------------------------
if(NOT DEFINED IPLUG2_DIR)
  set(IPLUG2_DIR "${CMAKE_CURRENT_SOURCE_DIR}/external/iPlug2" CACHE PATH "iPlug2 root directory")
endif()

# NAM core requires C++20, so tell iPlug2 to use it as well.
set(IPLUG2_CXX_STANDARD 20 CACHE STRING "C++ standard for iPlug2" FORCE)

# Keep built bundles in build/out; iPlug2 otherwise copies them into the
# system VST3/CLAP directories as a post-build step.
set(IPLUG_DEPLOY_PLUGINS OFF CACHE BOOL "Deploy built plugins to system directories" FORCE)

include(${IPLUG2_DIR}/iPlug2.cmake)
find_package(iPlug2 REQUIRED)

add_subdirectory(src/DropbearLoader)
add_subdirectory(tests)
