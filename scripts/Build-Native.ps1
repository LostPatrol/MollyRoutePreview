# Compile the read-only UE4SS Lite route reader with MSVC x64.
#Requires -Version 7.4
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$build = Join-Path (Split-Path -Parent $root) 'agent/codex/MollyRoutePreview/build/native'
$dist = Join-Path $root 'dist'
$null = New-Item -ItemType Directory -Path $build,$dist -Force
$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio/Installer/vswhere.exe'
$vs = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (!$vs) { throw 'MSVC x64 was not found.' }
$vcvars = Join-Path $vs 'VC/Auxiliary/Build/vcvars64.bat'
$minHook = Join-Path $root 'third_party/MinHook'
$compiler = @"
@echo off
call "$vcvars" >nul
if errorlevel 1 exit /b 1
pushd "$build"
cl /nologo /O2 /MD /W3 /c "$minHook\src\buffer.c" "$minHook\src\hook.c" "$minHook\src\trampoline.c" "$minHook\src\hde\hde64.c"
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /O2 /MD /EHsc /LD /W4 /I"$minHook\include" "$root\native\RouteReader.cpp" "$root\native\CoarseRoute.cpp" buffer.obj hook.obj trampoline.obj hde64.obj /link /OUT:"$build\main.dll" /IMPLIB:"$build\RouteReader.lib"
"@
$entry = Join-Path $build 'compile.cmd'
$compiler | Set-Content -LiteralPath $entry -Encoding ascii
& $entry
if ($LASTEXITCODE) { throw 'Route reader compilation failed.' }
Copy-Item -LiteralPath "$build/main.dll" -Destination "$dist/main.dll" -Force
Get-FileHash -LiteralPath "$dist/main.dll" -Algorithm SHA256
