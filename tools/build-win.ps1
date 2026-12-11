# Windows build of the USM recomp: a Visual Studio 2022 developer shell (Windows SDK libraries), Clang from LLVM, Ninja.
# Dependencies (Zydis, toml++, Dear ImGui, SDL3) are fetched by CMake. A local copy can be used instead, with no
# download: set USM_DEPS to a folder holding zydis-src, tomlplusplus-src, imgui-src and sdl3-src.
param([switch]$Configure)
$ErrorActionPreference = 'Stop'
$Root = Split-Path -Parent $PSScriptRoot
$vs = @('Professional', 'Community', 'Enterprise', 'BuildTools') |
    ForEach-Object { "C:\Program Files\Microsoft Visual Studio\2022\$_\Common7\Tools\Launch-VsDevShell.ps1" } |
    Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $vs) { throw 'Visual Studio 2022 (or its Build Tools) was not found' }
& $vs -Arch amd64 -SkipAutomaticLocation | Out-Null
$env:PATH = 'C:\Program Files\LLVM\bin;' + $env:PATH
Set-Location $Root
# a local copy of the dependencies, if one is given
$deps = if ($env:USM_DEPS) { $env:USM_DEPS } else { '' }
if ($Configure -or -not (Test-Path build\build.ninja)) {
    $cfg = @('-S', '.', '-B', 'build', '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release', '-DCMAKE_C_COMPILER=clang', '-DCMAKE_CXX_COMPILER=clang++')
    if ($deps -and (Test-Path "$deps\sdl3-src")) {
        $cfg += "-DFETCHCONTENT_SOURCE_DIR_ZYDIS=$deps\zydis-src", "-DFETCHCONTENT_SOURCE_DIR_TOMLPLUSPLUS=$deps\tomlplusplus-src",
                 "-DFETCHCONTENT_SOURCE_DIR_IMGUI=$deps\imgui-src", "-DFETCHCONTENT_SOURCE_DIR_SDL3=$deps\sdl3-src"
    }
    cmake @cfg
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}
cmake --build build
exit $LASTEXITCODE
