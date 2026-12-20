if(NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|amd64|AMD64)$" OR
   NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
  message(FATAL_ERROR "The Linux pilot supports x86_64 only")
endif()
if(NOT CMAKE_BUILD_TYPE STREQUAL "Release" OR CMAKE_CONFIGURATION_TYPES)
  message(FATAL_ERROR "Use a single-config generator and -DCMAKE_BUILD_TYPE=Release")
endif()
set(CEF_ROOT "" CACHE PATH "Unpacked CEF Linux x86_64 minimal SDK")
set(required_cef "144.0.34+g8fc21c8+chromium-144.0.7559.261")
if(NOT EXISTS "${CEF_ROOT}/include/cef_version.h" OR
   NOT EXISTS "${CEF_ROOT}/Release/libcef.so")
  message(FATAL_ERROR "Set -DCEF_ROOT to CEF Linux x64 ${required_cef}; see docs/linux-pilot.md")
endif()
file(STRINGS "${CEF_ROOT}/include/cef_version.h" version_line REGEX "^#define CEF_VERSION ")
if(NOT version_line STREQUAL "#define CEF_VERSION \"${required_cef}\"")
  message(FATAL_ERROR "Expected the pinned CEF Linux x64 SDK ${required_cef}")
endif()
find_package(Python3 COMPONENTS Interpreter REQUIRED)
find_library(ROOTED_X11 NAMES X11 libX11.so.6 REQUIRED)
list(APPEND CMAKE_MODULE_PATH "${CEF_ROOT}/cmake")
find_package(CEF REQUIRED)
if(NOT USE_SANDBOX)
  message(FATAL_ERROR "This pilot requires the CEF sandbox")
endif()
# Resolve libcef relative to the installed binary, not the working directory.
list(REMOVE_ITEM CEF_LINKER_FLAGS "-Wl,-rpath,.")
# CEF's generated C++ wrappers embed __FILE__ in diagnostic strings. Map the
# build roots before adding the wrapper so local paths do not ship in the ELF
# or change the package identity when rebuilding in another directory.
include(CheckCXXCompilerFlag)
check_cxx_compiler_flag("-ffile-prefix-map=/old=/new" ROOTED_HAS_PREFIX_MAP)
if(NOT ROOTED_HAS_PREFIX_MAP)
  message(FATAL_ERROR "A compiler supporting -ffile-prefix-map is required on Linux")
endif()
add_compile_options("-ffile-prefix-map=${PROJECT_SOURCE_DIR}=app"
                    "-ffile-prefix-map=${PROJECT_BINARY_DIR}=build"
                    "-ffile-prefix-map=${CEF_ROOT}=cef")
add_subdirectory("${CEF_LIBCEF_DLL_WRAPPER_PATH}" libcef_dll_wrapper)
ADD_LOGICAL_TARGET("libcef_lib" "${CEF_LIB_DEBUG}" "${CEF_LIB_RELEASE}")

add_library(rooted_linux_shields STATIC browse_shields.cc
  ../../src/filter/filter_engine.cc ../../src/filter/shields_state.cc)
target_compile_features(rooted_linux_shields PUBLIC cxx_std_17)
target_include_directories(rooted_linux_shields PUBLIC "${PROJECT_SOURCE_DIR}/src")

add_executable(rooted-linux-pilot main.cc pilot_route.cc setup_session.cc window_layout.cc
  browse_window.cc browse_policy.cc browse_find.cc profile_store.cc browse_context_menu.cc
  chat_approval.cc chat_transport.cc chat_exchange.cc
  browse_downloads.cc download_path.cc bookmark_html.cc
  tab_page.cc tab_window.cc tab_model/tab_model.cc tab_model/tab_protocol.cc)
SET_EXECUTABLE_TARGET_PROPERTIES(rooted-linux-pilot)
set_target_properties(rooted-linux-pilot PROPERTIES
  BUILD_WITH_INSTALL_RPATH TRUE INSTALL_RPATH "$ORIGIN")
