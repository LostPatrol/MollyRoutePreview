// Link the editor APIs used to create and cook the route assets.
using UnrealBuildTool;

public class FSD : ModuleRules
{
    // Keep authoring dependencies in the editor target.
    public FSD(ReadOnlyTargetRules target) : base(target)
    {
        PrivateDependencyModuleNames.AddRange(new[] {
            "Core", "CoreUObject", "Engine", "UnrealEd", "AssetRegistry",
            "BlueprintGraph", "KismetCompiler", "MeshDescription", "StaticMeshDescription"
        });
    }
}
