<!-- Describe the route overlay and how to load the package. -->
# Molly Route Preview

![Molly Route Preview cover](docs/cover.png)

During extraction, the Terrain Scanner draws a solid teal line for Molly's next steps and a dashed continuation toward the Drop Pod. Both layers update as she moves.

## Installation

The mod needs a matching Pak, native DLL, and JavaScript module. Use MintCat to manage them together and enable UE4SS Lite with its JavaScript runtime in the same profile. Download and extract the release ZIP, add the extracted folder as a local mod, then enable it and apply the profile. Manual installation is discouraged because it is easy to leave an older component behind during an update. [MintCat](https://github.com/iris-cat-dev/mintcat) · [Download](https://github.com/LostPatrol/MollyRoutePreview/releases/latest) · [Manual installation guide](https://github.com/LostPatrol/MollyRoutePreview/blob/v1.2.0/docs/manual-install.md)

The full route uses native bindings for Windows Steam builds `27284476` and `27111607`. Start a mission with the original full-size M.U.L.E. The preview appears when Molly has a path to the extraction pod.

Install the same version on the host and guests for the full multiplayer preview. The host shares both route layers, and each player renders them on their own Terrain Scanner. When the coarse bindings are unavailable, the precise route remains visible.

## Build

Run `pwsh -File scripts/Build.ps1` with Unreal Engine 4.27.2, MSVC x64, and the Windows SDK installed. The output is `dist/MollyRoutePreview-1.2.0.zip`. To build in a standalone checkout, keep its parent directory writable for the build intermediates.

The source and original route assets are available under the MIT license. The bundled MinHook dependency includes its own license notice. [MIT license](LICENSE) · [MinHook notice](third_party/MinHook/LICENSE.txt)
