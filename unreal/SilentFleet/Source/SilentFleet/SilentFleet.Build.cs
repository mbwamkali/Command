using UnrealBuildTool;

// The game module: the commander's table view (camera, markers, rings, input) on top of the sim plugin.
public class SilentFleet : ModuleRules
{
	public SilentFleet(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "InputCore", "EnhancedInput", "SilentFleetSim" });
		PrivateDependencyModuleNames.AddRange(new string[] { "RenderCore", "Json" });
	}
}
