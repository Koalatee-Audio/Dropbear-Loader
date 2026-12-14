# Header-only unit/integration coverage: this target includes the DSP, state
# and preset headers directly and does not link the plugin adapter.
add_executable(dropbear_loader_tests
  test_main.cpp
  test_dsp.cpp
  test_presets.cpp
  test_state.cpp
  test_library.cpp
  "${CMAKE_CURRENT_SOURCE_DIR}/../src/DropbearLoader/EffectChain.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/../src/DropbearLoader/Sha256.cpp"
  "${IPLUG2_DIR}/IPlug/IPlugPaths.cpp"
  "${IPLUG2_DIR}/IPlug/IPlugParameter.cpp"
)

target_include_directories(dropbear_loader_tests PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}/../src/DropbearLoader"
  "${IPLUG2_DIR}/IPlug"
  "${IPLUG2_DIR}/IPlug/Extras"
  "${IPLUG2_DIR}/WDL"
  "${CMAKE_CURRENT_SOURCE_DIR}/../external/NeuralAmpModelerCore/Dependencies/nlohmann"
)

target_compile_definitions(dropbear_loader_tests PRIVATE
  IPLUG_DSP=1
  NOMINMAX
  _CRT_SECURE_NO_WARNINGS
)

# C++20 supplies <filesystem> for the temporary-root preset tests.
set_target_properties(dropbear_loader_tests PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON)
target_compile_features(dropbear_loader_tests PRIVATE cxx_std_20)

if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_CXX_COMPILER_VERSION VERSION_LESS 9)
  target_link_libraries(dropbear_loader_tests PRIVATE stdc++fs)
endif()

if(MSVC)
  # IPlugParameter.h uses Clang-style #pragma mark, which MSVC reports as C4068.
  target_compile_options(dropbear_loader_tests PRIVATE /bigobj /wd4068)

  if(DROPBEAR_ASAN)
    # MSVC ASan links against a toolchain runtime DLL; copy it next to the test
    # binary so it runs outside a developer prompt (CI included).
    get_filename_component(_msvc_bin_dir "${CMAKE_CXX_COMPILER}" DIRECTORY)
    foreach(_asan_dll clang_rt.asan_dynamic-x86_64.dll clang_rt.asan_dbg_dynamic-x86_64.dll)
      add_custom_command(TARGET dropbear_loader_tests POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
          "${_msvc_bin_dir}/${_asan_dll}"
          "$<TARGET_FILE_DIR:dropbear_loader_tests>"
        VERBATIM)
    endforeach()
  endif()
endif()

if(WIN32)
  # IPlugPaths.cpp uses PathFileExistsW() from Shlwapi on Windows.
  target_link_libraries(dropbear_loader_tests PRIVATE Shlwapi)
endif()

add_test(NAME dropbear_loader_tests COMMAND dropbear_loader_tests)
