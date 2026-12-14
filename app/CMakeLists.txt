cmake_minimum_required(VERSION 3.21)

project(rooted LANGUAGES CXX)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  option(ROOTED_LINUX_PILOT "Build the experimental Linux CEF browser and offline views" OFF)
  if(NOT ROOTED_LINUX_PILOT)
    message(FATAL_ERROR
      "The Linux build does not yet have Windows feature parity. "
      "For the experimental Linux browser, use -DROOTED_LINUX_PILOT=ON "
      "and follow docs/linux-pilot.md.")
  endif()
  enable_language(C)
  enable_testing()
  add_subdirectory(platform/linux)
  return()
endif()
if(NOT WIN32)
  message(FATAL_ERROR "ROOTED requires Windows x64 and the matching CEF Windows distribution")
endif()
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Every native build checks dispatch coverage and regenerates matching resources.
find_package(Python3 COMPONENTS Interpreter REQUIRED)
add_custom_target(rooted_resources
  COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/ui-source/build.py" "${CMAKE_CURRENT_SOURCE_DIR}"
  WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
  COMMENT "Check API contract, generate current help and UI resources"
  VERBATIM)

# Custom logo (resource 1): committed as base64 text by tools/make_icons.py,
# decoded here with the Python stdlib into app/rooted-logo.ico (gitignored).
# rooted.ico stays the untinted master (resource 2) the runtime tints.
execute_process(
  COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/../tools/make_icons.py"
          --decode "${CMAKE_CURRENT_SOURCE_DIR}/rooted-logo.ico"
  RESULT_VARIABLE ROOTED_LOGO_RESULT)
if(NOT ROOTED_LOGO_RESULT EQUAL 0)
  message(FATAL_ERROR "tools/make_icons.py --decode failed")
endif()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
  "${CMAKE_CURRENT_SOURCE_DIR}/icons/rooted-logo.ico.b64")

