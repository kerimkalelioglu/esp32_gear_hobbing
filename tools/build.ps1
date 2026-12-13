# Builds the firmware, runs the host tests and writes firmware\fw_v<version>.bin
# (copy that file to the SD card root for the update prompt).
#   powershell -ExecutionPolicy Bypass -File tools\build.ps1
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
Set-Location $root

$cli = (Get-Command arduino-cli -ErrorAction SilentlyContinue).Source
if (-not $cli) { $cli = (Get-ChildItem "C:\Program Files*\Arduino CLI\arduino-cli.exe" | Select-Object -First 1).FullName }
$gxx = (Get-Command g++ -ErrorAction SilentlyContinue).Source
if (-not $gxx) { $gxx = (Get-ChildItem "$env:LOCALAPPDATA\Microsoft\WinGet\Packages" -Recurse -Filter g++.exe -ErrorAction SilentlyContinue | Select-Object -First 1).FullName }

$tmp = Join-Path $env:TEMP 'gear_hobber_build'
New-Item -ItemType Directory -Force $tmp | Out-Null

if ($gxx) {
  $env:Path = (Split-Path $gxx) + ';' + $env:Path
  Write-Host '== host tests'
  & $gxx -std=c++17 -Wall -Wextra -Wpedantic -Werror -Isrc tests/calc_tests.cpp src/calc.cpp -o "$tmp\calc_tests.exe"
  if ($LASTEXITCODE) { throw 'calc_tests build failed' }
  & "$tmp\calc_tests.exe"; if ($LASTEXITCODE) { throw 'calc_tests failed' }
  & $gxx -std=c++17 -O2 -Wall -Wextra -Wpedantic -Werror -Isrc tests/stepcore_tests.cpp -o "$tmp\stepcore_tests.exe"
  if ($LASTEXITCODE) { throw 'stepcore_tests build failed' }
  & "$tmp\stepcore_tests.exe"; if ($LASTEXITCODE) { throw 'stepcore_tests failed' }
} else {
  Write-Warning 'g++ not found: host tests skipped'
}

Write-Host '== firmware'
& $cli compile --fqbn esp32:esp32:esp32wrover --build-path "$tmp\fw" --output-dir "$tmp\out" .
if ($LASTEXITCODE) { throw 'firmware build failed' }

$version = (Select-String -Path src\version.h -Pattern 'FW_VERSION_STRING "([^"]+)"').Matches[0].Groups[1].Value
$name = 'fw_v' + ($version -replace '\.', '_') + '.bin'
New-Item -ItemType Directory -Force firmware | Out-Null
Copy-Item "$tmp\out\Esp32_Gear_Hobbing.ino.bin" "firmware\$name" -Force
Write-Host "== firmware\$name"
