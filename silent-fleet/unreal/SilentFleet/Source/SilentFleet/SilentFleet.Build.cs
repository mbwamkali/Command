using UnrealBuildTool;

// The game module. The table view (camera, markers, panels) lands here in step 3.
public class SilentFleet : ModuleRules
{
	public SilentFleet(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "InputCore", "EnhancedInput", "SilentFleetSim" });
	}
}
