# Build and stage a manually installable Molly Route Preview archive.
#Requires -Version 7.4
param(
    [ValidatePattern('^\d+\.\d+\.\d+$')]
    [string]$Version = '1.2.0',
    [switch]$PackageOnly
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
if (!$PackageOnly) {
    & (Join-Path $PSScriptRoot 'Build-Native.ps1')
    & (Join-Path $PSScriptRoot 'Build-Pak.ps1')
}
$stage = Join-Path (Split-Path -Parent $root) (
    'agent/codex/MollyRoutePreview/build/bundle-' + (Get-Date -Format 'yyyyMMdd-HHmmss-fff'))
$mod = Join-Path $stage 'molly-route-preview'
$null = New-Item -ItemType Directory -Path $mod -Force
Copy-Item -LiteralPath "$root/dist/MollyRoutePreview_P.pak","$root/README.md","$root/LICENSE" -Destination $stage
Copy-Item -LiteralPath "$root/third_party/MinHook/LICENSE.txt" -Destination "$stage/LICENSES.txt"
Copy-Item -LiteralPath "$root/dist/main.dll","$root/js" -Destination $mod -Recurse
$bundle = Join-Path $root "dist/MollyRoutePreview-$Version.zip"
Compress-Archive -LiteralPath "$stage/MollyRoutePreview_P.pak","$stage/README.md","$stage/LICENSE","$stage/LICENSES.txt",$mod -DestinationPath $bundle -Force
Get-FileHash -LiteralPath $bundle -Algorithm SHA256