target_link_libraries(rooted-linux-pilot PRIVATE rooted_linux_shields libcef_dll_wrapper libcef_lib "${ROOTED_X11}")

# Rebuild from common sources without using the committed Windows UI snapshot.
set(ui_build "${CMAKE_CURRENT_BINARY_DIR}/generated")
set(shared_ui newtab.html greeting.js welcome.html inter-rooted.woff2 index.html
  app.css app.js common.js ai.css data.html omnibox-core.js omnibox.js omnibox.css
  omnibox-popup.js omnibox-popup.html omnibox-worker.js
  downloads-popup.html downloads.html downloads.js menu.html shields.html)
set(linux_ui local-tabs.css local-tabs.js local-page.js browse.js browse.css
  chat_fixture.js chat_fixture.css)
set(staged_ui ${shared_ui} ${linux_ui})
list(TRANSFORM staged_ui PREPEND "${CMAKE_CURRENT_BINARY_DIR}/ui/")
list(TRANSFORM shared_ui PREPEND "${ui_build}/ui/")
list(TRANSFORM linux_ui PREPEND "${CMAKE_CURRENT_SOURCE_DIR}/")
set(pilot_assets ${shared_ui} ${linux_ui})
# Complete Windows forms and cards are inputs only. Never install them or put them
# in the runtime directory: only the reviewed Linux selections are shipped.
set(settings_input "${ui_build}/ui/settings.html")
set(settings_output "${CMAKE_CURRENT_BINARY_DIR}/ui/settings.html")
set(settings_tool "${CMAKE_CURRENT_SOURCE_DIR}/stage_settings.py")
set(design_input "${ui_build}/ui/design.html")
set(design_output "${CMAKE_CURRENT_BINARY_DIR}/ui/design.html")
set(design_tool "${CMAKE_CURRENT_SOURCE_DIR}/stage_design.py")
set(error_input "${ui_build}/ui/error.html")
set(error_output "${CMAKE_CURRENT_BINARY_DIR}/ui/error.html")
set(error_tool "${CMAKE_CURRENT_SOURCE_DIR}/stage_error.py")
set(confirm_input "${ui_build}/ui/confirm.html")
set(confirm_output "${CMAKE_CURRENT_BINARY_DIR}/ui/confirm.html")
set(confirm_tool "${CMAKE_CURRENT_SOURCE_DIR}/stage_confirm.py")
# welcome.html remains byte-identical for the standalone offline setup.
set(first_input "${ui_build}/ui/welcome.html")
set(first_output "${CMAKE_CURRENT_BINARY_DIR}/ui/first-run.html")
set(first_tool "${CMAKE_CURRENT_SOURCE_DIR}/stage_first_run.py")
set(session_input "${ui_build}/ui/session.html")
set(import_input "${ui_build}/ui/import.html")
set(session_output "${CMAKE_CURRENT_BINARY_DIR}/ui/session.html")
set(import_output "${CMAKE_CURRENT_BINARY_DIR}/ui/import.html")
set(session_tool "${CMAKE_CURRENT_SOURCE_DIR}/stage_session.py")
set(import_tool "${CMAKE_CURRENT_SOURCE_DIR}/stage_import.py")
# Never copy the general AI controller or the full Windows document.
set(chat_input "${ui_build}/ui/ai.html")
set(chat_output "${CMAKE_CURRENT_BINARY_DIR}/ui/ai.html")
set(chat_tool "${CMAKE_CURRENT_SOURCE_DIR}/stage_ai.py")
add_custom_target(rooted_linux_assets
  COMMAND "${Python3_EXECUTABLE}" -B "${PROJECT_SOURCE_DIR}/ui-source/build.py" --check-api
  COMMAND "${Python3_EXECUTABLE}" -B "${PROJECT_SOURCE_DIR}/ui-source/build.py" "${ui_build}"
  COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/ui"
  COMMAND "${CMAKE_COMMAND}" -E copy_if_different ${pilot_assets} "${CMAKE_CURRENT_BINARY_DIR}/ui"
  COMMAND "${Python3_EXECUTABLE}" -I -B "${settings_tool}" "${settings_input}" "${settings_output}"
  COMMAND "${Python3_EXECUTABLE}" -I -B "${design_tool}" "${design_input}" "${design_output}"
  COMMAND "${Python3_EXECUTABLE}" -I -B "${error_tool}" "${error_input}" "${error_output}"
  COMMAND "${Python3_EXECUTABLE}" -I -B "${confirm_tool}" "${confirm_input}" "${confirm_output}"
  COMMAND "${Python3_EXECUTABLE}" -I -B "${first_tool}" "${first_input}" "${first_output}"
  COMMAND "${Python3_EXECUTABLE}" -I -B "${session_tool}" "${session_input}" "${session_output}"
  COMMAND "${Python3_EXECUTABLE}" -I -B "${import_tool}" "${import_input}" "${import_output}"
  COMMAND "${Python3_EXECUTABLE}" -I -B "${chat_tool}" "${chat_input}" "${chat_output}"
  BYPRODUCTS ${shared_ui} ${staged_ui} "${settings_input}" "${settings_output}"
    "${design_input}" "${design_output}" "${error_input}" "${error_output}"
    "${confirm_input}" "${confirm_output}" "${first_output}" "${session_input}" "${session_output}"
    "${import_input}" "${import_output}" "${chat_input}" "${chat_output}"
  VERBATIM)
