<!-- Explain the standalone Windows layout for the route preview and its loader. -->
# Manual installation on Windows

MintCat is recommended because it manages the matching Pak, DLL, and JavaScript files together. The steps below require managing the loader and all three components yourself. [MintCat](https://github.com/iris-cat-dev/mintcat)

1. Close the game. Disable any MintCat-managed copy of Molly Route Preview and apply the profile before installing manually.
2. Open the game folder from Steam using **Deep Rock Galactic → Manage → Browse local files**. Install a compatible UE4SS Lite runtime with its JavaScript plugin and framework under `FSD/Binaries/Win64`. Confirm that the runtime's loader and `ue4ss` directory are in `Win64`. If another loader already owns the proxy DLL, check its compatibility before making changes. [UE4SS Lite](https://github.com/iris-cat-dev/UE4SS.Lite)
3. Extract the release ZIP. Place `MollyRoutePreview_P.pak` in `FSD/Content/Paks` and copy the full `molly-route-preview` directory into `FSD/Binaries/Win64/ue4ss/mods`. The directory must contain `main.dll` and `js/main.js`. [GitHub Releases](https://github.com/LostPatrol/MollyRoutePreview/releases/latest)
4. Start a mission with a full-size M.U.L.E. Call Molly and open the Terrain Scanner while she is walking. To limit your own preview to extraction, add `-MollyExtractionOnly` to the Steam launch options before starting the game. For the full multiplayer preview, the host and guests need matching releases.

When updating, replace the Pak and the entire `molly-route-preview` directory from the same ZIP.
