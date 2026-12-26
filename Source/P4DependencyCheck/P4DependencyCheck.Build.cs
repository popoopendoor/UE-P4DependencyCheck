using UnrealBuildTool;

public class P4DependencyCheck : ModuleRules
{
    public P4DependencyCheck(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PrivateDependencyModuleNames.AddRange(new[] {
            "Core", "CoreUObject", "Engine", "UnrealEd", "Slate", "SlateCore",
            "ToolMenus", "AssetRegistry", "AssetTools", "Projects", "Json",
            "ContentBrowser", "SourceControl", "SourceControlWindows", "InputCore", "ApplicationCore",
            "MaterialEditor"
        });
    }
}