add_dependencies(rooted-linux-pilot rooted_linux_assets)

set(pilot_dir lib/rooted-linux-pilot)
install(TARGETS rooted-linux-pilot RUNTIME DESTINATION "${pilot_dir}")
install(FILES ${pilot_assets} "${settings_output}" "${design_output}" "${error_output}"
  "${confirm_output}" "${first_output}" "${session_output}" "${import_output}"
  "${chat_output}" DESTINATION "${pilot_dir}/ui")
add_test(NAME linux_settings_stage
  COMMAND "${Python3_EXECUTABLE}" -I -B "${settings_tool}" --test "${settings_input}")
add_test(NAME linux_settings_readback
  COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/test_settings_package.py"
    "${settings_input}" "${settings_output}")
add_test(NAME linux_design_stage
  COMMAND "${Python3_EXECUTABLE}" -I -B "${design_tool}" --test "${design_input}")
add_test(NAME linux_design_readback
  COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/test_design_package.py"
    "${design_input}" "${design_output}")
add_test(NAME linux_error_stage
  COMMAND "${Python3_EXECUTABLE}" -I -B "${error_tool}" --test "${error_input}")
add_test(NAME linux_error_readback
  COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/test_error_package.py"
    "${error_input}" "${error_output}")
add_test(NAME linux_confirm_stage
  COMMAND "${Python3_EXECUTABLE}" -I -B "${confirm_tool}" --test "${confirm_input}")
add_test(NAME linux_confirm_readback
  COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/test_confirm_package.py"
    "${confirm_input}" "${confirm_output}")
add_test(NAME linux_first_run_stage
  COMMAND "${Python3_EXECUTABLE}" -I -B "${first_tool}" --test "${first_input}")
add_test(NAME linux_first_run_readback
  COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/test_first_run_package.py"
    "${first_input}" "${first_output}")
add_test(NAME linux_session_stage
  COMMAND "${Python3_EXECUTABLE}" -I -B "${session_tool}" --test "${session_input}")
add_test(NAME linux_session_readback
  COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/test_session_package.py"
    "${session_input}" "${session_output}")
add_test(NAME linux_import_stage
  COMMAND "${Python3_EXECUTABLE}" -I -B "${import_tool}" --test "${import_input}")
add_test(NAME linux_import_readback
  COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/test_import_package.py"
    "${import_input}" "${import_output}")
