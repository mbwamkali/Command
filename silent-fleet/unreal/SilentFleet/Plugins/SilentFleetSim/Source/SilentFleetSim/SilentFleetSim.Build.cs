using System.IO;
using UnrealBuildTool;

// Compiles the plain C++ sim core (silent-fleet/textsim/src/core, src/report and src/cli/console.cpp, linked into Private/)
// straight into this module, plus the Unreal wrapper around it.
public class SilentFleetSim : ModuleRules
{
	public SilentFleetSim(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.NoPCHs;     // keep Unreal's precompiled headers out of the plain sim files
		bUseUnity = false;              // the sim's .cpp files have file-local helpers with the same names
		bEnableExceptions = false;      // the sim never throws
		CppCompileWarningSettings.ShadowVariableWarningLevel = WarningLevel.Warning;
		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Off;

		string TextSim = Path.GetFullPath(Path.Combine(ModuleDirectory, "..", "..", "..", "..", "..", "..", "textsim"));
		PublicIncludePaths.Add(Path.Combine(TextSim, "include"));
		PublicIncludePaths.Add(Path.Combine(TextSim, "src", "report"));
		PublicIncludePaths.Add(Path.Combine(TextSim, "src", "cli")); // console.hpp: orders as commands, crew answers

		PublicDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine" });
		PrivateDependencyModuleNames.AddRange(new string[] { "Projects", "Sockets", "Networking" });   // Sockets: the sim service link (SFRemoteSession)
	}
}
