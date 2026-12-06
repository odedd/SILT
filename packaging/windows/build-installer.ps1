# Builds SILT with MSVC and wraps it in an Inno Setup installer.
#   pwsh packaging/windows/build-installer.ps1 [-JuceDir C:\path\to\JUCE]
# Needs: Visual Studio 2022 (C++ workload), CMake, Inno Setup 6 (iscc on PATH or in its default folder).
# Output: dist\SILT-<version>-Windows.exe
param([string]$JuceDir = $env:JUCE_DIR)
$ErrorActionPreference = "Stop"

$root = Resolve-Path (Join-Path $PSScriptRoot "..\..")
$build = Join-Path $root "build-windows"
$version = (Select-String -Path (Join-Path $root "CMakeLists.txt") -Pattern 'project\(Silt VERSION ([0-9.]+)').Matches[0].Groups[1].Value

$cmakeArgs = @("-S", $root, "-B", $build, "-G", "Visual Studio 17 2022", "-A", "x64", "-DSILT_BUILD_TESTS=ON")
if ($JuceDir) { $cmakeArgs += "-DJUCE_DIR=$JuceDir" }
cmake @cmakeArgs
if ($LASTEXITCODE -ne 0) { throw "cmake configure failed" }
cmake --build $build --config Release --parallel
if ($LASTEXITCODE -ne 0) { throw "build failed" }

# The claims harness is the same on every platform; fail the package if the sound is off.
& (Join-Path $build "Release\silt_claims.exe") latency null cold fold loud wobble mono match age presets
if ($LASTEXITCODE -ne 0) { throw "claims failed" }

$iscc = (Get-Command iscc -ErrorAction SilentlyContinue).Source
if (-not $iscc) { $iscc = "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe" }
& $iscc "/DAppVersion=$version" "/DArtefacts=$build\Silt_artefacts\Release" (Join-Path $PSScriptRoot "silt.iss")
if ($LASTEXITCODE -ne 0) { throw "installer failed" }
Write-Host "Built dist\SILT-$version-Windows.exe"
