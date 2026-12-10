# Create the four cooked route assets and verify their standalone Pak.
#Requires -Version 7.4
param([string]$EngineRoot = (Join-Path $env:ProgramFiles 'Epic Games/UE_4.27'))

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$build = Join-Path (Split-Path -Parent $root) 'agent/codex/MollyRoutePreview/build'
$run = Join-Path $build ('cook-' + (Get-Date -Format 'yyyyMMdd-HHmmss-fff'))
$dist = Join-Path $root 'dist'
$null = New-Item -ItemType Directory -Path $build,$run,$dist -Force
Copy-Item -LiteralPath "$root/engine/FSD/FSD.uproject","$root/engine/FSD/Source","$root/engine/FSD/Config" -Destination $build -Recurse -Force
$project = Join-Path $build 'FSD.uproject'
$engine = Join-Path $EngineRoot 'Engine'
$editor = Join-Path $engine 'Binaries/Win64/UE4Editor-Cmd.exe'
$unrealPak = Join-Path $engine 'Binaries/Win64/UnrealPak.exe'
$common = @($project, '-unattended', '-nullrhi', '-nosplash', '-nosound', '-nocrashreports', '-DDC=NoShared')

# Keep the logs for each stage and surface compiler or cooker failures.
function Invoke-Stage([string]$Tool, [string]$Name, [string[]]$Arguments) {
    $log = Join-Path $run "$Name.log"
    & $Tool @Arguments *> $log
    if ($LASTEXITCODE) {
        Get-Content -LiteralPath $log -Tail 55 | Write-Host
        throw "Route asset stage $Name failed. See $log."
    }
}

Write-Host "Route asset evidence: $run"
Invoke-Stage (Join-Path $engine 'Build/BatchFiles/Build.bat') 'build' @('FSDEditor','Win64','Development',"-Project=$project",'-WaitMutex')
Invoke-Stage $editor 'author' ($common + @('-run=RouteAssetAuthor',"-abslog=$run/author-engine.log"))
Invoke-Stage $editor 'cook' ($common + @('-run=Cook','-TargetPlatform=WindowsNoEditor',"-CookDir=$build/Content/MollyRoutePreview",
    "-OutputDir=$run/Cooked",'-NoDefaultMaps','-NoGameAlwaysCook','-unversioned',"-abslog=$run/cook-engine.log"))
$cooked = Join-Path $run 'Cooked/FSD'
$registry = Join-Path $run 'AssetRegistry.bin'
Invoke-Stage $editor 'registry' ($common + @('-run=RouteAssetAuthor',"-RegistryInput=$cooked/AssetRegistry.bin",
    "-RegistryOutput=$registry","-abslog=$run/registry-engine.log"))
$response = Join-Path $run 'pak-response.txt'
$files = @(Get-ChildItem -LiteralPath "$cooked/Content/MollyRoutePreview" -File | Sort-Object Name)
if (@($files | Where-Object Extension -eq '.uasset').Count -ne 4) { throw 'Expected four cooked route packages.' }
if (Get-ChildItem -LiteralPath "$cooked/Content" -Filter 'ShaderArchive-FSD-*.ushaderbytecode' -File) {
    throw 'The cooker emitted a project-wide material shader library. Check the inline shader packaging configuration.'
}
$lines = @('"{0}" "../../../FSD/AssetRegistry.bin"' -f $registry)
$lines += $files | ForEach-Object { '"{0}" "../../../FSD/Content/MollyRoutePreview/{1}"' -f $_.FullName,$_.Name }
$lines | Set-Content -LiteralPath $response -Encoding utf8NoBOM
$pak = Join-Path $run 'MollyRoutePreview_P.pak'
Invoke-Stage $unrealPak 'pack' @($pak,"-Create=$response",'-abslog=NUL')
Invoke-Stage $unrealPak 'verify' @($pak,'-Verify','-abslog=NUL')
Invoke-Stage $unrealPak 'list' @($pak,'-List','-abslog=NUL')
$output = Join-Path $dist 'MollyRoutePreview_P.pak'
Copy-Item -LiteralPath $pak -Destination $output -Force
Get-FileHash -LiteralPath $output -Algorithm SHA256
