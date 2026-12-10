<!-- Describe the route overlay and how to load the package. -->
# Molly Route Preview

During extraction, the Terrain Scanner draws a solid teal line for Molly's next steps and a dashed continuation toward the Drop Pod. The dashes show the game's coarse route. Cave arrows point along Molly's immediate path, and both views update as she moves.

## Installation

Version `1.1.2` supports Windows Steam builds `27284476` and `27111607`. Enable UE4SS Lite and its JavaScript runtime in your MintCat profile. [GitHub Releases](https://github.com/LostPatrol/MollyRoutePreview/releases)

1. Add `MollyRoutePreview_P.pak` to the profile as a local Pak and apply changes.
2. Copy the archive's `molly-route-preview` directory into `FSD/Binaries/Win64/ue4ss/mods`. Keep its `main.dll` and `js` directory together.
3. Start a mission with the original full-size M.U.L.E. The preview starts when she has a path to the extraction pod.

The route graphics are local to the installing player. The dashed continuation uses the locally computed route in solo play or on the host. Guests see the precise path the game replicates to them.

## Build

Run `pwsh -File scripts/Build.ps1` with Unreal Engine 4.27.2, MSVC x64, and the Windows SDK installed. The output is `dist/MollyRoutePreview-1.1.2.zip`. To build in a standalone checkout, keep its parent directory writable for the build intermediates.

The source and original route assets are available under the MIT license. The bundled MinHook dependency includes its own license notice. [MIT license](LICENSE) · [MinHook notice](third_party/MinHook/LICENSE.txt)
