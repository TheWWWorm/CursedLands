using UnrealBuildTool;

public class CursedLandsStartup : ModuleRules
{
	public CursedLandsStartup(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PrivateDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "ImageCore", "ImageWrapper", "RHI", "Slate", "SlateCore" });
	}
}
