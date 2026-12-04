#!/usr/bin/env bash
# Cross-compile MITOSIS for Windows x86_64 (VST3 + Standalone) from Linux,
# using the MinGW-w64 toolchain in /tmp/opencode/tools/mingw.
#
# Output:
#   build-win/Mitosis_artefacts/Release/VST3/MITOSIS.vst3
#   build-win/Mitosis_artefacts/Release/Standalone/MITOSIS.exe
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BUILD_DIR="${ROOT}/build-win"
MINGW_PREFIX="${MINGW_PREFIX:-/tmp/opencode/tools/mingw/usr}"
MITOSIS_BUILD_ID="$(date +%Y.%m.%d)"

# JUCE's Windows icon post-build calls the Windows `attrib` command. During
# cross-compilation we only need the .ico resource; provide a no-op shim.
mkdir -p "${BUILD_DIR}/host-tools"
printf '#!/bin/sh\nexit 0\n' > "${BUILD_DIR}/host-tools/attrib"
chmod +x "${BUILD_DIR}/host-tools/attrib"
export PATH="${BUILD_DIR}/host-tools:${PATH}"

CMAKE_BIN="$(command -v cmake || true)"
if [ -z "${CMAKE_BIN}" ] && [ -x "/tmp/opencode/tools/cmake-3.29.6-linux-x86_64/bin/cmake" ]; then
    CMAKE_BIN="/tmp/opencode/tools/cmake-3.29.6-linux-x86_64/bin/cmake"
fi
if [ -z "${CMAKE_BIN}" ]; then
    echo "cmake introuvable (>= 3.22 requis)" >&2
    exit 1
fi
if [ ! -x "${MINGW_PREFIX}/bin/x86_64-w64-mingw32-g++" ]; then
    echo "toolchain MinGW introuvable dans ${MINGW_PREFIX}" >&2
    exit 1
fi

# JUCE builds its `juceaide` helper with the *host* compiler even when
# cross-compiling. The host has no system-wide freetype/fontconfig/gtk, so
# point the host compiler at the local Linux sysroot (same as build.sh).
# These variables are scoped to the configure step only: exporting them for the
# MinGW build would make the cross compiler pick up Linux glibc headers.
SYSROOT="${SYSROOT:-/tmp/opencode/tools/sysroot}"
export MITOSIS_HOST_SYSROOT="${SYSROOT}"
CONFIG_ENV=()
if [ -d "${SYSROOT}/usr/include/freetype2" ]; then
    CONFIG_ENV=(
        "MITOSIS_HOST_SYSROOT=${SYSROOT}"
        "CPATH=${SYSROOT}/usr/include/freetype2:${SYSROOT}/usr/include"
        "CPLUS_INCLUDE_PATH=${SYSROOT}/usr/include/freetype2:${SYSROOT}/usr/include"
        "LIBRARY_PATH=${SYSROOT}/usr/lib/x86_64-linux-gnu"
        "PKG_CONFIG_PATH=${SYSROOT}/usr/lib/x86_64-linux-gnu/pkgconfig:${SYSROOT}/usr/share/pkgconfig"
        "PKG_CONFIG_SYSROOT_DIR=${SYSROOT}"
    )
fi

CCACHE_BIN="$(command -v ccache || true)"
LAUNCHER=()
if [ -n "${CCACHE_BIN}" ]; then
    LAUNCHER=(-DCMAKE_C_COMPILER_LAUNCHER="${CCACHE_BIN}"
              -DCMAKE_CXX_COMPILER_LAUNCHER="${CCACHE_BIN}")
fi

env "${CONFIG_ENV[@]}" "${CMAKE_BIN}" -S "${ROOT}" -B "${BUILD_DIR}" \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_TOOLCHAIN_FILE="${ROOT}/Toolchain-Windows-MinGW.cmake" \
    -DMINGW_PREFIX="${MINGW_PREFIX}" \
    -DMITOSIS_BUILD_ID="${MITOSIS_BUILD_ID}" "${LAUNCHER[@]}"

"${CMAKE_BIN}" -S "${ROOT}" -B "${BUILD_DIR}" \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_TOOLCHAIN_FILE="${ROOT}/Toolchain-Windows-MinGW.cmake" \
    -DMINGW_PREFIX="${MINGW_PREFIX}" \
    -DMITOSIS_BUILD_ID="${MITOSIS_BUILD_ID}" "${LAUNCHER[@]}"

"${CMAKE_BIN}" --build "${BUILD_DIR}" -j"${JOBS:-8}" \
    --target Mitosis_VST3 Mitosis_Standalone

VST3="${BUILD_DIR}/Mitosis_artefacts/Release/VST3/MITOSIS.vst3"
EXE="${BUILD_DIR}/Mitosis_artefacts/Release/Standalone/MITOSIS.exe"
VST3_BINARY="${VST3}/Contents/x86_64-win/MITOSIS.vst3"

# Strip the release binaries: symbols/debug info account for several MB.
STRIP_BIN="${MINGW_PREFIX}/bin/x86_64-w64-mingw32-strip"
if [ -x "${STRIP_BIN}" ]; then
    "${STRIP_BIN}" --strip-unneeded "${EXE}" "${VST3_BINARY}" || true
fi

echo
echo "VST3       : ${VST3}"
echo "Standalone : ${EXE}"
echo "WebView2Loader.dll est copié à côté du plugin et du standalone."
