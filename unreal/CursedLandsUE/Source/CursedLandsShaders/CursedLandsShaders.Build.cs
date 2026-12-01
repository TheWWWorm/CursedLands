using UnrealBuildTool;

// The project's global shaders (Shaders/Private): loaded at PostConfigInit so
// the shader types register before the engine compiles its global shaders.
public class CursedLandsShaders : ModuleRules
{
	public CursedLandsShaders(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine" });
		PrivateDependencyModuleNames.AddRange(new string[] { "Projects", "RenderCore", "RHI", "Renderer", "Slate", "SlateCore", "ApplicationCore" });
	}
}
