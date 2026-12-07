cmake_minimum_required(VERSION 3.22)

project(MitosisVST VERSION 0.1.0 LANGUAGES C CXX)

# Build identifier: date only (YYYY.MM.DD). The build scripts pass the current
# date on every configure so it never goes stale in the CMake cache.
if(NOT DEFINED MITOSIS_BUILD_ID OR MITOSIS_BUILD_ID STREQUAL "")
    string(TIMESTAMP _mitosis_build_date "%Y.%m.%d")
    set(MITOSIS_BUILD_ID "${_mitosis_build_date}" CACHE STRING "Build date")
endif()

# MSVC: link the C/C++ runtime statically (/MT) so the plugin does not depend
# on the VC++ Redistributable. This is also required for a single-file VST3.
if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

if(WIN32)
    enable_language(RC)
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# The VST3 manifest helper is a Windows binary when cross-compiling and cannot
# run on the build host. moduleinfo.json is optional metadata, so skip the step
# and ship a pre-generated copy instead.
set(MITOSIS_VST3_AUTO_MANIFEST TRUE)
if(CMAKE_CROSSCOMPILING)
    set(MITOSIS_VST3_AUTO_MANIFEST FALSE)
endif()


# -----------------------------------------------------------------------------
# Local build sysroot (this machine has no root access). The same paths are
# used by the previous AuroraEQ build. A normal system-wide install is used when
# the sysroot is absent.
# -----------------------------------------------------------------------------
if(UNIX AND NOT APPLE)
    set(MITOSIS_SYSROOT "/tmp/opencode/tools/sysroot/usr")
    if(EXISTS "${MITOSIS_SYSROOT}/include/freetype2/ft2build.h")
        include_directories("${MITOSIS_SYSROOT}/include/freetype2" "${MITOSIS_SYSROOT}/include")
        set(CMAKE_EXE_LINKER_FLAGS    "${CMAKE_EXE_LINKER_FLAGS} -L${MITOSIS_SYSROOT}/lib/x86_64-linux-gnu")
        set(CMAKE_SHARED_LINKER_FLAGS "${CMAKE_SHARED_LINKER_FLAGS} -L${MITOSIS_SYSROOT}/lib/x86_64-linux-gnu")
        set(CMAKE_MODULE_LINKER_FLAGS "${CMAKE_MODULE_LINKER_FLAGS} -L${MITOSIS_SYSROOT}/lib/x86_64-linux-gnu")
    endif()
endif()