# Binary CEF distribution downloaded from cef-builds.spotifycdn.com (no sources).
set(CEF_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../cef_engine/cef_binary_144.0.34+g8fc21c8+chromium-144.0.7559.261_windows64_minimal" CACHE PATH "Path to CEF 144 Windows x64 SDK")

list(APPEND CMAKE_MODULE_PATH "${CEF_ROOT}/cmake")
find_package(CEF REQUIRED)

# Compiles include/libcef_dll -> static libcef_dll_wrapper target.
add_subdirectory(${CEF_ROOT} libcef_dll_wrapper)

# Logical target wrapping libcef.lib import library (debug/release aware).
ADD_LOGICAL_TARGET("libcef_lib" "${CEF_LIB_DEBUG}" "${CEF_LIB_RELEASE}")

add_executable(rooted WIN32
  src/rooted_main.cc
  src/app_bound.cc
  src/app_bound.h
  src/rooted_app.cc
  src/rooted_app.h
  src/scheme.cc
  src/scheme.h
  src/shell.cc
  src/shell.h
  src/jumplist.cc
  src/mcp.cc
  src/jumplist.h
  src/storage.cc
  src/storage.h
  src/hotkeys.cc
  src/hotkeys.h
  src/import_wizard.cc
  src/import_wizard.h
  src/external_protocol.cc
  src/external_protocol.h
  src/device_auth.cc
  src/device_auth.h
  src/omnibox.cc
  src/omnibox.h
  src/omnibox_policy.h
  src/password_popup.cc
  src/password_popup.h
  src/password_manager.cc
  src/password_manager.h
  src/password_url_policy.h
  src/design.cc
  src/design.h
  src/panels.cc
  src/session_osr.cc
  src/osr_motion.cc
  src/osr_shader.cc
  src/osr_surface.cc
  src/osr_popup.cc
  src/osr_ai.cc
  src/osr_crt.cc
  src/session_osr.h
  src/shields.cc
  src/shields.h
  src/filter/filter_engine.cc
  src/filter/filter_engine.h
  src/filter/filter_lists.h
  src/filter/shields_state.cc
  src/filter/shields_state.h
  src/ai.cc
  src/ai_network.cc
  src/ai_network.h
  src/automation.cc
  src/automation.h
  src/automation_catalog.generated.h
  src/modules.cc
  src/module_api_v2.cc
  src/module_ext.cc
  src/modules.h
  src/context_menu.cc
  src/process_lifecycle.cc
  src/chat_store.cc
  src/voice_input.cc
  src/voice_input.h
  src/ai_usage.cc
  src/memory_store.cc
  src/appearance.cc
  src/desktop_services.cc
  src/telegram_media.cc
  src/telegram_media.h
  src/telegram_media_protocol.h
  src/ai_panel_geometry.h
  src/devtools.cc
  src/tab_drag.cc
  src/audio_visualizer.cc
  src/audio_visualizer.h
  src/installer_integration.cc
  src/installer_integration.h
  src/version.h
  src/ai.h
  src/dom_tools.generated.h
  rooted.rc)

SET_EXECUTABLE_TARGET_PROPERTIES("rooted")
# Sources are UTF-8 without BOM; MSVC would otherwise decode them as ACP and
# Cyrillic string literals turn into mojibake.
target_compile_options("rooted" PRIVATE "/utf-8")
target_compile_definitions("rooted" PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
# C++/WinRT (Windows Hello in device_auth.cc) uses <experimental/coroutine> under
# C++17; MSVC 14.51+ (VS 2026, current windows-latest) turns that deprecation into
# a hard error (STL1011). Opt in explicitly until the project moves to C++20.
target_compile_definitions("rooted" PRIVATE _SILENCE_EXPERIMENTAL_COROUTINE_DEPRECATION_WARNINGS)
# "${CEF_ROOT}" resolves include/cef_*.h; "src" lets src/filter/*.cc include
# their own headers as "filter/filter_engine.h" from any directory.
target_include_directories("rooted" PRIVATE "${CEF_ROOT}" "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries("rooted" PRIVATE libcef_lib libcef_dll_wrapper ${CEF_STANDARD_LIBS} winhttp crypt32 shell32 shlwapi ole32 advapi32 dwmapi propsys ws2_32 bcrypt credui windowsapp)

# Wide-char entry point for the WIN32 subsystem (wWinMain below).
# The resource compiler embeds the complete application manifest (resource 1/24).
# Do not let the linker replace it with a default manifest lacking supportedOS.
target_link_options("rooted" PRIVATE "/ENTRY:wWinMainCRTStartup" "/MANIFEST:NO")
set_property(SOURCE rooted.rc APPEND PROPERTY OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/rooted.manifest" "${CMAKE_CURRENT_SOURCE_DIR}/src/version.h" "${CMAKE_CURRENT_SOURCE_DIR}/rooted.ico" "${CMAKE_CURRENT_SOURCE_DIR}/rooted-logo.ico")

set(CEF_TARGET_OUT_DIR "${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>")
set_target_properties("rooted" PROPERTIES
  RUNTIME_OUTPUT_DIRECTORY "${CEF_TARGET_OUT_DIR}")

# libcef.dll, icudtl.dat, *.pak, locales/ etc. must sit next to rooted.exe.
COPY_FILES("rooted" "${CEF_BINARY_FILES}" "${CEF_BINARY_DIR}" "${CEF_TARGET_OUT_DIR}")
COPY_FILES("rooted" "${CEF_RESOURCE_FILES}" "${CEF_RESOURCE_DIR}" "${CEF_TARGET_OUT_DIR}")

# The HTML chrome served by rooted://app/*.
add_custom_command(TARGET rooted POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_directory
          "${CMAKE_CURRENT_SOURCE_DIR}/ui" "$<TARGET_FILE_DIR:rooted>/ui")
# §17: ROOTED's own MCP wrappers (ZCode bridge), started by mcp.cc as
# node "{exeDir}\mcp\<name>.mjs".
add_custom_command(TARGET rooted POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_directory
          "${CMAKE_CURRENT_SOURCE_DIR}/mcp" "$<TARGET_FILE_DIR:rooted>/mcp")

# Untrusted module JavaScript never enters rooted.exe. This small native host
# uses Windows ActiveScript behind a CommonJS-compatible bootstrap and is
# supervised/killed by the browser process.
add_executable(rooted_module_host WIN32
  src/module_host_main.cc)
target_compile_features(rooted_module_host PRIVATE cxx_std_17)
target_compile_options(rooted_module_host PRIVATE "/utf-8")
target_compile_definitions(rooted_module_host PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
target_link_libraries(rooted_module_host PRIVATE ws2_32 crypt32 bcrypt ole32 oleaut32 uuid shell32)
target_link_options(rooted_module_host PRIVATE "/ENTRY:wWinMainCRTStartup")
set_target_properties(rooted_module_host PROPERTIES
  RUNTIME_OUTPUT_DIRECTORY "${CEF_TARGET_OUT_DIR}")
add_dependencies(rooted rooted_module_host rooted_resources)
add_dependencies(rooted_module_host rooted_resources)


# H.264 / AAC compatibility (docs/MEDIA-CODECS-PLAN.md §9). Separate process:
# parses MP4 from any site, decodes with Windows Media Foundation, re-encodes
# to VP9 / Opus (libvpx, libopus: BSD, from vcpkg x64-windows-static). Does
# not link libcef. Without vcpkg the target is skipped and rooted.exe builds
# exactly as before.
option(ROOTED_CODECS "Build rooted_codec_host (H.264/AAC compatibility)" ON)
if(ROOTED_CODECS)
  find_package(unofficial-libvpx CONFIG QUIET)
  find_package(Opus CONFIG QUIET)
  if(TARGET unofficial::libvpx::libvpx AND TARGET Opus::opus)
    add_executable(rooted_codec_host
      src/codec/codec_host_main.cc
      src/codec/codec_host_ipc.cc
      src/codec/codec_host_ipc.h
      src/codec/fmp4.cc
      src/codec/fmp4.h
      src/codec/media_types.h
      src/codec/mf_decoder.cc
      src/codec/mp4_file.cc
      src/codec/mp4_file.h
      src/codec/nal.cc
      src/codec/nal.h
      src/codec/opus_encoder.cc
      src/codec/opus_encoder.h
      src/codec/platform.h
      src/codec/pipe_io_win.h
      src/codec/resampler.cc
      src/codec/resampler.h
      src/codec/selftest.cc
      src/codec/selftest.h
      src/codec/selftest_clip.inc
      src/codec/session.cc
      src/codec/session.h
      src/codec/vpx_encoder.cc
      src/codec/webm_muxer.cc
      src/codec/webm_muxer.h)
    target_compile_features(rooted_codec_host PRIVATE cxx_std_17)
    target_compile_options(rooted_codec_host PRIVATE "/utf-8")
    target_compile_definitions(rooted_codec_host PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_include_directories(rooted_codec_host PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    # Static CRT to match the x64-windows-static vcpkg triplet.
    set_property(TARGET rooted_codec_host PROPERTY
      MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    target_link_libraries(rooted_codec_host PRIVATE
      unofficial::libvpx::libvpx Opus::opus
      mfplat mfuuid mf wmcodecdspuuid ole32 advapi32 d3d11 dxgi)
    set_target_properties(rooted_codec_host PROPERTIES
      RUNTIME_OUTPUT_DIRECTORY "${CEF_TARGET_OUT_DIR}")
    add_dependencies(rooted rooted_codec_host)
    target_compile_definitions("rooted" PRIVATE ROOTED_HAS_CODEC_HOST=1)
    # Browser side (process launch, pipe, limits) and renderer side (MSE shim).
    target_sources(rooted PRIVATE
      src/codec_bridge.cc
      src/codec_bridge.h
      src/codec_messages.h
      src/codec_renderer.cc
      src/codec_renderer.h
      src/codec_shim.generated.h)
    target_link_libraries(rooted PRIVATE advapi32)
    message(STATUS "ROOTED: rooted_codec_host enabled (libvpx + opus found)")
  else()
    message(WARNING "ROOTED: libvpx/opus not found (configure with the vcpkg toolchain, "
                    "see docs/MEDIA-CODECS-PLAN.md §9 step 1) - rooted_codec_host is skipped")
  endif()
endif()

# Voice input for the AI panel (docs/AI-CHAT-STYLES-PLAN.md §5.13): a separate
# rooted_stt.exe with whisper.cpp, CPU only. Skipped (with a warning) when the
# whisper.cpp sources cannot be downloaded; rooted.exe does not depend on it.
option(ROOTED_STT "Build rooted_stt (local speech recognition, whisper.cpp)" ON)
if(ROOTED_STT)
  add_subdirectory(stt)
  if(TARGET rooted_stt)
    add_dependencies(rooted rooted_stt)
  endif()
endif()
