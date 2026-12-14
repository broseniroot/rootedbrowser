# rooted_stt.exe — local speech recognition for the AI panel voice input
# (docs/AI-CHAT-STYLES-PLAN.md §5.13). whisper.cpp (MIT) is downloaded as a
# release tarball at configure time and built for the CPU only. Any failure
# here (no network, unknown tag) skips the helper with a warning: rooted.exe
# builds as before and the settings page says voice input is unavailable.
#
# Variables set in this directory (static CRT, policy defaults) do not leak
# into the parent project.

set(ROOTED_WHISPER_TAGS "v1.7.6;v1.7.5;v1.7.4" CACHE STRING "whisper.cpp release tags to try, in order")
set(_deps "${CMAKE_BINARY_DIR}/_deps")
file(MAKE_DIRECTORY "${_deps}")
set(_whisper_src "")
foreach(_tag IN LISTS ROOTED_WHISPER_TAGS)
  string(REGEX REPLACE "^v" "" _ver "${_tag}")
  set(_dir "${_deps}/whisper.cpp-${_ver}")
  if(EXISTS "${_dir}/include/whisper.h")
    set(_whisper_src "${_dir}")
    break()
  endif()
  set(_archive "${_deps}/whisper.cpp-${_tag}.tar.gz")
  if(NOT EXISTS "${_archive}")
    file(DOWNLOAD "https://github.com/ggml-org/whisper.cpp/archive/refs/tags/${_tag}.tar.gz" "${_archive}.tmp"
         STATUS _status TIMEOUT 300 TLS_VERIFY ON)
    list(GET _status 0 _code)
    if(NOT _code EQUAL 0)
      file(REMOVE "${_archive}.tmp")
      message(STATUS "ROOTED: whisper.cpp ${_tag} download failed: ${_status}")
      continue()
    endif()
    file(RENAME "${_archive}.tmp" "${_archive}")
  endif()
  file(ARCHIVE_EXTRACT INPUT "${_archive}" DESTINATION "${_deps}")
  if(EXISTS "${_dir}/include/whisper.h")
    set(_whisper_src "${_dir}")
    break()
  endif()
  message(STATUS "ROOTED: whisper.cpp ${_tag} archive has an unexpected layout")
endforeach()

if(NOT _whisper_src)
  message(WARNING "ROOTED: whisper.cpp not available - rooted_stt (voice input) is skipped")
  return()
endif()

# Static CRT like the codec host: no VC++ redistributable on user machines.
set(CMAKE_POLICY_DEFAULT_CMP0091 NEW)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set(BUILD_SHARED_LIBS OFF)
set(WHISPER_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(WHISPER_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(WHISPER_BUILD_SERVER OFF CACHE BOOL "" FORCE)
set(WHISPER_SDL2 OFF CACHE BOOL "" FORCE)
set(WHISPER_CURL OFF CACHE BOOL "" FORCE)
set(WHISPER_FFMPEG OFF CACHE BOOL "" FORCE)
# Portable x64 build: AVX2/FMA/F16C (every desktop CPU since ~2013), no
# machine-specific flags of the CI runner, no OpenMP DLL dependency.
set(GGML_NATIVE OFF CACHE BOOL "" FORCE)
set(GGML_AVX ON CACHE BOOL "" FORCE)
set(GGML_AVX2 ON CACHE BOOL "" FORCE)
set(GGML_FMA ON CACHE BOOL "" FORCE)
set(GGML_F16C ON CACHE BOOL "" FORCE)
set(GGML_OPENMP OFF CACHE BOOL "" FORCE)
set(GGML_CCACHE OFF CACHE BOOL "" FORCE)
set(GGML_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(GGML_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
add_subdirectory("${_whisper_src}" "${CMAKE_CURRENT_BINARY_DIR}/whisper" EXCLUDE_FROM_ALL)

if(NOT TARGET whisper)
  message(WARNING "ROOTED: whisper.cpp did not define the whisper target - rooted_stt is skipped")
  return()
endif()

add_executable(rooted_stt stt_main.cc)
target_compile_features(rooted_stt PRIVATE cxx_std_17)
target_compile_options(rooted_stt PRIVATE "/utf-8")
target_compile_definitions(rooted_stt PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
set_property(TARGET rooted_stt PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
target_link_libraries(rooted_stt PRIVATE whisper)
set_target_properties(rooted_stt PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CEF_TARGET_OUT_DIR}")
message(STATUS "ROOTED: rooted_stt enabled (whisper.cpp from ${_whisper_src})")
