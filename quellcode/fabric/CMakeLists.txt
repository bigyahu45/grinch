# Grinch Fabric startup mod -- Linux x86_64 (Omarchy / Arch Linux).
if (NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
  message(FATAL_ERROR "The Grinch Fabric package targets Linux x86_64.")
endif()

# ---- Fabric Loader / Sponge Mixin jars for compiling the Java entry point -------------------
# Preferred: the real jars from your launcher's libraries directory (auto-detected below, or pass
# -DGRINCH_FABRIC_LOADER_JAR=... -DGRINCH_FABRIC_MIXIN_JAR=...). Fallback: the compile-only stubs in
# fabric/stubs. Either way nothing of them is packaged: Fabric supplies both at runtime.
set(GRINCH_FABRIC_LOADER_JAR "" CACHE FILEPATH "Fabric Loader JAR used to compile the Grinch entry point")
set(GRINCH_FABRIC_MIXIN_JAR "" CACHE FILEPATH "Sponge Mixin JAR used to compile the Grinch render callbacks")
set(_grinch_lib_dirs
  "$ENV{HOME}/.minecraft/libraries"
  "$ENV{HOME}/.local/share/PrismLauncher/libraries"
  "$ENV{HOME}/.local/share/multimc/libraries"
  "$ENV{HOME}/.var/app/org.prismlauncher.PrismLauncher/data/PrismLauncher/libraries")
if (NOT GRINCH_FABRIC_LOADER_JAR OR NOT GRINCH_FABRIC_MIXIN_JAR)
  foreach(dir IN LISTS _grinch_lib_dirs)
    if (IS_DIRECTORY "${dir}")
      file(GLOB_RECURSE _loader "${dir}/net/fabricmc/fabric-loader/*/fabric-loader-*.jar")
      file(GLOB_RECURSE _mixin "${dir}/net/fabricmc/sponge-mixin/*/sponge-mixin-*.jar")
      list(FILTER _loader EXCLUDE REGEX "(sources|javadoc)")
      list(FILTER _mixin EXCLUDE REGEX "(sources|javadoc)")
      if (_loader AND _mixin AND NOT GRINCH_FABRIC_LOADER_JAR)
        list(SORT _loader COMPARE NATURAL ORDER DESCENDING)
        list(SORT _mixin COMPARE NATURAL ORDER DESCENDING)
        list(GET _loader 0 GRINCH_FABRIC_LOADER_JAR)
        list(GET _mixin 0 GRINCH_FABRIC_MIXIN_JAR)
      endif()
    endif()
  endforeach()
endif()
if (GRINCH_FABRIC_LOADER_JAR AND GRINCH_FABRIC_MIXIN_JAR)
  set(GRINCH_FABRIC_JAVA_CLASSPATH "${GRINCH_FABRIC_LOADER_JAR}:${GRINCH_FABRIC_MIXIN_JAR}")
  message(STATUS "Grinch: compiling against ${GRINCH_FABRIC_LOADER_JAR}")
else()
  set(_stub_classes "${CMAKE_CURRENT_BINARY_DIR}/stub-classes")
  file(MAKE_DIRECTORY "${_stub_classes}")
  file(GLOB_RECURSE _stub_sources "${CMAKE_CURRENT_SOURCE_DIR}/stubs/*.java")
  execute_process(COMMAND "${GRINCH_ACTIVITY_JAVAC}" --release 21 -proc:none -encoding UTF-8
    -d "${_stub_classes}" ${_stub_sources}
    RESULT_VARIABLE _stub_result ERROR_VARIABLE _stub_error)
  if (NOT _stub_result EQUAL 0)
    message(FATAL_ERROR "Compile-only Fabric stubs failed: ${_stub_error}")
  endif()
  set(GRINCH_FABRIC_JAVA_CLASSPATH "${_stub_classes}")
  message(STATUS "Grinch: no Fabric libraries found -- compiling against built-in compile-only stubs")
endif()

# Minecraft types named in hook signatures. Compile-only, like the stubs above.
set(_minecraft_classes "${CMAKE_CURRENT_BINARY_DIR}/minecraft-stub-classes")
file(MAKE_DIRECTORY "${_minecraft_classes}")
file(GLOB_RECURSE _minecraft_sources "${CMAKE_CURRENT_SOURCE_DIR}/stubs-minecraft/*.java")
execute_process(COMMAND "${GRINCH_ACTIVITY_JAVAC}" --release 21 -proc:none -encoding UTF-8
  -d "${_minecraft_classes}" ${_minecraft_sources} RESULT_VARIABLE _stub_result ERROR_VARIABLE _stub_error)
if (NOT _stub_result EQUAL 0)
  message(FATAL_ERROR "Compile-only Minecraft stubs failed: ${_stub_error}")
endif()
string(APPEND GRINCH_FABRIC_JAVA_CLASSPATH ":${_minecraft_classes}")
# compile only, for grinch.inject: Fabric Loader brings its own ASM
string(APPEND GRINCH_FABRIC_JAVA_CLASSPATH ":${CMAKE_SOURCE_DIR}/vendor/asm/asm-9.9.jar")

# ---- native library --------------------------------------------------------------------------
find_package(OpenGL REQUIRED)
if (TARGET OpenGL::OpenGL)
  set(GRINCH_GL_TARGET OpenGL::OpenGL)   # GLVND libOpenGL.so.0
else()
  set(GRINCH_GL_TARGET OpenGL::GL)
endif()

add_library(grinch_fabric_native SHARED
  native_startup.cpp
  ${CMAKE_SOURCE_DIR}/core/interop/mcapi.cpp
  ${CMAKE_SOURCE_DIR}/core/interop/activity.cpp
  ${CMAKE_SOURCE_DIR}/core/interop/activity_observer.cpp
  ${CMAKE_SOURCE_DIR}/internal/glfw_api.cpp
  ${CMAKE_SOURCE_DIR}/internal/glfw_input.cpp
  ${CMAKE_SOURCE_DIR}/internal/gl_hook.cpp
  ${CMAKE_SOURCE_DIR}/internal/menu.cpp
  ${CMAKE_SOURCE_DIR}/internal/blur.cpp)
target_compile_definitions(grinch_fabric_native PRIVATE GRINCH_FABRIC_STARTUP)
if (GRINCH_TRACE)
  target_sources(grinch_fabric_native PRIVATE ${CMAKE_SOURCE_DIR}/internal/trace.cpp)
  target_compile_definitions(grinch_fabric_native PRIVATE GRINCH_TRACE)
endif()
target_include_directories(grinch_fabric_native PRIVATE ${JNI_INCLUDE_DIRS})
target_link_libraries(grinch_fabric_native PRIVATE
  "$<LINK_LIBRARY:WHOLE_ARCHIVE,grinch_core>" grinch_theme imgui ${GRINCH_GL_TARGET}
  ${CMAKE_DL_LIBS} pthread)
# Symbols stay private to the library (no clashes with LWJGL's or Mesa's), and a stripped,
# self-contained .so is what ends up inside the JAR.
target_link_options(grinch_fabric_native PRIVATE -Wl,-Bsymbolic -Wl,--exclude-libs,ALL -Wl,--as-needed
  "-Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/exports.map")
set_target_properties(grinch_fabric_native PROPERTIES OUTPUT_NAME "grinch-fabric-native")

set(GRINCH_FABRIC_PACKAGE "${CMAKE_BINARY_DIR}/grinch-fabric-1.21.11.jar")
# the Windows library, built by windows/CMakeLists.txt; without it the JAR runs on Linux only
set(GRINCH_WINDOWS_NATIVE "" CACHE FILEPATH "grinch-fabric-native.dll to put into the JAR")
set(_windows_args "")
if (GRINCH_WINDOWS_NATIVE)
  file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/staging/native/windows-x86_64")
  set(_windows_copy COMMAND "${CMAKE_COMMAND}" -E copy "${GRINCH_WINDOWS_NATIVE}"
    "${CMAKE_CURRENT_BINARY_DIR}/staging/native/windows-x86_64/grinch-fabric-native.dll")
  set(_windows_args -C "${CMAKE_CURRENT_BINARY_DIR}/staging" native/windows-x86_64/grinch-fabric-native.dll)
endif()
set(GRINCH_FABRIC_CLASSES "${CMAKE_CURRENT_BINARY_DIR}/classes")
set(GRINCH_FABRIC_RESOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/resources")
set(GRINCH_FABRIC_STAGING "${CMAKE_CURRENT_BINARY_DIR}/staging")
set(GRINCH_FABRIC_NATIVE_RESOURCE "native/linux-x86_64/libgrinch-fabric-native.so")
if (CMAKE_BUILD_TYPE STREQUAL "Release")
  set(GRINCH_VARIANT release)
else()
  set(GRINCH_VARIANT debug)
endif()
set(GRINCH_FABRIC_GENERATED "${CMAKE_CURRENT_BINARY_DIR}/generated")
configure_file("${GRINCH_FABRIC_RESOURCE_DIR}/fabric.mod.json.in" "${GRINCH_FABRIC_GENERATED}/fabric.mod.json" @ONLY)
configure_file("${GRINCH_FABRIC_RESOURCE_DIR}/grinch-build.properties.in" "${GRINCH_FABRIC_GENERATED}/grinch-build.properties" @ONLY)
set(GRINCH_FABRIC_JAVA
  "${CMAKE_CURRENT_SOURCE_DIR}/java/grinch/fabric/BuildInfo.java"
  "${CMAKE_CURRENT_SOURCE_DIR}/java/grinch/fabric/GrinchPreLaunch.java"
  "${CMAKE_CURRENT_SOURCE_DIR}/java/grinch/fabric/Updater.java"
  "${CMAKE_CURRENT_SOURCE_DIR}/java/grinch/fabric/GrinchClient.java"
  "${CMAKE_CURRENT_SOURCE_DIR}/java/grinch/fabric/UpdateHelper.java"
  "${CMAKE_CURRENT_SOURCE_DIR}/java/grinch/fabric/InjectHooks.java"
  "${CMAKE_CURRENT_SOURCE_DIR}/java/grinch/fabric/Ambience.java"
  "${CMAKE_CURRENT_SOURCE_DIR}/java/grinch/inject/InjectAgent.java"
  "${CMAKE_CURRENT_SOURCE_DIR}/java/grinch/inject/GamePatcher.java"
  "${CMAKE_CURRENT_SOURCE_DIR}/java/grinch/fabric/mixin/GrinchCameraUpdateHook.java"
  "${CMAKE_CURRENT_SOURCE_DIR}/java/grinch/fabric/mixin/GrinchEntityHook.java"
  "${CMAKE_CURRENT_SOURCE_DIR}/java/grinch/fabric/mixin/GrinchBucketHook.java"
  "${CMAKE_CURRENT_SOURCE_DIR}/java/grinch/fabric/mixin/GrinchChatHook.java"
  "${CMAKE_CURRENT_SOURCE_DIR}/java/grinch/fabric/mixin/GrinchFlipFrameHook.java"
  "${CMAKE_CURRENT_SOURCE_DIR}/java/grinch/fabric/mixin/GrinchHurtCamHook.java"
  "${CMAKE_CURRENT_SOURCE_DIR}/java/grinch/fabric/mixin/GrinchFireHook.java"
  "${CMAKE_CURRENT_SOURCE_DIR}/java/grinch/fabric/mixin/GrinchParticleHook.java"
  "${CMAKE_CURRENT_SOURCE_DIR}/java/grinch/fabric/mixin/GrinchScreenHook.java"
  "${CMAKE_CURRENT_SOURCE_DIR}/java/grinch/fabric/mixin/GrinchHudHook.java"
  "${CMAKE_CURRENT_SOURCE_DIR}/java/grinch/fabric/mixin/GrinchItemHook.java"
  "${CMAKE_CURRENT_SOURCE_DIR}/java/grinch/fabric/mixin/GrinchLoadingHook.java"
  "${CMAKE_CURRENT_SOURCE_DIR}/java/grinch/fabric/mixin/GrinchPackHook.java"
  "${CMAKE_CURRENT_SOURCE_DIR}/java/grinch/fabric/mixin/GrinchTextHook.java"
  "${CMAKE_CURRENT_SOURCE_DIR}/java/grinch/fabric/mixin/GrinchFogHook.java"
  "${CMAKE_CURRENT_SOURCE_DIR}/java/grinch/fabric/mixin/GrinchSkyHook.java"
  "${CMAKE_CURRENT_SOURCE_DIR}/java/grinch/fabric/mixin/GrinchTimeHook.java"
  "${CMAKE_CURRENT_SOURCE_DIR}/java/grinch/fabric/mixin/GrinchClientCloseHook.java"
  "${ACTIVITY_JAVA}")

add_custom_command(
  OUTPUT "${GRINCH_FABRIC_PACKAGE}"
  COMMAND "${CMAKE_COMMAND}" -E make_directory "${GRINCH_FABRIC_CLASSES}"
    "${GRINCH_FABRIC_STAGING}/native/linux-x86_64"
  COMMAND "${GRINCH_ACTIVITY_JAVAC}" --release 21 -proc:none -encoding UTF-8
    -classpath "${GRINCH_FABRIC_JAVA_CLASSPATH}"
    -d "${GRINCH_FABRIC_CLASSES}" ${GRINCH_FABRIC_JAVA}
  COMMAND "${CMAKE_STRIP}" --strip-unneeded -o "${GRINCH_FABRIC_STAGING}/${GRINCH_FABRIC_NATIVE_RESOURCE}"
    "$<TARGET_FILE:grinch_fabric_native>"
  ${_windows_copy}
  COMMAND "${ACTIVITY_JAVA_BIN}/jar" --create --file "${GRINCH_FABRIC_PACKAGE}"
    --manifest "${GRINCH_FABRIC_RESOURCE_DIR}/agent.mf"
    -C "${GRINCH_FABRIC_CLASSES}" grinch
    -C "${GRINCH_FABRIC_GENERATED}" fabric.mod.json
    -C "${GRINCH_FABRIC_GENERATED}" grinch-build.properties
    -C "${GRINCH_FABRIC_RESOURCE_DIR}" grinch.fabric.mixins.json
    -C "${GRINCH_FABRIC_STAGING}" "${GRINCH_FABRIC_NATIVE_RESOURCE}" ${_windows_args}
  DEPENDS ${GRINCH_WINDOWS_NATIVE} "${GRINCH_FABRIC_RESOURCE_DIR}/agent.mf" grinch_fabric_native ${GRINCH_FABRIC_JAVA}
    "${GRINCH_FABRIC_GENERATED}/fabric.mod.json"
    "${GRINCH_FABRIC_GENERATED}/grinch-build.properties"
    "${GRINCH_FABRIC_RESOURCE_DIR}/grinch.fabric.mixins.json"
  COMMENT "Packaging Grinch for Minecraft Fabric 1.21.11"
  VERBATIM)
add_custom_target(grinch_fabric ALL DEPENDS "${GRINCH_FABRIC_PACKAGE}")
if (BUILD_TESTING)
  set(GRINCH_FABRIC_TEST_CLASSES "${CMAKE_CURRENT_BINARY_DIR}/test-classes")
  file(MAKE_DIRECTORY "${GRINCH_FABRIC_TEST_CLASSES}")
  add_custom_command(TARGET grinch_fabric POST_BUILD
    COMMAND "${GRINCH_ACTIVITY_JAVAC}" --release 21 -proc:none -encoding UTF-8
      -classpath "${GRINCH_FABRIC_CLASSES}:${GRINCH_FABRIC_JAVA_CLASSPATH}"
      -d "${GRINCH_FABRIC_TEST_CLASSES}" "${CMAKE_SOURCE_DIR}/tests/updater/UpdaterTest.java"
      "${CMAKE_SOURCE_DIR}/tests/inject/InjectHooksTest.java"
    VERBATIM)
endif()
if (BUILD_TESTING)
  add_test(NAME mixin_annotations COMMAND "${CMAKE_COMMAND}" "-DJAVAP=${ACTIVITY_JAVA_BIN}/javap"
    "-DCLASSES=${GRINCH_FABRIC_CLASSES}" -P "${CMAKE_SOURCE_DIR}/tests/check_mixins.cmake")
  add_test(NAME auto_update COMMAND "${CMAKE_COMMAND}" -E env "GRINCH_JAR=${GRINCH_FABRIC_PACKAGE}"
    "${ACTIVITY_JAVA_BIN}/java" -cp "${GRINCH_FABRIC_PACKAGE}:${GRINCH_FABRIC_TEST_CLASSES}:${GRINCH_FABRIC_JAVA_CLASSPATH}"
    grinch.fabric.UpdaterTest)
  add_test(NAME inject_hooks COMMAND "${ACTIVITY_JAVA_BIN}/java"
    -cp "${GRINCH_FABRIC_CLASSES}:${GRINCH_FABRIC_TEST_CLASSES}:${GRINCH_FABRIC_JAVA_CLASSPATH}"
    grinch.inject.InjectHooksTest "${GRINCH_FABRIC_CLASSES}/grinch/fabric/mixin")
endif()
