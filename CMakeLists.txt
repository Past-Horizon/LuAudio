cmake_minimum_required(VERSION 3.22.1)

if (POLICY CMP0141)
  cmake_policy(SET CMP0141 NEW)
  set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT "$<IF:$<AND:$<C_COMPILER_ID:MSVC>,$<CXX_COMPILER_ID:MSVC>>,$<$<CONFIG:Debug,RelWithDebInfo>:EditAndContinue>,$<$<CONFIG:Debug,RelWithDebInfo>:ProgramDatabase>>")
endif()

project ("LuAudio")

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/LuAudioPlugin.cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/Sources.cmake")

set(BUILD_SHARED_LIBS OFF CACHE BOOL "Build vendored audio libraries as static libraries" FORCE)
set(INSTALL_DOCS OFF CACHE BOOL "Disable vendored audio library documentation" FORCE)
set(INSTALL_PKG_CONFIG_MODULE OFF CACHE BOOL "Disable vendored pkg-config files" FORCE)
set(INSTALL_CMAKE_PACKAGE_MODULE OFF CACHE BOOL "Disable vendored CMake package files" FORCE)
add_subdirectory("${PROJECT_SOURCE_DIR}/third_party/Ogg" "${CMAKE_CURRENT_BINARY_DIR}/ogg-build" EXCLUDE_FROM_ALL)
add_subdirectory("${PROJECT_SOURCE_DIR}/third_party/Vorbis" "${CMAKE_CURRENT_BINARY_DIR}/vorbis-build" EXCLUDE_FROM_ALL)

if (UNIX AND NOT APPLE AND NOT ANDROID)
    set_target_properties(ogg vorbis vorbisenc vorbisfile
        PROPERTIES POSITION_INDEPENDENT_CODE ON
    )
endif()

add_library(LuAudioPluginContracts INTERFACE)
target_include_directories(LuAudioPluginContracts INTERFACE
    "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/sdk/include>"
    "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>"
)
set_target_properties(LuAudioPluginContracts PROPERTIES
    EXPORT_NAME PluginContracts)

add_library(LuAudioPluginSDK INTERFACE)
target_link_libraries(LuAudioPluginSDK INTERFACE LuAudioPluginContracts)
target_include_directories(LuAudioPluginSDK INTERFACE
    "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/sdk/include>"
    "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>"
)
set_target_properties(LuAudioPluginSDK PROPERTIES
    EXPORT_NAME PluginSDK)

add_library(LuAudio::PluginContracts ALIAS LuAudioPluginContracts)
add_library(LuAudio::PluginSDK ALIAS LuAudioPluginSDK)

add_library(LuAudioCore SHARED ${LUAUDIO_CORE_SOURCES})

set_target_properties(LuAudioCore PROPERTIES
    OUTPUT_NAME "AudioCore"
)

if (WIN32)
    set_target_properties(LuAudioCore PROPERTIES
        WINDOWS_EXPORT_ALL_SYMBOLS ON
    )
endif()

target_include_directories(LuAudioCore PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/sdk/include"
)
target_link_libraries(LuAudioCore PRIVATE
    Vorbis::vorbis
    Vorbis::vorbisenc
    Vorbis::vorbisfile
)

if (CMAKE_VERSION VERSION_GREATER 3.12)
    set_property(TARGET LuAudioCore PROPERTY CXX_STANDARD 20)
endif()

add_library(LuAudioPluginHost SHARED
    ${LUAUDIO_PLUGIN_HOST_SOURCES}
)

target_include_directories(LuAudioPluginHost PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
)
target_link_libraries(LuAudioPluginHost PUBLIC LuAudioPluginContracts)
target_link_libraries(LuAudioPluginHost PRIVATE LuAudioCore)
target_compile_features(LuAudioPluginHost PRIVATE cxx_std_20)

if (WIN32)
    set_target_properties(LuAudioPluginHost PROPERTIES
        OUTPUT_NAME "PluginHost"
        WINDOWS_EXPORT_ALL_SYMBOLS ON
    )
endif()

if (WIN32)
    add_library(LuAudioWindowsProvider SHARED
        ${LUAUDIO_WINDOWS_PROVIDER_SOURCES}
    )
    target_include_directories(LuAudioWindowsProvider PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
    )
    target_link_libraries(LuAudioWindowsProvider PRIVATE
        LuAudioCore ole32 avrt mfplat mfreadwrite mfuuid
    )
    target_compile_features(LuAudioWindowsProvider PRIVATE cxx_std_20)
    set_target_properties(LuAudioWindowsProvider PROPERTIES
        OUTPUT_NAME "WPluginProvider"
        WINDOWS_EXPORT_ALL_SYMBOLS ON
    )

    add_library(LuAudio INTERFACE)
    target_link_libraries(LuAudio INTERFACE LuAudioCore LuAudioWindowsProvider)
    add_library(LuAudio::Core ALIAS LuAudioCore)
    add_library(LuAudio::PluginHost ALIAS LuAudioPluginHost)
    add_library(LuAudio::WindowsProvider ALIAS LuAudioWindowsProvider)
endif()

