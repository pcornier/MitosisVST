#!/usr/bin/env bash
# Build MITOSIS (Linux). A normal system install of the dependencies is used
# when present; the local sysroot created on this machine is also supported.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BUILD_DIR="${ROOT}/build"
SYSROOT="/tmp/opencode/tools/sysroot"

CMAKE_BIN="$(command -v cmake || true)"
if [ -z "${CMAKE_BIN}" ] && [ -x "/tmp/opencode/tools/cmake-3.29.6-linux-x86_64/bin/cmake" ]; then
    CMAKE_BIN="/tmp/opencode/tools/cmake-3.29.6-linux-x86_64/bin/cmake"
fi
if [ -z "${CMAKE_BIN}" ]; then
    echo "cmake introuvable (>= 3.22 requis)" >&2
    exit 1
fi

if [ -d "${SYSROOT}/usr/include/gtk-3.0" ]; then
    export PKG_CONFIG_PATH="${SYSROOT}/usr/lib/x86_64-linux-gnu/pkgconfig:${SYSROOT}/usr/share/pkgconfig${PKG_CONFIG_PATH:+:${PKG_CONFIG_PATH}}"
    export PKG_CONFIG_SYSROOT_DIR="${SYSROOT}"
    export CXXFLAGS="-std=c++17 -I${SYSROOT}/usr/include/freetype2 -I${SYSROOT}/usr/include ${CXXFLAGS:-}"
    export CFLAGS="-I${SYSROOT}/usr/include/freetype2 -I${SYSROOT}/usr/include ${CFLAGS:-}"
    export LDFLAGS="/lib/x86_64-linux-gnu/libfreetype.so.6 /lib/x86_64-linux-gnu/libfontconfig.so.1 ${LDFLAGS:-}"
fi

CCACHE_BIN="$(command -v ccache || true)"
LAUNCHER=()
if [ -n "${CCACHE_BIN}" ]; then
    LAUNCHER=(-DCMAKE_C_COMPILER_LAUNCHER="${CCACHE_BIN}"
              -DCMAKE_CXX_COMPILER_LAUNCHER="${CCACHE_BIN}")
fi

"${CMAKE_BIN}" -S "${ROOT}" -B "${BUILD_DIR}" -DCMAKE_BUILD_TYPE=Release -DMITOSIS_BUILD_ID="$(date +%Y.%m.%d)" "${LAUNCHER[@]}"
"${CMAKE_BIN}" --build "${BUILD_DIR}" -j"${JOBS:-8}" \
    --target Mitosis_VST3 Mitosis_Standalone MitosisHostTest MitosisEngineHostTest

echo
echo "VST3       : ${BUILD_DIR}/Mitosis_artefacts/Release/VST3/MITOSIS.vst3"
echo "Standalone : ${BUILD_DIR}/Mitosis_artefacts/Release/Standalone/MITOSIS"
echo "Test hôte  : ${BUILD_DIR}/MitosisHostTest_artefacts/Release/MitosisHostTest"
