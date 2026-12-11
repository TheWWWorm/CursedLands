using UnrealBuildTool;

public class CursedLandsUEEditorTarget : TargetRules
{
	public CursedLandsUEEditorTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Editor;
		DefaultBuildSettings = BuildSettingsVersion.Latest;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
		// Unity blobs for every source: with the installed engine and the repository two folders above the project,
		// UnrealBuildTool's adaptive mode takes every writable file for one being edited and compiles all of them one
		// by one (measured 2026-12-09: 1216 s for the module against 202 s in blobs; build_times.py probe).
		bUseAdaptiveUnityBuild = false;
		ExtraModuleNames.Add("CursedLandsUE");
		ExtraModuleNames.Add("CursedLandsShaders");
		ExtraModuleNames.Add("CursedLandsEarly");
		ExtraModuleNames.Add("CursedLandsStartup");
		ExtraModuleNames.Add("EILua");
	}
}
