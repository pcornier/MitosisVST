# Build MITOSIS for Windows with MSVC (Build Tools).
# Produces a self-contained, single-file MITOSIS.vst3 (WebView2 loader linked
# statically) and a standalone executable, in dist-msvc/.
$ErrorActionPreference = "Stop"

$OriginalRoot = Split-Path -Parent $MyInvocation.MyCommand.Path
$Root = $OriginalRoot
$IsUnc = $Root.StartsWith("\\")

function Fail($msg) { Write-Host "ERREUR: $msg" -ForegroundColor Red; exit 1 }

# MSVC refuse les chemins UNC (\\wsl$\...) comme répertoire de travail.
# Quand le script est lancé depuis WSL, on copie le projet dans %TEMP% et on
# build là. Les artefacts sont recopiés dans le dossier d'origine à la fin.
if ($IsUnc) {
    $Work = Join-Path $env:TEMP "MitosisVST-msvc"
    Write-Host "Projet WSL détecté : copie vers $Work ..."
    New-Item -ItemType Directory -Force -Path $Work | Out-Null
    # Chemins complets : "/XD build" exclurait aussi JUCE/extras/Build !
    $ExcludeDirs = @(
        (Join-Path $OriginalRoot "build"),
        (Join-Path $OriginalRoot "build-win"),
        (Join-Path $OriginalRoot "build-msvc"),
        (Join-Path $OriginalRoot "dist-msvc"),
        (Join-Path $OriginalRoot ".git")
    )
    & robocopy $OriginalRoot $Work /E /XD $ExcludeDirs /XF .git /NFL /NDL /NJH /NJS /NP | Out-Null
    if ($LASTEXITCODE -ge 8) { Fail "échec de la copie du projet (robocopy $LASTEXITCODE)." }
    $Root = $Work
}

$Build = Join-Path $Root "build-msvc"
$Dist  = Join-Path $Root "dist-msvc"
$BuildId = Get-Date -Format "yyyy.MM.dd"

# --- Visual Studio Build Tools ------------------------------------------------
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
if (!(Test-Path $vswhere)) { Fail "Build Tools introuvable. Installe 'Build Tools for Visual Studio 2022' avec le workload C++." }
$vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (!$vs) { Fail "Composant MSVC x64 introuvable dans Build Tools." }
Write-Host "Visual Studio: $vs"

# --- CMake --------------------------------------------------------------------
$cmake = (Get-Command cmake -ErrorAction SilentlyContinue).Source
if (!$cmake) {
    $candidate = Join-Path $vs "Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
    if (Test-Path $candidate) { $cmake = $candidate }
}
if (!$cmake) { Fail "cmake introuvable. Installe CMake (winget install Kitware.CMake) ou le composant 'C++ CMake tools'." }

# --- Python (required by the UI zip step) -------------------------------------
# Get-Command python may return the Microsoft Store alias, which CMake rejects.
function Find-RealPython {
    $candidates = @()
    $py = (Get-Command py -ErrorAction SilentlyContinue).Source
    if ($py) { $candidates += ,@($py, '-3') }
    $python = (Get-Command python -ErrorAction SilentlyContinue).Source
    if ($python) { $candidates += ,@($python) }
    foreach ($guess in @(
        "$env:LOCALAPPDATA\Programs\Python\Python313\python.exe",
        "$env:LOCALAPPDATA\Programs\Python\Python312\python.exe",
        "$env:LOCALAPPDATA\Programs\Python\Python311\python.exe",
        "C:\Python313\python.exe",
        "C:\Python312\python.exe")) {
        if (Test-Path $guess) { $candidates += ,@($guess) }
    }

    foreach ($c in $candidates) {
        try {
            $exe  = $c[0]
            $args = @()
            if ($c.Count -gt 1) { $args += $c[1] }
            $args += @('-c', 'import sys; print(sys.executable)')
            $out = & $exe @args 2>$null
            if ($LASTEXITCODE -eq 0 -and $out) {
                $real = ($out | Select-Object -First 1).Trim()
                if (Test-Path $real) { return $real }
            }
        } catch { }
    }
    return $null
}
$python = Find-RealPython
if (!$python) { Fail "Python 3 introuvable. Installe-le (winget install --source winget Python.Python.3.12) puis relance." }
Write-Host "Python: $python"

