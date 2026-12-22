# Builds ViceHook, the base that joins vimp.asi to the game, from the sources in third_party/vicehook, as the release
# does (.github/workflows/release.yml): ViceHook.dll and its loader, xinput1_4.dll.
#   tools\build-vicehook.ps1
# They land in third_party\vicehook\build\Release, where the client's build, tools\install.cmd and a vimp.exe built
# from the repo look for them. Uses the CMake on PATH, else the one Visual Studio (or its Build Tools) brings.
$ErrorActionPreference = 'Stop'
$src = Join-Path (Split-Path -Parent $PSScriptRoot) 'third_party\vicehook'

$cmake = (Get-Command cmake -ErrorAction SilentlyContinue).Source
if (-not $cmake) {
  $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
  if (Test-Path $vswhere) {
    foreach ($vs in & $vswhere -all -products '*' -property installationPath) {
      $c = Join-Path $vs 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
      if (Test-Path $c) { $cmake = $c; break }
    }
  }
}
if (-not $cmake) { throw 'no CMake: install it, or Visual Studio Build Tools with "C++ CMake tools"' }

& $cmake -S $src -B "$src\build" -A x64
if ($LASTEXITCODE) { throw 'ViceHook configure failed' }
& $cmake --build "$src\build" --config Release --target ViceHook ViceHookLoader
if ($LASTEXITCODE) { throw 'ViceHook build failed' }
Write-Host "Built: $src\build\Release\ViceHook.dll"
