# Builds and runs the host tests of Firmware_DC on Windows. Run from the
# repository root:
#   powershell -File Firmware_DC/host_tests/run_host_tests.ps1
# Needs ESP-IDF (Unity comes from it; default C:\esp\v6.0.1\esp-idf, or pass
# -IdfPath) and a host C/C++ compiler with CMake and Ninja (MinGW-w64; default
# C:\mingw64\bin, or pass -MingwBin).
param(
  [string]$IdfPath = "C:\esp\v6.0.1\esp-idf",
  [string]$MingwBin = "C:\mingw64\bin"
)
$ErrorActionPreference = "Stop"

if (-not $env:IDF_PATH) { $env:IDF_PATH = $IdfPath }
# The host compiler goes first: ESP-IDF's export puts the Xtensa toolchain on
# PATH, never a host one.
$env:PATH = "$MingwBin;" + $env:PATH

$src = "Firmware_DC/host_tests"
$build = "$src/build"

cmake -S $src -B $build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DCMAKE_C_COMPILER=gcc -DCMAKE_CXX_COMPILER=g++
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
cmake --build $build
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
ctest --test-dir $build --output-on-failure
exit $LASTEXITCODE