# --- WebView2 static loader ---------------------------------------------------
$wv2Version = "1.0.4370.26"
$wv2Root = Join-Path $Root "ThirdParty\WebView2"
$wv2Dir = Join-Path $wv2Root "x64"
$wv2Lib = Join-Path $wv2Dir "WebView2LoaderStatic.lib"
$wv2Inc = Join-Path $wv2Root "include-msvc"
if (!(Test-Path $wv2Lib) -or !(Test-Path (Join-Path $wv2Inc "WebView2.h"))) {
    Write-Host "Téléchargement du SDK WebView2 ($wv2Version)..."
    $tmp = Join-Path $env:TEMP "mitosis-wv2-$wv2Version"
    New-Item -ItemType Directory -Force -Path $tmp | Out-Null
    $nupkg = Join-Path $tmp "wv2.zip"
    $url = "https://api.nuget.org/v3-flatcontainer/microsoft.web.webview2/$wv2Version/microsoft.web.webview2.$wv2Version.nupkg"
    Invoke-WebRequest -Uri $url -OutFile $nupkg
    Expand-Archive -Path $nupkg -DestinationPath $tmp -Force
    New-Item -ItemType Directory -Force -Path $wv2Dir | Out-Null
    Copy-Item (Join-Path $tmp "build\native\x64\WebView2LoaderStatic.lib") $wv2Lib -Force
    New-Item -ItemType Directory -Force -Path $wv2Inc | Out-Null
    Copy-Item (Join-Path $tmp "build\native\include\*") $wv2Inc -Recurse -Force
}
if (!(Test-Path $wv2Lib)) { Fail "WebView2LoaderStatic.lib introuvable." }
if (!(Test-Path (Join-Path $wv2Inc "WebView2.h"))) { Fail "Headers WebView2 introuvables." }

# --- Configure + build --------------------------------------------------------
Write-Host "Configuration..."
& $cmake -S $Root -B $Build -G "Visual Studio 17 2022" -A x64 -DPython3_EXECUTABLE="$python" -DMITOSIS_BUILD_ID="$BuildId"
if ($LASTEXITCODE -ne 0) { Fail "échec de la configuration CMake." }

Write-Host "Compilation Release..."
& $cmake --build $Build --config Release --target Mitosis_VST3 Mitosis_Standalone --parallel
if ($LASTEXITCODE -ne 0) { Fail "échec de la compilation." }

# --- Package ------------------------------------------------------------------
$vst3 = Join-Path $Build "Mitosis_artefacts\Release\VST3\MITOSIS.vst3\Contents\x86_64-win\MITOSIS.vst3"
$exe  = Join-Path $Build "Mitosis_artefacts\Release\Standalone\MITOSIS.exe"
if (!(Test-Path $vst3)) { Fail "VST3 introuvable: $vst3" }
if (!(Test-Path $exe))  { Fail "Standalone introuvable: $exe" }

New-Item -ItemType Directory -Force -Path $Dist | Out-Null
Copy-Item $vst3 (Join-Path $Dist "MITOSIS.vst3") -Force
Copy-Item $exe  (Join-Path $Dist "MITOSIS.exe")  -Force

# --- Copy artefacts back to the original (WSL) folder -------------------------
$OutputDir = $Dist
if ($IsUnc) {
    $OutputDir = Join-Path $OriginalRoot "dist-msvc"
    New-Item -ItemType Directory -Force -Path $OutputDir | Out-Null
    Copy-Item (Join-Path $Dist "*") $OutputDir -Force
}

Write-Host ""
Write-Host "OK - fichiers générés dans $OutputDir :" -ForegroundColor Green
Write-Host "  MITOSIS.vst3  (fichier unique, loader WebView2 statique)"
Write-Host "  MITOSIS.exe   (standalone)"