add_test(NAME linux_chat_stage
  COMMAND "${Python3_EXECUTABLE}" -I -B "${chat_tool}" --test "${chat_input}")
add_test(NAME linux_chat_readback
  COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/test_chat_package.py"
    "${chat_input}" "${chat_output}")
set_tests_properties(linux_settings_stage linux_settings_readback
  linux_design_stage linux_design_readback linux_error_stage linux_error_readback
  linux_confirm_stage linux_confirm_readback linux_first_run_stage linux_first_run_readback
  linux_session_stage linux_session_readback linux_import_stage linux_import_readback
  linux_chat_stage linux_chat_readback PROPERTIES TIMEOUT 30)
foreach(binary IN LISTS CEF_BINARY_FILES)
  if(binary STREQUAL "chrome-sandbox")
    # No privileged helper installation or setuid bit. This build depends on
    # the host supporting Chromium's user-namespace sandbox.
    continue()
  endif()
  install(FILES "${CEF_BINARY_DIR}/${binary}" DESTINATION "${pilot_dir}")
endforeach()
foreach(resource IN LISTS CEF_RESOURCE_FILES)
  if(IS_DIRECTORY "${CEF_RESOURCE_DIR}/${resource}")
    install(DIRECTORY "${CEF_RESOURCE_DIR}/${resource}" DESTINATION "${pilot_dir}")
  else()
    install(FILES "${CEF_RESOURCE_DIR}/${resource}" DESTINATION "${pilot_dir}")
  endif()
endforeach()
install(FILES "${PROJECT_SOURCE_DIR}/../LICENSE" "${CEF_ROOT}/LICENSE.txt" "${CEF_ROOT}/CREDITS.html"
  "${PROJECT_SOURCE_DIR}/ui-source/assets/Inter-LICENSE.txt"
  DESTINATION share/licenses/rooted-linux-pilot)

add_test(NAME linux_cef_runtime
  COMMAND "${CMAKE_COMMAND}" -E env "LD_LIBRARY_PATH=${CEF_BINARY_DIR}"
    "$<TARGET_FILE:rooted-linux-pilot>" --version)
set_tests_properties(linux_cef_runtime PROPERTIES PASS_REGULAR_EXPRESSION "Linux pilot .* CEF 144[.]0[.]34")
add_test(NAME linux_reject_unknown_option
  COMMAND "${CMAKE_COMMAND}" -E env "LD_LIBRARY_PATH=${CEF_BINARY_DIR}"
    "$<TARGET_FILE:rooted-linux-pilot>" --ozone-platform=invalid)
set_tests_properties(linux_reject_unknown_option PROPERTIES WILL_FAIL TRUE)

