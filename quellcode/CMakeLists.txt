# GRINCH -- C++ utility client for Minecraft 1.21.11 (Fabric), Linux x86_64 build; the Windows parts are in windows/.
# Targets:
#   grinch_core          shared logic: modules/settings/client/configs (no JNI)
#   imgui                vendored Dear ImGui 1.91.6 (+ OpenGL3 backend; the GLFW/input side is ours)
#   grinch_fabric_native the in-process shared library loaded by the Fabric mod (JNI + menu)
#   grinch_fabric        the mod JAR: grinch-fabric-1.21.11.jar
# The original Windows launcher/loader/external-overlay targets are intentionally not built here.
cmake_minimum_required(VERSION 3.24)
if(CMAKE_BUILD_TYPE AND NOT DEFINED CMAKE_TRY_COMPILE_CONFIGURATION)
  set(CMAKE_TRY_COMPILE_CONFIGURATION "${CMAKE_BUILD_TYPE}")
endif()
project(GRINCH LANGUAGES C CXX)
set(GRINCH_VERSION "0.32")

if (NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64)$")
  message(FATAL_ERROR "This Grinch port targets Linux x86_64 (Omarchy / Arch Linux).")
endif()

option(GRINCH_TRACE "Test build: count module actions and run GRINCH_TEST_SCRIPT (never release this)" OFF)
option(GRINCH_BUILD_FABRIC "Build the Fabric 1.21.11 startup mod" ON)
if (NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_CXX_VISIBILITY_PRESET hidden)   # only the JNI entry points are exported
set(CMAKE_VISIBILITY_INLINES_HIDDEN ON)
add_compile_options(-Wall -Wno-unused-function -Wno-unused-variable -Wno-sign-compare)

# ---------------------------------------------------------------- grinch_core
add_library(grinch_core STATIC
  core/module.cpp
  core/module_defs.cpp
  core/module_defs_port.cpp
  core/module_defs_activity.cpp
  core/client.cpp
  core/macros.cpp
  modules/helpers.cpp
  modules/managers.cpp
  modules/combat.cpp
  modules/movement.cpp
  modules/utility.cpp
  modules/visual.cpp
  modules/options.cpp
  modules/port_anchor.cpp
  modules/port_mace.cpp
  modules/port_combat.cpp
  modules/port_utility.cpp
  modules/own_liquids.cpp
  modules/port_visual.cpp
  modules/heart_math.cpp
  modules/overlays.cpp)
set_source_files_properties(modules/visual.cpp PROPERTIES COMPILE_DEFINITIONS "GRINCH_VERSION=\"${GRINCH_VERSION}\"")
target_sources(grinch_core PRIVATE modules/activity_analysis.cpp modules/activity_modules.cpp modules/basefind_math.cpp modules/basefind.cpp)
target_include_directories(grinch_core PUBLIC ${CMAKE_SOURCE_DIR})
target_include_directories(grinch_core PUBLIC vendor) # nlohmann/json.hpp
if (GRINCH_BUILD_FABRIC)
  target_compile_definitions(grinch_core PRIVATE GRINCH_FABRIC_STARTUP)
endif()