if (UNIX AND NOT APPLE AND NOT ANDROID)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(PIPEWIRE REQUIRED IMPORTED_TARGET libpipewire-0.3)
    pkg_check_modules(GSTREAMER REQUIRED IMPORTED_TARGET gstreamer-1.0)
    pkg_check_modules(GSTREAMER_BASE REQUIRED IMPORTED_TARGET gstreamer-base-1.0)
    pkg_check_modules(GSTREAMER_APP REQUIRED IMPORTED_TARGET gstreamer-app-1.0)
    pkg_check_modules(GSTREAMER_PBUTILS REQUIRED IMPORTED_TARGET gstreamer-pbutils-1.0)

    add_library(LuAudioLinuxProvider SHARED
        ${LUAUDIO_LINUX_PROVIDER_SOURCES}
    )
    target_include_directories(LuAudioLinuxProvider PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
    )
    target_link_libraries(LuAudioLinuxProvider PRIVATE
        LuAudioCore PkgConfig::PIPEWIRE PkgConfig::GSTREAMER PkgConfig::GSTREAMER_BASE
        PkgConfig::GSTREAMER_APP PkgConfig::GSTREAMER_PBUTILS ${CMAKE_DL_LIBS}
    )
    target_compile_features(LuAudioLinuxProvider PRIVATE cxx_std_20)
    set_target_properties(LuAudioLinuxProvider PROPERTIES
        OUTPUT_NAME "LPluginProvider"
    )

    add_library(LuAudio INTERFACE)
    target_link_libraries(LuAudio INTERFACE LuAudioCore LuAudioLinuxProvider)
    add_library(LuAudio::Core ALIAS LuAudioCore)
    add_library(LuAudio::PluginHost ALIAS LuAudioPluginHost)
    add_library(LuAudio::LinuxProvider ALIAS LuAudioLinuxProvider)
endif()

if (ANDROID)
    add_subdirectory("${PROJECT_SOURCE_DIR}/third_party/Oboe" "${CMAKE_CURRENT_BINARY_DIR}/oboe-build")

    add_library(LuAudioAndroidProvider SHARED
        ${LUAUDIO_ANDROID_PROVIDER_SOURCES}
    )

    target_include_directories(LuAudioAndroidProvider PUBLIC
        "${PROJECT_SOURCE_DIR}/include"
    )
    target_include_directories(LuAudioAndroidProvider PRIVATE
        "${PROJECT_SOURCE_DIR}/third_party/Oboe/include"
    )
    target_link_libraries(LuAudioAndroidProvider PRIVATE LuAudioCore oboe mediandk android)
    target_compile_features(LuAudioAndroidProvider PRIVATE cxx_std_20)

    add_library(LuAudioOboe ALIAS LuAudioAndroidProvider)
    add_library(LuAudio INTERFACE)
    target_link_libraries(LuAudio INTERFACE LuAudioCore LuAudioAndroidProvider)
    add_library(LuAudio::Core ALIAS LuAudioCore)
    add_library(LuAudio::PluginHost ALIAS LuAudioPluginHost)
    add_library(LuAudio::AndroidProvider ALIAS LuAudioAndroidProvider)
endif()

option(LUAUDIO_ANDROID_TESTS "Build the Android test runner" OFF)
set(LUAUDIO_ANDROID_TEST_SOURCE "" CACHE FILEPATH "Android app JNI source")
if (ANDROID AND LUAUDIO_ANDROID_TESTS)
    if (NOT LUAUDIO_ANDROID_TEST_SOURCE)
        message(FATAL_ERROR "LUAUDIO_ANDROID_TEST_SOURCE must point to the Android app JNI source")
    endif()
    add_library(native-lib SHARED "${LUAUDIO_ANDROID_TEST_SOURCE}")
    target_link_libraries(native-lib PRIVATE LuAudio)
    target_compile_features(native-lib PRIVATE cxx_std_20)
endif()

if (WIN32 OR ANDROID OR (UNIX AND NOT APPLE))
    add_executable(LuAudioGoldenDecoder ${LUAUDIO_GOLDEN_DECODER_SOURCES})
    target_link_libraries(LuAudioGoldenDecoder PRIVATE LuAudio)
    target_compile_features(LuAudioGoldenDecoder PRIVATE cxx_std_20)
endif()

option(LUAUDIO_BUILD_TESTS "Build LuAudio core tests" OFF)
if (LUAUDIO_BUILD_TESTS)
    enable_testing()

    add_executable(LuAudioTests
        tests/Core/StreamingAudioReaderTests.cpp
    )
    target_link_libraries(LuAudioTests PRIVATE LuAudioCore)
    target_compile_features(LuAudioTests PRIVATE cxx_std_20)

    add_test(NAME LuAudioTests COMMAND LuAudioTests)
    set_tests_properties(LuAudioTests PROPERTIES TIMEOUT 10)
endif()

install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/sdk/include/"
    DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")
install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/include/Automation/"
    DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/Automation")
install(FILES
    "${CMAKE_CURRENT_SOURCE_DIR}/cmake/LuAudioPlugin.cmake"
    DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/LuAudioPluginSDK")
install(TARGETS LuAudioPluginContracts LuAudioPluginSDK
    EXPORT LuAudioPluginSDKTargets)
install(EXPORT LuAudioPluginSDKTargets
    FILE LuAudioPluginSDKTargets.cmake
    NAMESPACE LuAudio::
    DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/LuAudioPluginSDK")

configure_package_config_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/cmake/LuAudioPluginSDKConfig.cmake.in"
    "${CMAKE_CURRENT_BINARY_DIR}/LuAudioPluginSDKConfig.cmake"
    INSTALL_DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/LuAudioPluginSDK")
install(FILES
    "${CMAKE_CURRENT_BINARY_DIR}/LuAudioPluginSDKConfig.cmake"
    DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/LuAudioPluginSDK")