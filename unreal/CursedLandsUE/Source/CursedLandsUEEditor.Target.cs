using UnrealBuildTool;

public class CursedLandsUEEditorTarget : TargetRules
{
	public CursedLandsUEEditorTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Editor;
		DefaultBuildSettings = BuildSettingsVersion.Latest;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
		ExtraModuleNames.Add("CursedLandsUE");
		ExtraModuleNames.Add("CursedLandsShaders");
		ExtraModuleNames.Add("CursedLandsEarly");
		ExtraModuleNames.Add("CursedLandsStartup");
		ExtraModuleNames.Add("EILua");
	}
}
