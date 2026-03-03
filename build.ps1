# ESP-IDF Reliable Build Script
# Fixes Windows ccache file-locking and GCC ICE issues
# Usage: .\build.ps1          (build only)
#        .\build.ps1 -Clean   (full clean + build)
#        .\build.ps1 -Flash   (build + flash + monitor)

param(
    [switch]$Clean,
    [switch]$Flash
)

$IDF_PATH    = "C:\Espressif\frameworks\esp-idf-v5.3.1"
$PYTHON_ENV  = "C:\Espressif\python_env\idf5.3_py3.11_env"
$CMAKE       = "C:\Espressif\tools\cmake\3.24.0\bin\cmake.exe"
$NINJA       = "C:\Espressif\tools\ninja\1.11.1\ninja.exe"
$PROJECT_DIR = $PSScriptRoot
$BUILD_DIR   = "$PROJECT_DIR\build"

# Set these BEFORE sourcing export.ps1 so they propagate to bootloader sub-builds
$env:IDF_PYTHON_ENV_PATH = $PYTHON_ENV
$env:IDF_CCACHE_ENABLE   = "0"         # <-- disables ccache in ALL sub-builds

. "$IDF_PATH\export.ps1" | Out-Null

# export.ps1 re-sets IDF_CCACHE_ENABLE=1, so force it back to 0 here
$env:IDF_CCACHE_ENABLE = "0"

if ($Clean) {
    Write-Host "==> Full clean: removing build directory..." -ForegroundColor Yellow
    Remove-Item -Recurse -Force $BUILD_DIR -ErrorAction SilentlyContinue
}

# Create build dir if missing
if (-not (Test-Path $BUILD_DIR)) {
    New-Item -ItemType Directory -Path $BUILD_DIR | Out-Null
}

# Configure with ccache DISABLED to avoid Windows file-locking race
Write-Host "==> Configuring..." -ForegroundColor Cyan
& $CMAKE -G Ninja `
    -DPYTHON_DEPS_CHECKED=1 `
    "-DPYTHON=$PYTHON_ENV\Scripts\python.exe" `
    -DESP_PLATFORM=1 `
    -DCCACHE_ENABLE=0 `
    $PROJECT_DIR `
    -B $BUILD_DIR

if ($LASTEXITCODE -ne 0) { Write-Host "CMAKE FAILED" -ForegroundColor Red; exit 1 }

# Build with 2 parallel jobs (safe without ccache)
Write-Host "==> Building..." -ForegroundColor Cyan
& $NINJA -j 2 -C $BUILD_DIR

if ($LASTEXITCODE -ne 0) { Write-Host "BUILD FAILED" -ForegroundColor Red; exit 1 }

Write-Host "==> BUILD SUCCESSFUL" -ForegroundColor Green

if ($Flash) {
    Write-Host "==> Flashing..." -ForegroundColor Cyan
    & $IDF_PATH\tools\idf.py flash monitor -B $BUILD_DIR
}
