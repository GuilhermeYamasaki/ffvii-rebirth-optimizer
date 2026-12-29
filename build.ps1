param(
    [switch]$Deploy,
    [string]$GameWin64Dir = "C:\Program Files (x86)\Steam\steamapps\common\FINAL FANTASY VII REBIRTH\End\Binaries\Win64"
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $MyInvocation.MyCommand.Path

$gpp = $null
$cmd = Get-Command "g++.exe" -ErrorAction SilentlyContinue
if ($cmd) {
    $gpp = $cmd.Source
} else {
    $candidates = @(
        "$env:LOCALAPPDATA\Microsoft\WinGet\Packages",
        "C:\msys64\ucrt64\bin",
        "C:\msys64\mingw64\bin",
        "C:\mingw64\bin"
    )
    foreach ($c in $candidates) {
        if (Test-Path $c) {
            $found = Get-ChildItem -Path $c -Recurse -Filter "g++.exe" -ErrorAction SilentlyContinue | Select-Object -First 1
            if ($found) { $gpp = $found.FullName; break }
        }
    }
}

if (-not $gpp) {
    throw "MinGW-w64 g++.exe not found. Install via: winget install BrechtSanders.WinLibs.POSIX.UCRT"
}

$mingwBin = Split-Path -Parent $gpp
$env:PATH = "$mingwBin;$env:PATH"

$releaseDir = Join-Path $root "release"
New-Item -ItemType Directory -Force -Path $releaseDir | Out-Null

$outDll = Join-Path $releaseDir "dwmapi.dll"
$outIni = Join-Path $releaseDir "RebirthOptimizer.ini"

Write-Host "[BUILD] Using compiler: $gpp"
& $gpp -shared -O2 -std=c++17 -s `
    -static -static-libgcc -static-libstdc++ `
    "$root\src\main.cpp" `
    "$root\src\dwmapi_proxy.S" `
    "$root\src\dwmapi.def" `
    -ldxgi -lole32 -luser32 -lkernel32 `
    -o $outDll

if ($LASTEXITCODE -ne 0) {
    throw "Compilation failed with exit code $LASTEXITCODE"
}

$dllSize = (Get-Item $outDll).Length
Write-Host "[OK] Built $outDll ($dllSize bytes)"

if ($Deploy) {
    if (-not (Test-Path $GameWin64Dir)) {
        throw "Game folder not found: $GameWin64Dir"
    }
    Copy-Item -Force $outDll (Join-Path $GameWin64Dir "dwmapi.dll")
    Copy-Item -Force $outIni (Join-Path $GameWin64Dir "RebirthOptimizer.ini")
    Write-Host "[DEPLOY] Installed dwmapi.dll + RebirthOptimizer.ini to: $GameWin64Dir"
}
