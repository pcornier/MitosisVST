# Cross-compilation toolchain for building the Windows x86_64 VST3 and
# standalone on Linux.
#
# Usage:
#   cmake -S . -B build-win -DCMAKE_TOOLCHAIN_FILE=Toolchain-Windows-MinGW.cmake

set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR x86_64)

set(MINGW_PREFIX "/tmp/opencode/tools/mingw/usr" CACHE PATH "MinGW sysroot prefix")

set(CMAKE_C_COMPILER   "${MINGW_PREFIX}/bin/x86_64-w64-mingw32-gcc")
set(CMAKE_CXX_COMPILER "${MINGW_PREFIX}/bin/x86_64-w64-mingw32-g++")
set(CMAKE_RC_COMPILER  "${MINGW_PREFIX}/bin/x86_64-w64-mingw32-windres")
set(CMAKE_AR           "${MINGW_PREFIX}/bin/x86_64-w64-mingw32-ar")
set(CMAKE_RANLIB       "${MINGW_PREFIX}/bin/x86_64-w64-mingw32-ranlib")
set(CMAKE_STRIP        "${MINGW_PREFIX}/bin/x86_64-w64-mingw32-strip")

# Link every runtime statically so the binaries have no extra DLL dependencies
# (notably libwinpthread-1.dll and libstdc++-6.dll). WebView2Loader.dll is the
# only runtime DLL, and it is shipped next to the plugin/standalone.
set(CMAKE_SHARED_LINKER_FLAGS_INIT   "-static")
set(CMAKE_MODULE_LINKER_FLAGS_INIT   "-static")
set(CMAKE_EXE_LINKER_FLAGS_INIT      "-static")

# Target Windows 10 APIs (needed by the VST3 SDK and WebView2). NTDDI_WIN10_TH2
# or later is required for the Direct2D 1.3 sprite-batch interfaces used by
# JUCE 8.
set(CMAKE_C_FLAGS_INIT   "-D_WIN32_WINNT=0x0A00 -DNTDDI_VERSION=0x0A000006")
set(CMAKE_CXX_FLAGS_INIT "-D_WIN32_WINNT=0x0A00 -DNTDDI_VERSION=0x0A000006")

set(CMAKE_FIND_ROOT_PATH "${MINGW_PREFIX}/x86_64-w64-mingw32")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