# -----------------------------------------------------------------------------
# JUCE local patches (MinGW cross-build, WebView2, GCC 9 host toolchain).
# Le submodule pointe sur JUCE 8.0.15 amont ; le projet a besoin de quelques
# correctifs (juceaide hôte, MinGW, WebView2, Direct2D, HarfBuzz/GCC 9...).
# Le patch est appliqué une seule fois, de façon idempotente, pour qu'un clone
# frais du submodule compile sans manipulation manuelle.
set(MITOSIS_JUCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/JUCE")
set(MITOSIS_JUCE_PATCH "${CMAKE_CURRENT_SOURCE_DIR}/cmake/patches/juce-8.0.15-mitosis.patch")
if(EXISTS "${MITOSIS_JUCE_PATCH}" AND EXISTS "${MITOSIS_JUCE_DIR}/.git")
    execute_process(
        COMMAND git -C "${MITOSIS_JUCE_DIR}" apply --reverse --check "${MITOSIS_JUCE_PATCH}"
        RESULT_VARIABLE _mitosis_juce_patch_already OUTPUT_QUIET ERROR_QUIET)
    if(NOT _mitosis_juce_patch_already EQUAL 0)
        execute_process(
            COMMAND git -C "${MITOSIS_JUCE_DIR}" apply "${MITOSIS_JUCE_PATCH}"
            RESULT_VARIABLE _mitosis_juce_patch_result)
        if(NOT _mitosis_juce_patch_result EQUAL 0)
            message(FATAL_ERROR "Impossible d'appliquer le patch JUCE (cmake/patches/juce-8.0.15-mitosis.patch)")
        endif()
        message(STATUS "Applied JUCE 8.0.15 local patches")
    endif()
endif()

# Release size: allow the linker to drop unused functions/data (JUCE and the
# VST3 SDK contain a lot of optional code paths).
if(MINGW)
    add_compile_options(-ffunction-sections -fdata-sections)
    add_link_options(-Wl,--gc-sections)
endif()

add_subdirectory(JUCE)

# -----------------------------------------------------------------------------
# UI resources
# -----------------------------------------------------------------------------
set(MITOSIS_UI_DIR "${CMAKE_CURRENT_SOURCE_DIR}/Resources/ui")
set(MITOSIS_UI_ZIP "${CMAKE_CURRENT_BINARY_DIR}/mitosis-ui.zip")

# The UI is embedded as a zip so the plugin is a single self-contained file.
# Regenerate the archive when an asset changes by re-running CMake.
file(GLOB_RECURSE MITOSIS_UI_FILES CONFIGURE_DEPENDS
     "${MITOSIS_UI_DIR}/*")
list(FILTER MITOSIS_UI_FILES EXCLUDE REGEX "/fonts/fonts-raw\\.css$")

find_package(Python3 COMPONENTS Interpreter REQUIRED)
execute_process(
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/make_ui_zip.py"
            "${MITOSIS_UI_DIR}" "${MITOSIS_UI_ZIP}"
    RESULT_VARIABLE MITOSIS_ZIP_RESULT)
if(NOT MITOSIS_ZIP_RESULT EQUAL 0)
    message(FATAL_ERROR "Unable to create ${MITOSIS_UI_ZIP}")
endif()

juce_add_binary_data(MitosisResources SOURCES
    "${MITOSIS_UI_ZIP}"
    "${MITOSIS_UI_DIR}/wavetables.bin")

# -----------------------------------------------------------------------------
# Plugin
# -----------------------------------------------------------------------------
set(MITOSIS_COMPANY "Pierco")

juce_add_plugin(Mitosis
    COMPANY_NAME              "${MITOSIS_COMPANY}"
    BUNDLE_ID                 "com.mitosisaudio.mitosis"
    PLUGIN_MANUFACTURER_CODE  Mito
    PLUGIN_CODE               Mts1
    FORMATS                   VST3 Standalone
    PRODUCT_NAME              "MITOSIS"
    DESCRIPTION               "Genetic wavetable synthesizer with a live breeder"
    IS_SYNTH                  TRUE
    NEEDS_MIDI_INPUT          TRUE
    NEEDS_MIDI_OUTPUT         FALSE
    IS_MIDI_EFFECT            FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    COPY_PLUGIN_AFTER_BUILD   FALSE
    PLUGIN_CATEGORY           "Instrument"
    VST3_CATEGORIES           "Instrument Synth"
    VST3_AUTO_MANIFEST        ${MITOSIS_VST3_AUTO_MANIFEST}
    ICON_BIG                  "${CMAKE_CURRENT_SOURCE_DIR}/Resources/icons/MITOSIS-icon-1024.png"
    ICON_SMALL                "${CMAKE_CURRENT_SOURCE_DIR}/Resources/icons/MITOSIS-icon-48.png")

target_compile_definitions(Mitosis PUBLIC
    JUCE_WEB_BROWSER=1
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0
    JUCE_STRICT_REFCOUNTEDPOINTER=1
    JUCE_VST3_EMULATE_MIDI_CC_WITH_PARAMETERS=0
    MITOSIS_VERSION="${PROJECT_VERSION}"
    MITOSIS_BUILD_ID="${MITOSIS_BUILD_ID}"
    MITOSIS_COMPANY="${MITOSIS_COMPANY}"
    MITOSIS_UI_DIR="${MITOSIS_UI_DIR}")

target_compile_options(Mitosis PRIVATE
    $<$<CXX_COMPILER_ID:GNU>:-Wno-missing-field-initializers>)

if(WIN32)
    # WebView2 (Edge) backend on Windows 10/11. The SDK headers live in
    # ThirdParty/WebView2.
    set(MITOSIS_WEBVIEW2_DIR "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/WebView2")
    target_compile_definitions(Mitosis PUBLIC
        JUCE_USE_WIN_WEBVIEW2=1
        # The Windows Media SDK header (wmsdk.h) is missing from MinGW-w64;
        # the plugin only needs WAV/AIFF/FLAC/MP3/Ogg decoding.
        JUCE_USE_WINDOWS_MEDIA_FORMAT=0)
    if(MINGW)
        target_include_directories(Mitosis PRIVATE "${MITOSIS_WEBVIEW2_DIR}/include")
        # MinGW lacks a few recent Windows headers; WinCompat supplies the
        # missing Direct2D GUID. Never compile these with MSVC (duplicates).
        target_include_directories(Mitosis PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/win-sdk/include")
        target_sources(Mitosis PRIVATE Source/WinCompat.cpp)
    else()
        # MSVC: use the pristine WebView2 SDK headers (the ThirdParty copy is
        # patched for MinGW and redefines Microsoft::WRL helpers).
        set(MITOSIS_WEBVIEW2_INCLUDE_MSVC "${MITOSIS_WEBVIEW2_DIR}/include-msvc")
        if(NOT EXISTS "${MITOSIS_WEBVIEW2_INCLUDE_MSVC}/WebView2.h")
            message(FATAL_ERROR "Headers WebView2 MSVC manquants dans ${MITOSIS_WEBVIEW2_INCLUDE_MSVC}")
        endif()
        target_include_directories(Mitosis PRIVATE "${MITOSIS_WEBVIEW2_INCLUDE_MSVC}")

        # MSVC: link the loader statically -> self-contained plugin, no DLL.
        set(MITOSIS_WEBVIEW2_STATIC_LIB "${MITOSIS_WEBVIEW2_DIR}/x64/WebView2LoaderStatic.lib")
        if(NOT EXISTS "${MITOSIS_WEBVIEW2_STATIC_LIB}")
            message(FATAL_ERROR "WebView2LoaderStatic.lib manquant dans ${MITOSIS_WEBVIEW2_DIR}/x64")
        endif()
        target_compile_definitions(Mitosis PUBLIC JUCE_USE_WIN_WEBVIEW2_WITH_STATIC_LINKING=1)
        target_link_libraries(Mitosis PRIVATE "${MITOSIS_WEBVIEW2_STATIC_LIB}")
    endif()
endif()

target_sources(Mitosis PRIVATE
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp
    Source/dsp/Voice.cpp
    Source/dsp/MasterFx.cpp
    Source/dsp/SynthEngine.cpp
    Source/dsp/Spec.cpp
    Source/dsp/Performance.cpp)

target_include_directories(Mitosis PRIVATE Source)

target_link_libraries(Mitosis
    PRIVATE
        MitosisResources
        juce::juce_audio_utils
        juce::juce_dsp
        juce::juce_gui_extra
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags)

# GTK is needed by juce_gui_extra's WebBrowserComponent on Linux. The headers
# live in the local sysroot on this machine; a normal system install is found
# through the same pkg-config module.
if(UNIX AND NOT APPLE)
find_package(PkgConfig REQUIRED)
pkg_check_modules(MITOSIS_FREETYPE REQUIRED freetype2)
target_include_directories(Mitosis PRIVATE ${MITOSIS_FREETYPE_INCLUDE_DIRS})
target_link_directories(Mitosis PRIVATE ${MITOSIS_FREETYPE_LIBRARY_DIRS})
target_link_libraries(Mitosis PRIVATE ${MITOSIS_FREETYPE_LIBRARIES})

pkg_check_modules(MITOSIS_FONTCONFIG REQUIRED fontconfig)
target_include_directories(Mitosis PRIVATE ${MITOSIS_FONTCONFIG_INCLUDE_DIRS})
target_link_directories(Mitosis PRIVATE ${MITOSIS_FONTCONFIG_LIBRARY_DIRS})
target_link_libraries(Mitosis PRIVATE ${MITOSIS_FONTCONFIG_LIBRARIES})

pkg_check_modules(MITOSIS_GTK3 REQUIRED gtk+-x11-3.0)
target_include_directories(Mitosis PRIVATE ${MITOSIS_GTK3_INCLUDE_DIRS})
target_link_directories(Mitosis PRIVATE ${MITOSIS_GTK3_LIBRARY_DIRS})
target_link_libraries(Mitosis PRIVATE ${MITOSIS_GTK3_LIBRARIES})

# WebKitGTK headers are required to compile juce_gui_extra's Linux backend.
# The library itself is loaded with dlopen by JUCE, so only the headers are
# added here.
pkg_check_modules(MITOSIS_WEBKIT QUIET webkit2gtk-4.1)
if(NOT MITOSIS_WEBKIT_FOUND)
    pkg_check_modules(MITOSIS_WEBKIT REQUIRED webkit2gtk-4.0)
endif()
target_include_directories(Mitosis PRIVATE ${MITOSIS_WEBKIT_INCLUDE_DIRS})

endif()

# -----------------------------------------------------------------------------
# Windows: WebView2 loader DLL + pre-generated VST3 moduleinfo.json.
# The WebView2 runtime itself is provided by Windows 10/11.
# -----------------------------------------------------------------------------
if(WIN32)
    configure_file("${CMAKE_CURRENT_SOURCE_DIR}/cmake/moduleinfo.json.in"
                   "${CMAKE_CURRENT_BINARY_DIR}/moduleinfo.json" @ONLY)

    if(MINGW)
        add_custom_command(TARGET Mitosis_VST3 POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:Mitosis_VST3>"
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                    "${MITOSIS_WEBVIEW2_DIR}/x64/WebView2Loader.dll"
                    "$<TARGET_FILE_DIR:Mitosis_VST3>/WebView2Loader.dll"
            COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:Mitosis_VST3>/../Resources"
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                    "${CMAKE_CURRENT_BINARY_DIR}/moduleinfo.json"
                    "$<TARGET_FILE_DIR:Mitosis_VST3>/../Resources/moduleinfo.json"
            VERBATIM)

        # MinGW does not honour the MSVC #pragma comment(lib, ...) autolinking,
        # so list the Windows system libraries explicitly.
        target_link_libraries(Mitosis PRIVATE
            kernel32 user32 gdi32 advapi32 shell32 shlwapi
            ole32 oleaut32 uuid comctl32 imm32 oleacc uxtheme dwmapi
            winmm wininet winhttp ws2_32 version iphlpapi crypt32
            shcore d2d1 dwrite dxgi d3d11 dcomp sapi dbghelp ksuser)
    else()
        add_custom_command(TARGET Mitosis_VST3 POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:Mitosis_VST3>/../Resources"
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                    "${CMAKE_CURRENT_BINARY_DIR}/moduleinfo.json"
                    "$<TARGET_FILE_DIR:Mitosis_VST3>/../Resources/moduleinfo.json"
            VERBATIM)
    endif()

    # Embed the Common Controls v6 manifest so TaskDialogIndirect resolves.
    if(MINGW)
        # MinGW does not generate a manifest: embed ours via the resource file.
        set(MITOSIS_MANIFEST "${CMAKE_CURRENT_SOURCE_DIR}/Resources/win/MITOSIS.manifest")
        configure_file("${CMAKE_CURRENT_SOURCE_DIR}/Resources/win/MITOSIS.rc.in"
                       "${CMAKE_CURRENT_BINARY_DIR}/MITOSIS.rc" @ONLY)
        target_sources(Mitosis_VST3 PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/MITOSIS.rc")
        target_sources(Mitosis_Standalone PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/MITOSIS.rc")
    else()
        # MSVC: let the linker generate the manifest, and add the Common
        # Controls dependency with a linker pragma (no duplicate resource).
        target_sources(Mitosis PRIVATE Source/WinManifest.cpp)
    endif()

    if(MINGW)
        add_custom_command(TARGET Mitosis_Standalone POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                    "${MITOSIS_WEBVIEW2_DIR}/x64/WebView2Loader.dll"
                    "$<TARGET_FILE_DIR:Mitosis_Standalone>/WebView2Loader.dll"
            VERBATIM)
    endif()
endif()

# -----------------------------------------------------------------------------
# VST3 host test: loads the built bundle exactly like a DAW and checks the
# host-MIDI signal path (no editor needed).
# -----------------------------------------------------------------------------
juce_add_console_app(MitosisHostTest PRODUCT_NAME "MitosisHostTest")

target_sources(MitosisHostTest PRIVATE Tests/Vst3HostTest.cpp)

target_compile_definitions(MitosisHostTest PRIVATE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_PLUGINHOST_VST3=1
    JUCE_STANDALONE_APPLICATION=1)

target_link_libraries(MitosisHostTest PRIVATE
    juce::juce_audio_utils
    juce::juce_audio_processors
    juce::juce_recommended_config_flags)

add_dependencies(MitosisHostTest Mitosis_VST3)

# -----------------------------------------------------------------------------
# Native host-MIDI performance engine test (no VST host, no editor).
# -----------------------------------------------------------------------------
juce_add_console_app(MitosisEngineHostTest PRODUCT_NAME "MitosisEngineHostTest")

target_sources(MitosisEngineHostTest PRIVATE
    Tests/EngineHostMidiTest.cpp
    Source/dsp/SynthEngine.cpp
    Source/dsp/Voice.cpp
    Source/dsp/MasterFx.cpp
    Source/dsp/Spec.cpp
    Source/dsp/Performance.cpp)
target_include_directories(MitosisEngineHostTest PRIVATE Source)

target_compile_definitions(MitosisEngineHostTest PRIVATE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_STANDALONE_APPLICATION=1
    MITOSIS_UI_DIR="${MITOSIS_UI_DIR}")

target_link_libraries(MitosisEngineHostTest PRIVATE
    juce::juce_audio_utils
    juce::juce_dsp
    juce::juce_recommended_config_flags)
