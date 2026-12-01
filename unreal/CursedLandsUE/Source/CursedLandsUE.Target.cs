using UnrealBuildTool;

public class CursedLandsUETarget : TargetRules
{
	public CursedLandsUETarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Game;
		DefaultBuildSettings = BuildSettingsVersion.Latest;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
		ExtraModuleNames.Add("CursedLandsUE");
		ExtraModuleNames.Add("CursedLandsShaders");
		ExtraModuleNames.Add("CursedLandsEarly");
		ExtraModuleNames.Add("CursedLandsStartup");
		ExtraModuleNames.Add("EILua");
	}
}