include(CTest)
if (BUILD_TESTING)
  add_executable(grinch_activity_tests tests/activity_tests.cpp modules/activity_analysis.cpp)
  target_include_directories(grinch_activity_tests PRIVATE ${CMAKE_SOURCE_DIR})
  add_test(NAME activity_modules COMMAND grinch_activity_tests)
  add_executable(grinch_activity_ui_tests tests/activity_ui_tests.cpp)
  target_link_libraries(grinch_activity_ui_tests PRIVATE "$<LINK_LIBRARY:WHOLE_ARCHIVE,grinch_core>" ${CMAKE_DL_LIBS})
  add_dependencies(grinch_activity_tests grinch_activity_ui_tests)
  add_test(NAME activity_ui_config COMMAND grinch_activity_ui_tests)
  add_test(NAME player_bypass_display COMMAND grinch_activity_ui_tests --player-bypass)
  add_test(NAME block_esp_scan COMMAND grinch_activity_ui_tests --block-esp)
  add_executable(grinch_config_file_tests tests/config_file_tests.cpp)
  target_link_libraries(grinch_config_file_tests PRIVATE "$<LINK_LIBRARY:WHOLE_ARCHIVE,grinch_core>" ${CMAKE_DL_LIBS})
  add_test(NAME config_files COMMAND grinch_config_file_tests)
  set_tests_properties(config_files PROPERTIES
    ENVIRONMENT "XDG_DATA_HOME=${CMAKE_CURRENT_BINARY_DIR}/config-test-profile")
  add_executable(grinch_theme_color_tests tests/theme_color_tests.cpp)
  target_link_libraries(grinch_theme_color_tests PRIVATE "$<LINK_LIBRARY:WHOLE_ARCHIVE,grinch_core>" ${CMAKE_DL_LIBS})
  add_test(NAME theme_color COMMAND grinch_theme_color_tests)
  set_tests_properties(theme_color PROPERTIES
    ENVIRONMENT "XDG_DATA_HOME=${CMAKE_CURRENT_BINARY_DIR}/theme-test-profile")
  add_executable(grinch_visual_math_tests tests/visual_math_tests.cpp)
  target_include_directories(grinch_visual_math_tests PRIVATE ${CMAKE_SOURCE_DIR})
  add_test(NAME visual_math COMMAND grinch_visual_math_tests)
  add_executable(grinch_mace_damage_tests tests/mace_damage_tests.cpp)
  target_link_libraries(grinch_mace_damage_tests PRIVATE "$<LINK_LIBRARY:WHOLE_ARCHIVE,grinch_core>" ${CMAKE_DL_LIBS})
  add_test(NAME mace_damage COMMAND grinch_mace_damage_tests)
  add_executable(grinch_basefind_tests tests/basefind_tests.cpp modules/basefind_math.cpp)
  target_include_directories(grinch_basefind_tests PRIVATE ${CMAKE_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/vendor)
  add_test(NAME base_finding COMMAND grinch_basefind_tests)
  add_executable(grinch_manifest_tests tests/manifest_tests.cpp)
  target_include_directories(grinch_manifest_tests PRIVATE ${CMAKE_SOURCE_DIR})
  add_test(NAME exe_manifest COMMAND grinch_manifest_tests)
  add_executable(grinch_inject_linux_tests tests/inject_linux_tests.cpp)
  target_include_directories(grinch_inject_linux_tests PRIVATE ${CMAKE_SOURCE_DIR})
  add_test(NAME inject_linux COMMAND grinch_inject_linux_tests)
  add_executable(grinch_macro_tests tests/macro_tests.cpp)
  target_link_libraries(grinch_macro_tests PRIVATE "$<LINK_LIBRARY:WHOLE_ARCHIVE,grinch_core>" ${CMAKE_DL_LIBS})
  add_test(NAME macros COMMAND grinch_macro_tests)
  set_tests_properties(macros PROPERTIES
    ENVIRONMENT "XDG_DATA_HOME=${CMAKE_CURRENT_BINARY_DIR}/macro-test-profile")
  add_executable(grinch_auto_drain_tests tests/auto_drain_tests.cpp)
  target_link_libraries(grinch_auto_drain_tests PRIVATE "$<LINK_LIBRARY:WHOLE_ARCHIVE,grinch_core>" ${CMAKE_DL_LIBS})
  add_test(NAME auto_drain COMMAND grinch_auto_drain_tests)
  set_tests_properties(auto_drain PROPERTIES
    ENVIRONMENT "XDG_DATA_HOME=${CMAKE_CURRENT_BINARY_DIR}/drain-test-profile")
  add_executable(grinch_glfw_input_tests tests/glfw_input_tests.cpp internal/glfw_input.cpp internal/glfw_api.cpp)
  target_include_directories(grinch_glfw_input_tests PRIVATE ${CMAKE_SOURCE_DIR})
  target_link_libraries(grinch_glfw_input_tests PRIVATE "$<LINK_LIBRARY:WHOLE_ARCHIVE,grinch_core>" imgui ${CMAKE_DL_LIBS})
  add_test(NAME glfw_input_chain COMMAND grinch_glfw_input_tests)
  set_tests_properties(glfw_input_chain PROPERTIES
    ENVIRONMENT "XDG_DATA_HOME=${CMAKE_CURRENT_BINARY_DIR}/input-test-profile")
  set_tests_properties(activity_ui_config PROPERTIES
    ENVIRONMENT "XDG_DATA_HOME=${CMAKE_CURRENT_BINARY_DIR}/activity-test-profile")
endif()

# ---------------------------------------------------------------- imgui
add_library(imgui STATIC
  vendor/imgui/imgui.cpp
  vendor/imgui/imgui_draw.cpp
  vendor/imgui/imgui_tables.cpp
  vendor/imgui/imgui_widgets.cpp
  vendor/imgui/misc/cpp/imgui_stdlib.cpp
  vendor/imgui/backends/imgui_impl_opengl3.cpp)
target_include_directories(imgui PUBLIC vendor/imgui vendor/imgui/backends)
target_link_libraries(imgui PUBLIC ${CMAKE_DL_LIBS})

# ---------------------------------------------------------------- grinch_theme
add_library(grinch_theme STATIC core/theme.cpp)
target_include_directories(grinch_theme PUBLIC ${CMAKE_SOURCE_DIR})
target_link_libraries(grinch_theme PUBLIC imgui)

# ---------------------------------------------------------------- JDK + activity observer
find_program(GRINCH_ACTIVITY_JAVAC NAMES javac HINTS "$ENV{JAVA_HOME}/bin")
if (NOT GRINCH_ACTIVITY_JAVAC)
  message(FATAL_ERROR "The internal activity observer requires a Java 21 javac; set JAVA_HOME")
endif()
get_filename_component(GRINCH_JAVAC_REAL "${GRINCH_ACTIVITY_JAVAC}" REALPATH)
get_filename_component(ACTIVITY_JAVA_BIN "${GRINCH_JAVAC_REAL}" DIRECTORY)
get_filename_component(GRINCH_JDK_DIR "${ACTIVITY_JAVA_BIN}" DIRECTORY)
set(JNI_INCLUDE_DIRS "${GRINCH_JDK_DIR}/include" "${GRINCH_JDK_DIR}/include/linux")
if (NOT EXISTS "${GRINCH_JDK_DIR}/include/jni.h")
  message(FATAL_ERROR "No JNI headers under ${GRINCH_JDK_DIR}/include -- install a full JDK 21 (not just a JRE).")
endif()
set(ACTIVITY_JAVA "${CMAKE_SOURCE_DIR}/internal/observe/ActivityObserver.java")
set(ACTIVITY_CLASSES "${CMAKE_BINARY_DIR}/activity-observer")
file(MAKE_DIRECTORY "${ACTIVITY_CLASSES}")
execute_process(COMMAND "${GRINCH_ACTIVITY_JAVAC}" --release 21 -proc:none -g:none -encoding UTF-8
  -classpath "${ACTIVITY_CLASSES}" -d "${ACTIVITY_CLASSES}" "${ACTIVITY_JAVA}"
  RESULT_VARIABLE ACTIVITY_JAVA_RESULT ERROR_VARIABLE ACTIVITY_JAVA_ERROR)
if (NOT ACTIVITY_JAVA_RESULT EQUAL 0)
  message(FATAL_ERROR "Activity observer compilation failed: ${ACTIVITY_JAVA_ERROR}")
endif()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${ACTIVITY_JAVA}")

if (BUILD_TESTING)
  set(ACTIVITY_JAVA_RUNNER "${ACTIVITY_JAVA_BIN}/java")
  set(ACTIVITY_TEST_CLASSES "${CMAKE_BINARY_DIR}/activity-observer-tests")
  file(MAKE_DIRECTORY "${ACTIVITY_TEST_CLASSES}")
  file(GLOB_RECURSE ACTIVITY_OBSERVER_TEST_SOURCES CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/tests/observer/*.java")
  execute_process(COMMAND "${GRINCH_ACTIVITY_JAVAC}" --release 21 -proc:none -g:none -encoding UTF-8
    -classpath "${ACTIVITY_CLASSES}" -d "${ACTIVITY_TEST_CLASSES}" ${ACTIVITY_OBSERVER_TEST_SOURCES}
    RESULT_VARIABLE ACTIVITY_TEST_JAVA_RESULT ERROR_VARIABLE ACTIVITY_TEST_JAVA_ERROR)
  if (NOT ACTIVITY_TEST_JAVA_RESULT EQUAL 0)
    message(FATAL_ERROR "Activity observer fixture compilation failed: ${ACTIVITY_TEST_JAVA_ERROR}")
  endif()
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${ACTIVITY_OBSERVER_TEST_SOURCES})
  add_library(grinch_activity_observer_fixture SHARED core/interop/activity_observer.cpp tests/activity_observer_fixture.cpp)
  target_compile_definitions(grinch_activity_observer_fixture PRIVATE GRINCH_ACTIVITY_OBSERVER_FIXTURE)
  target_include_directories(grinch_activity_observer_fixture PRIVATE ${CMAKE_SOURCE_DIR} ${JNI_INCLUDE_DIRS})
  add_dependencies(grinch_activity_tests grinch_activity_observer_fixture)
  add_test(NAME activity_observer_jni COMMAND "${ACTIVITY_JAVA_RUNNER}" -Xcheck:jni
    -cp "${ACTIVITY_TEST_CLASSES}:${ACTIVITY_CLASSES}" ActivityObserverTest "$<TARGET_FILE:grinch_activity_observer_fixture>")
endif()

# ---------------------------------------------------------------- grinch-inject-linux
# Loads Grinch into an already-running Minecraft over HotSpot's attach interface (Unix socket + SIGQUIT).
# Pure POSIX, no JNI and no imgui; the newest mod JAR is fetched at runtime with curl.
add_executable(grinch_inject_linux linux/inject_linux.cpp)
target_include_directories(grinch_inject_linux PRIVATE ${CMAKE_SOURCE_DIR})
target_compile_definitions(grinch_inject_linux PRIVATE GRINCH_VERSION="${GRINCH_VERSION}")
set_target_properties(grinch_inject_linux PROPERTIES OUTPUT_NAME "grinch-inject-linux")
if (NOT CMAKE_BUILD_TYPE STREQUAL "Debug")
  add_custom_command(TARGET grinch_inject_linux POST_BUILD COMMAND "${CMAKE_STRIP}" "$<TARGET_FILE:grinch_inject_linux>")
endif()

if (GRINCH_BUILD_FABRIC)
  add_subdirectory(fabric)
endif()