set(desktop_id org.rooted.LinuxPilot)
set(icon "${CMAKE_CURRENT_BINARY_DIR}/${desktop_id}.png")
set(window_icons "${CMAKE_CURRENT_BINARY_DIR}/window_icons.inc")
target_include_directories(rooted-linux-pilot PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
add_custom_command(OUTPUT "${icon}" "${window_icons}"
  COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/icon.py"
    "${PROJECT_SOURCE_DIR}/icons/rooted-logo.ico.b64" "${icon}" "${window_icons}"
  DEPENDS icon.py "${PROJECT_SOURCE_DIR}/icons/rooted-logo.ico.b64"
  VERBATIM)
add_custom_target(rooted_linux_icon DEPENDS "${icon}" "${window_icons}")
add_dependencies(rooted-linux-pilot rooted_linux_icon)
install(FILES "${icon}" DESTINATION share/icons/hicolor/256x256/apps)
install(FILES "${desktop_id}.desktop" DESTINATION share/applications)
install(PROGRAMS launcher.sh DESTINATION bin RENAME rooted-linux-pilot)
install(FILES desktop_smoke.py DESTINATION "${pilot_dir}")

find_program(desktop_validator desktop-file-validate)
if(desktop_validator)
  add_test(NAME linux_desktop_entry
    COMMAND "${desktop_validator}" "${CMAKE_CURRENT_SOURCE_DIR}/${desktop_id}.desktop")
endif()

add_test(NAME linux_requires_opt_in
  COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/test_default.py"
    "${CMAKE_COMMAND}" "${PROJECT_SOURCE_DIR}" "${CMAKE_GENERATOR}" "${CEF_ROOT}")

add_test(NAME linux_native_locale
  COMMAND "${CMAKE_COMMAND}" -E env "LD_LIBRARY_PATH=${CEF_BINARY_DIR}"
    "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/test_locale.py"
    "$<TARGET_FILE:rooted-linux-pilot>" "${ui_build}/ui/newtab.html")

add_test(NAME linux_desktop_preconditions
  COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/test_desktop.py")

# The contract and routing tests never initialize a window, renderer or profile.
add_executable(rooted-linux-setup-test setup_session.cc pilot_route.cc test_setup.cc)
SET_EXECUTABLE_TARGET_PROPERTIES(rooted-linux-setup-test)
target_link_libraries(rooted-linux-setup-test PRIVATE libcef_dll_wrapper libcef_lib)
add_test(NAME linux_setup_contract
  COMMAND "${CMAKE_COMMAND}" -E env "LD_LIBRARY_PATH=${CEF_BINARY_DIR}"
    "$<TARGET_FILE:rooted-linux-setup-test>")
set_tests_properties(linux_setup_contract PROPERTIES TIMEOUT 15)

add_test(NAME linux_setup_assets
  COMMAND "${CMAKE_COMMAND}" -E env "LD_LIBRARY_PATH=${CEF_BINARY_DIR}"
    "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/test_setup_assets.py"
    "$<TARGET_FILE:rooted-linux-pilot>" "${ui_build}/ui")

# Shared local strip contract and lifecycle: no desktop, shell RPC or profile.
add_executable(test_tabs tab_page.cc test_tabs.cc)
add_executable(test_tab_content tab_page.cc test_tab_content.cc pilot_route.cc setup_session.cc)
SET_EXECUTABLE_TARGET_PROPERTIES(test_tab_content)
target_link_libraries(test_tab_content PRIVATE libcef_dll_wrapper libcef_lib)
add_dependencies(test_tab_content rooted_linux_assets)
add_executable(test_tab_model tab_model/tab_model.cc tab_model/test_tab_model.cc)
add_executable(test_tab_protocol tab_model/tab_model.cc tab_model/tab_protocol.cc
  tab_model/test_tab_protocol.cc)
add_executable(test_tab_ledger tab_model/tab_model.cc tab_model/tab_protocol.cc test_tab_ledger.cc)
foreach(target test_tabs test_tab_model test_tab_protocol test_tab_ledger)
  SET_EXECUTABLE_TARGET_PROPERTIES(${target})
endforeach()
foreach(target test_tab_protocol test_tab_ledger)
  target_link_libraries(${target} PRIVATE libcef_dll_wrapper libcef_lib)
  add_test(NAME linux_${target}
    COMMAND "${CMAKE_COMMAND}" -E env "LD_LIBRARY_PATH=${CEF_BINARY_DIR}" "$<TARGET_FILE:${target}>")
endforeach()
add_test(NAME linux_tab_model COMMAND test_tab_model)
add_dependencies(test_tabs rooted_linux_assets)
foreach(language en-US ru-RU)
  add_test(NAME linux_tab_content_${language}
    COMMAND test_tab_content "${ui_build}/ui/newtab.html" ${language})
  add_test(NAME linux_tab_strip_${language} COMMAND test_tabs "${ui_build}/ui/index.html" ${language})
endforeach()
add_test(NAME linux_tab_content_cli
  COMMAND "${CMAKE_COMMAND}" -E env "LD_LIBRARY_PATH=${CEF_BINARY_DIR}"
    "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/test_tab_content_cli.py"
    "$<TARGET_FILE:rooted-linux-pilot>")
set_tests_properties(linux_tab_content_cli PROPERTIES TIMEOUT 45)

add_executable(test_window_layout test_window_layout.cc)
SET_EXECUTABLE_TARGET_PROPERTIES(test_window_layout)
add_test(NAME linux_window_layout COMMAND test_window_layout)

add_executable(test_ui_scale test_ui_scale.cc)
SET_EXECUTABLE_TARGET_PROPERTIES(test_ui_scale)
add_test(NAME linux_ui_scale COMMAND test_ui_scale)

add_executable(test_browse_policy browse_policy.cc test_browse_policy.cc profile_store.cc chat_exchange.cc
  browse_downloads.cc download_path.cc bookmark_html.cc
  tab_model/tab_model.cc tab_model/tab_protocol.cc)
SET_EXECUTABLE_TARGET_PROPERTIES(test_browse_policy)
target_link_libraries(test_browse_policy PRIVATE rooted_linux_shields libcef_dll_wrapper libcef_lib)
add_test(NAME linux_browse_policy
  COMMAND "${CMAKE_COMMAND}" -E env "LD_LIBRARY_PATH=${CEF_BINARY_DIR}"
    "$<TARGET_FILE:test_browse_policy>")
add_test(NAME linux_browse_cli
  COMMAND "${CMAKE_COMMAND}" -E env "LD_LIBRARY_PATH=${CEF_BINARY_DIR}"
    "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/test_browse_cli.py"
    "$<TARGET_FILE:rooted-linux-pilot>")
set_tests_properties(linux_browse_policy linux_browse_cli PROPERTIES TIMEOUT 45)

add_test(NAME linux_confirm_wm_policy
  COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/test_confirm_wm.py")
set_tests_properties(linux_confirm_wm_policy PROPERTIES TIMEOUT 10)

add_executable(test_browse_close test_browse_close.cc)
SET_EXECUTABLE_TARGET_PROPERTIES(test_browse_close)
add_test(NAME linux_browse_close COMMAND test_browse_close)

# In-process synthetic adapter only: this target does not compile or link
# the CEF URL request starter. It never needs a provider or credential.
add_executable(test_chat_transport test_chat_transport.cc chat_exchange.cc)
SET_EXECUTABLE_TARGET_PROPERTIES(test_chat_transport)
target_link_libraries(test_chat_transport PRIVATE libcef_dll_wrapper libcef_lib)
add_test(NAME linux_chat_transport
  COMMAND "${CMAKE_COMMAND}" -E env "LD_LIBRARY_PATH=${CEF_BINARY_DIR}"
    "$<TARGET_FILE:test_chat_transport>")
set_tests_properties(linux_chat_transport PROPERTIES TIMEOUT 30)

add_executable(test_browse_chat test_browse_chat.cc)
SET_EXECUTABLE_TARGET_PROPERTIES(test_browse_chat)
add_test(NAME linux_browse_chat COMMAND test_browse_chat)
# Node is for isolated model testing only, never a runtime dependency.
find_program(ROOTED_CHAT_NODE NAMES node nodejs)
if(ROOTED_CHAT_NODE)
  add_test(NAME linux_chat_fixture
    COMMAND "${ROOTED_CHAT_NODE}" "${CMAKE_CURRENT_SOURCE_DIR}/test_chat_fixture.mjs"
      "${CMAKE_CURRENT_BINARY_DIR}/ui")
else()
  add_test(NAME linux_chat_fixture
    COMMAND "${Python3_EXECUTABLE}" -I -c "import sys; print('Node.js absent: chat fixture model not tested'); sys.exit(77)")
  set_tests_properties(linux_chat_fixture PROPERTIES SKIP_RETURN_CODE 77)
endif()
set_tests_properties(linux_browse_chat linux_chat_fixture PROPERTIES TIMEOUT 30)

add_executable(test_browse_find test_browse_find.cc)
SET_EXECUTABLE_TARGET_PROPERTIES(test_browse_find)
add_test(NAME linux_browse_find COMMAND test_browse_find)

add_executable(test_find_appearance test_find_appearance.cc)
SET_EXECUTABLE_TARGET_PROPERTIES(test_find_appearance)
add_dependencies(test_find_appearance rooted_linux_assets)
add_test(NAME linux_find_palette
  COMMAND "${Python3_EXECUTABLE}" -I -B "${CMAKE_CURRENT_SOURCE_DIR}/test_find_palette.py"
    "$<TARGET_FILE:test_find_appearance>" "${PROJECT_SOURCE_DIR}/ui-source/common.css"
    "${CMAKE_CURRENT_BINARY_DIR}/ui")
set_tests_properties(linux_find_palette PROPERTIES TIMEOUT 20)

add_executable(test_browse_keys test_browse_keys.cc)
SET_EXECUTABLE_TARGET_PROPERTIES(test_browse_keys)
add_test(NAME linux_browse_keys COMMAND test_browse_keys)

add_executable(test_browse_presentation test_browse_presentation.cc)
SET_EXECUTABLE_TARGET_PROPERTIES(test_browse_presentation)
add_test(NAME linux_browse_presentation COMMAND test_browse_presentation)

add_executable(test_cold_web_gate test_cold_web_gate.cc)
SET_EXECUTABLE_TARGET_PROPERTIES(test_cold_web_gate)
add_test(NAME linux_cold_web_gate COMMAND test_cold_web_gate)

add_test(NAME linux_user_install
  COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/test_user_install.py")
set_tests_properties(linux_user_install PROPERTIES TIMEOUT 60)

add_test(NAME linux_launcher
  COMMAND "${CMAKE_COMMAND}" -E env "LD_LIBRARY_PATH=${CEF_BINARY_DIR}"
    "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/test_launcher.py"
    "$<TARGET_FILE:rooted-linux-pilot>")
set_tests_properties(linux_launcher PROPERTIES TIMEOUT 45)

add_executable(test_browser_scratch test_browser_scratch.cc)
SET_EXECUTABLE_TARGET_PROPERTIES(test_browser_scratch)
add_test(NAME linux_browser_scratch COMMAND test_browser_scratch)

add_executable(test_profile_store profile_store.cc test_profile_store.cc)
SET_EXECUTABLE_TARGET_PROPERTIES(test_profile_store)
add_test(NAME linux_profile_store COMMAND test_profile_store)
set_tests_properties(linux_profile_store PROPERTIES TIMEOUT 30)

add_executable(test_bookmark_html bookmark_html.cc test_bookmark_html.cc)
SET_EXECUTABLE_TARGET_PROPERTIES(test_bookmark_html)
add_test(NAME linux_bookmark_html COMMAND test_bookmark_html)
set_tests_properties(linux_bookmark_html PROPERTIES TIMEOUT 30)

find_package(Threads REQUIRED)
add_executable(test_download_path download_path.cc test_download_path.cc)
target_link_libraries(test_download_path PRIVATE Threads::Threads)
SET_EXECUTABLE_TARGET_PROPERTIES(test_download_path)
add_test(NAME linux_download_path COMMAND test_download_path)
set_tests_properties(linux_download_path PROPERTIES TIMEOUT 30)


add_test(NAME linux_embedded_build_paths
  COMMAND "${Python3_EXECUTABLE}" -I -B "${CMAKE_CURRENT_SOURCE_DIR}/test_build_paths.py"
    "$<TARGET_FILE:rooted-linux-pilot>" "${PROJECT_SOURCE_DIR}" "${PROJECT_BINARY_DIR}" "${CEF_ROOT}")

add_executable(test_context_menu test_context_menu.cc)
SET_EXECUTABLE_TARGET_PROPERTIES(test_context_menu)
add_test(NAME linux_web_context_menu COMMAND test_context_menu)
