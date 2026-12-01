using UnrealBuildTool;

// What has to be decided before the renderer starts: loaded at PostConfigInit, ahead of the first
// window (the game module loads after it). Depends on the core only.
public class CursedLandsEarly : ModuleRules
{
	public CursedLandsEarly(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PrivateDependencyModuleNames.Add("Core");
	}
}
