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
add_subdirectory("${CEF_LIBCEF_DLL_WRAPPER_PATH}" libcef_dll_wrapper)
ADD_LOGICAL_TARGET("libcef_lib" "${CEF_LIB_DEBUG}" "${CEF_LIB_RELEASE}")

add_executable(rooted-linux-pilot main.cc pilot_route.cc setup_session.cc
  tab_page.cc tab_window.cc tab_model/tab_model.cc tab_model/tab_protocol.cc)
SET_EXECUTABLE_TARGET_PROPERTIES(rooted-linux-pilot)
set_target_properties(rooted-linux-pilot PROPERTIES
  BUILD_WITH_INSTALL_RPATH TRUE INSTALL_RPATH "$ORIGIN")
target_link_libraries(rooted-linux-pilot PRIVATE libcef_dll_wrapper libcef_lib "${ROOTED_X11}")

# Rebuild from common sources without using the committed Windows UI snapshot.
set(ui_build "${CMAKE_CURRENT_BINARY_DIR}/generated")
set(tabs_assets
  "${ui_build}/ui/index.html" "${ui_build}/ui/app.css" "${ui_build}/ui/app.js"
  "${CMAKE_CURRENT_SOURCE_DIR}/local-tabs.css" "${CMAKE_CURRENT_SOURCE_DIR}/local-tabs.js"
  "${CMAKE_CURRENT_SOURCE_DIR}/local-page.js")
add_custom_target(rooted_linux_assets
  COMMAND "${Python3_EXECUTABLE}" -B "${PROJECT_SOURCE_DIR}/ui-source/build.py" --check-api
  COMMAND "${Python3_EXECUTABLE}" -B "${PROJECT_SOURCE_DIR}/ui-source/build.py" "${ui_build}"
  COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/ui"
  COMMAND "${CMAKE_COMMAND}" -E copy_if_different
    "${ui_build}/ui/newtab.html" "${ui_build}/ui/greeting.js"
    "${ui_build}/ui/welcome.html" "${ui_build}/ui/inter-rooted.woff2"
    ${tabs_assets} "${CMAKE_CURRENT_BINARY_DIR}/ui"
  BYPRODUCTS "${ui_build}/ui/index.html" "${ui_build}/ui/app.css" "${ui_build}/ui/app.js"
    "${CMAKE_CURRENT_BINARY_DIR}/ui/index.html" "${CMAKE_CURRENT_BINARY_DIR}/ui/app.css"
    "${CMAKE_CURRENT_BINARY_DIR}/ui/app.js" "${CMAKE_CURRENT_BINARY_DIR}/ui/local-tabs.css"
    "${CMAKE_CURRENT_BINARY_DIR}/ui/local-tabs.js" "${CMAKE_CURRENT_BINARY_DIR}/ui/local-page.js"
    "${ui_build}/ui/newtab.html" "${ui_build}/ui/greeting.js"
    "${ui_build}/ui/welcome.html" "${ui_build}/ui/inter-rooted.woff2"
    "${CMAKE_CURRENT_BINARY_DIR}/ui/welcome.html" "${CMAKE_CURRENT_BINARY_DIR}/ui/inter-rooted.woff2"
    "${CMAKE_CURRENT_BINARY_DIR}/ui/newtab.html" "${CMAKE_CURRENT_BINARY_DIR}/ui/greeting.js"
  VERBATIM)
add_dependencies(rooted-linux-pilot rooted_linux_assets)

set(pilot_dir lib/rooted-linux-pilot)
install(TARGETS rooted-linux-pilot RUNTIME DESTINATION "${pilot_dir}")
install(FILES "${ui_build}/ui/newtab.html" "${ui_build}/ui/greeting.js"
  "${ui_build}/ui/welcome.html" "${ui_build}/ui/inter-rooted.woff2"
  ${tabs_assets} DESTINATION "${pilot_dir}/ui")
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
add_custom_command(OUTPUT "${icon}"
  COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/icon.py"
    "${PROJECT_SOURCE_DIR}/icons/rooted-logo.ico.b64" "${icon}"
  DEPENDS icon.py "${PROJECT_SOURCE_DIR}/icons/rooted-logo.ico.b64"
  VERBATIM)
add_custom_target(rooted_linux_icon DEPENDS "${icon}")
add_dependencies(rooted-linux-pilot rooted_linux_icon)
install(FILES "${icon}" DESTINATION share/icons/hicolor/256x256/apps)
install(FILES "${desktop_id}.desktop" DESTINATION share/applications)
install(PROGRAMS launcher.sh DESTINATION bin RENAME rooted-linux-pilot)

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
