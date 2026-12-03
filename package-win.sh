#!/usr/bin/env bash
# Package the cross-compiled Windows build into a single zip.
#
# Output: build-win/MITOSIS-Windows-x64.zip
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BUILD_DIR="${ROOT}/build-win"
VST3="${BUILD_DIR}/Mitosis_artefacts/Release/VST3/MITOSIS.vst3"
EXE_DIR="${BUILD_DIR}/Mitosis_artefacts/Release/Standalone"
DIST="${BUILD_DIR}/dist"
ZIP="${BUILD_DIR}/MITOSIS-Windows-x64.zip"

if [ ! -f "${EXE_DIR}/MITOSIS.exe" ]; then
    echo "MITOSIS.exe introuvable : lance d'abord ./build-win.sh" >&2
    exit 1
fi
if [ ! -d "${VST3}" ]; then
    echo "MITOSIS.vst3 introuvable : lance d'abord ./build-win.sh" >&2
    exit 1
fi

rm -rf "${DIST}"
mkdir -p "${DIST}/Standalone"

cp -r "${VST3}" "${DIST}/"
cp "${EXE_DIR}/MITOSIS.exe" "${DIST}/Standalone/"
cp "${EXE_DIR}/WebView2Loader.dll" "${DIST}/Standalone/"

cat > "${DIST}/README-Windows.txt" <<'EOF'
MITOSIS - Windows x64
=====================

Contenu
-------
  MITOSIS.vst3/            Plugin VST3 (copier dans le dossier VST3 du systeme)
  Standalone/MITOSIS.exe   Application standalone
  Standalone/WebView2Loader.dll

Prerequis
---------
  - Windows 10 ou 11 en 64 bits.
  - Le runtime Microsoft Edge WebView2 (fourni avec Windows 10/11 recents).
    Sinon, installer le "Microsoft Edge WebView2 Runtime" depuis Microsoft.
  - WebView2Loader.dll doit rester a cote de MITOSIS.exe et dans
    MITOSIS.vst3\Contents\x86_64-win\.

Installation du VST3
--------------------
  Copier le dossier MITOSIS.vst3 dans :
    C:\Program Files\Common Files\VST3
  (ou dans le dossier VST3 de votre DAW).

Standalone
----------
  Lancer Standalone\MITOSIS.exe.

Limitations connues
-------------------
  - Le decodage WMA/WMV n'est pas disponible (les formats WAV, AIFF, FLAC,
    MP3 et OGG le sont).
  - Build cross-compile depuis Linux avec MinGW-w64 : compilation et packaging
    valides, mais pas encore teste dans un DAW sur une vraie machine Windows.
EOF

rm -f "${ZIP}"
python3 - "${DIST}" "${ZIP}" <<'PY'
import os, sys, zipfile
src, dst = sys.argv[1], sys.argv[2]
with zipfile.ZipFile(dst, "w", zipfile.ZIP_DEFLATED) as z:
    for root, dirs, files in os.walk(src):
        for f in files:
            p = os.path.join(root, f)
            z.write(p, os.path.relpath(p, src))
print(dst)
PY

echo
echo "Paquet : ${ZIP}"
ls -lh "${ZIP}"
