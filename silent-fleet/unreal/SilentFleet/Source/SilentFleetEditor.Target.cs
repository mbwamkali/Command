using UnrealBuildTool;

public class SilentFleetEditorTarget : TargetRules
{
	public SilentFleetEditorTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Editor;
		DefaultBuildSettings = BuildSettingsVersion.V8;
		IncludeOrderVersion = EngineIncludeOrderVersion.Unreal5_9;
		ExtraModuleNames.Add("SilentFleet");
	}
}
