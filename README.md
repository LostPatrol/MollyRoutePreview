<!-- Describe the route overlay and how to load the package. -->
# Molly Route Preview

![Molly Route Preview cover](docs/cover.png)

Open the Terrain Scanner to see where Molly is heading when someone calls her, she follows the team, or she returns to the Drop Pod. A solid teal line shows her next steps. A dashed line shows the rest of her planned route when available. Both update when she changes course and disappear when she stops.

## Installation

The mod needs a matching Pak, native DLL, and JavaScript module. Use MintCat to manage them together and enable UE4SS Lite with its JavaScript runtime in the same profile. Download and extract the release ZIP, add the extracted folder as a local mod, then enable it and apply the profile. Manual installation is discouraged because it is easy to leave an older component behind during an update. [MintCat](https://github.com/iris-cat-dev/mintcat) · [Download](https://github.com/LostPatrol/MollyRoutePreview/releases/latest) · [Manual installation guide](https://github.com/LostPatrol/MollyRoutePreview/blob/main/docs/manual-install.md)

The full route uses native bindings for Windows Steam builds `27475788`, `27284476`, and `27111607`. Start a mission with the original full-size M.U.L.E. By default, the scanner shows all planned walks. To see only the extraction route, add `-MollyExtractionOnly` to the game's Steam launch options and restart the game. This preference affects only your own scanner.

Install the same version on the host and guests for the full multiplayer preview. The host shares both route layers, and each player renders them on their own Terrain Scanner. When the coarse bindings are unavailable, the precise route remains visible.

## Build

Run `pwsh -File scripts/Build.ps1` with Unreal Engine 4.27.2, MSVC x64, and the Windows SDK installed. The output is `dist/MollyRoutePreview-1.4.1.zip`. To build in a standalone checkout, keep its parent directory writable for the build intermediates.

The source and original route assets are available under the MIT license. The bundled MinHook dependency includes its own license notice. [MIT license](LICENSE) · [MinHook notice](third_party/MinHook/LICENSE.txt)
