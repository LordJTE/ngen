using System.IO;
using UnrealBuildTool;

public class Ngen : ModuleRules
{
	public Ngen(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "AudioMixer" });
		PrivateDependencyModuleNames.AddRange(new[] { "Projects", "ChaosVehicles" });

		// pack.sh puts these here. The library is loaded while the game runs, so there is nothing to link.
		string Folder = Path.Combine(PluginDirectory, "ThirdParty", "ngen");
		PrivateIncludePaths.Add(Path.Combine(Folder, "include"));
		string Library = Target.Platform == UnrealTargetPlatform.Win64 ? "ngen_core.dll" : "libngen_core.so";
		RuntimeDependencies.Add(Path.Combine(Folder, Library));
	}
}
