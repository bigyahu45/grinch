# Windows x64 parts of Grinch, cross-compiled with MinGW:
#   grinch_native   the library inside the mod JAR (native/windows-x86_64/grinch-fabric-native.dll)
#   grinch_exe      Grinch.exe, with the finished mod JAR inside (only with -DGRINCH_JAR=...)
#   cmake -S windows -B build-win -G Ninja -DCMAKE_TOOLCHAIN_FILE=toolchain.cmake -DGRINCH_JNI_INCLUDE=<jdk>/include
cmake_minimum_required(VERSION 3.24)
project(GRINCH_WINDOWS LANGUAGES C CXX RC)
if (NOT WIN32 OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
  message(FATAL_ERROR "Use the 64-bit Windows toolchain (windows/toolchain.cmake).")
endif()
if (NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
get_filename_component(GRINCH_SRC "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${GRINCH_SRC}/CMakeLists.txt") # the version
file(STRINGS "${GRINCH_SRC}/CMakeLists.txt" _version REGEX "^set\\(GRINCH_VERSION ")
string(REGEX REPLACE ".*\"(.*)\".*" "\\1" GRINCH_VERSION "${_version}")
set(GRINCH_JNI_INCLUDE "" CACHE PATH "include directory of a JDK 21 (for jni.h)")
set(GRINCH_JAR "" CACHE FILEPATH "Finished mod JAR to put into Grinch.exe")

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_VISIBILITY_PRESET hidden)
add_compile_definitions(_WIN32_WINNT=0x0A00 UNICODE _UNICODE)
add_compile_options(-Wall -Wno-unused-function -Wno-unused-variable -Wno-sign-compare)
add_link_options(-static) # no libstdc++/winpthread DLLs next to it

if (NOT GRINCH_JAR)
  if (NOT EXISTS "${GRINCH_JNI_INCLUDE}/jni.h")
    message(FATAL_ERROR "No jni.h in GRINCH_JNI_INCLUDE='${GRINCH_JNI_INCLUDE}'")
  endif()
  configure_file("${GRINCH_JNI_INCLUDE}/jni.h" "${CMAKE_BINARY_DIR}/jni/jni.h" COPYONLY)
  file(GLOB GRINCH_NATIVE_SOURCES CONFIGURE_DEPENDS "${GRINCH_SRC}/core/*.cpp" "${GRINCH_SRC}/modules/*.cpp")
  add_library(grinch_native SHARED ${GRINCH_NATIVE_SOURCES}
    ${GRINCH_SRC}/fabric/native_startup.cpp
    ${GRINCH_SRC}/core/interop/mcapi.cpp ${GRINCH_SRC}/core/interop/activity.cpp ${GRINCH_SRC}/core/interop/activity_observer.cpp
    ${GRINCH_SRC}/internal/glfw_api.cpp ${GRINCH_SRC}/internal/glfw_input.cpp ${GRINCH_SRC}/internal/gl_hook.cpp
    ${GRINCH_SRC}/internal/menu.cpp ${GRINCH_SRC}/internal/blur.cpp
    ${GRINCH_SRC}/vendor/imgui/imgui.cpp ${GRINCH_SRC}/vendor/imgui/imgui_draw.cpp ${GRINCH_SRC}/vendor/imgui/imgui_tables.cpp
    ${GRINCH_SRC}/vendor/imgui/imgui_widgets.cpp ${GRINCH_SRC}/vendor/imgui/misc/cpp/imgui_stdlib.cpp
    ${GRINCH_SRC}/vendor/imgui/backends/imgui_impl_opengl3.cpp)
  target_compile_definitions(grinch_native PRIVATE GRINCH_FABRIC_STARTUP GRINCH_VERSION="${GRINCH_VERSION}")
  target_include_directories(grinch_native PRIVATE include "${CMAKE_BINARY_DIR}/jni" ${GRINCH_SRC} ${GRINCH_SRC}/vendor
    ${GRINCH_SRC}/vendor/imgui ${GRINCH_SRC}/vendor/imgui/backends)
  target_link_libraries(grinch_native PRIVATE opengl32)
  set_target_properties(grinch_native PROPERTIES PREFIX "" OUTPUT_NAME "grinch-fabric-native")
  add_custom_command(TARGET grinch_native POST_BUILD
    COMMAND "${CMAKE_STRIP}" --strip-unneeded "$<TARGET_FILE:grinch_native>")
else()
  configure_file(grinch.rc.in "${CMAKE_BINARY_DIR}/grinch.rc" @ONLY)
  set_source_files_properties("${CMAKE_BINARY_DIR}/grinch.rc" PROPERTIES OBJECT_DEPENDS "${GRINCH_JAR}")
  add_executable(grinch_exe WIN32 grinch_exe.cpp inject.cpp update.cpp "${CMAKE_BINARY_DIR}/grinch.rc")
  target_include_directories(grinch_exe PRIVATE ${GRINCH_SRC} ${GRINCH_SRC}/vendor)
  target_link_libraries(grinch_exe PRIVATE dwmapi winhttp bcrypt shell32 ole32 uuid)
  set(GRINCH_UPDATE_URL "" CACHE STRING "Test builds: another place to look for updates")
  if (GRINCH_UPDATE_URL)
    target_compile_definitions(grinch_exe PRIVATE "GRINCH_UPDATE_URL=L\"${GRINCH_UPDATE_URL}\"")
  endif()
  target_compile_definitions(grinch_exe PRIVATE GRINCH_VERSION="${GRINCH_VERSION}")
  target_link_options(grinch_exe PRIVATE -municode -s)
  set_target_properties(grinch_exe PROPERTIES OUTPUT_NAME "Grinch")
endif()
