<!-- Describe the route overlay and how to load the package. -->
# Molly Route Preview

During extraction, preview Molly's current route as a teal line on the Terrain Scanner and directional arrows in the cave. The display retracts as Molly advances. The stock movement snapshot can contain up to 16 points, so a long route can appear in successive sections.

## Installation

The Windows Steam build target is `27111607`. Download the ZIP from GitHub Releases and use a MintCat profile with UE4SS Lite and its JavaScript runtime with LoadMap hook support enabled. [GitHub Releases](https://github.com/LostPatrol/MollyRoutePreview/releases)

1. Add `MollyRoutePreview_P.pak` to the profile as a local Pak and apply changes.
2. Copy the archive's `molly-route-preview` directory into `FSD/Binaries/Win64/ue4ss/mods`. Keep its `main.dll` and `js` directory together.
3. Start a mission with the original full-size M.U.L.E. The preview starts when she has a path to the extraction pod.

The route graphics are local to the installing player. In multiplayer their coverage depends on the path the game supplies to that peer.

## Build

Run `pwsh -File scripts/Build.ps1` with Unreal Engine 4.27.2, MSVC x64, and the Windows SDK installed. The output is `dist/MollyRoutePreview-1.0.1.zip`. To build in a standalone checkout, keep its parent directory writable for the build intermediates.

The source and original route assets are available under the [MIT license](LICENSE).
