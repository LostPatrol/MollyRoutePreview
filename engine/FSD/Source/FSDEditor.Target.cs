// Build the offline authoring module with Unreal Engine 4.27.
using UnrealBuildTool;

public class FSDEditorTarget : TargetRules
{
    // The game loads the cooked assets through its existing FSD module.
    public FSDEditorTarget(TargetInfo target) : base(target)
    {
        Type = TargetType.Editor;
        DefaultBuildSettings = BuildSettingsVersion.V2;
        ExtraModuleNames.Add("FSD");
    }
}
