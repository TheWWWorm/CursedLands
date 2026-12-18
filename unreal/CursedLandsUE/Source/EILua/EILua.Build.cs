using System.IO;
using UnrealBuildTool;

// Formula mods: the vendored Lua 5.1.5 (ThirdParty/lua-5.1.5) and
// EIFormats_modlua's bounded kernel. Lua is plain C compiled as C++ so its errors unwind as
// exceptions; it keeps its own file-local names, so this module builds without unity or a PCH
// and none of it is part of the game module's unity files.
public class EILua : ModuleRules
{
	public EILua(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.NoPCHs;
		bUseUnity = false;
		bEnableExceptions = true;
		CppCompileWarningSettings.ShadowVariableWarningLevel = WarningLevel.Off;
		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Off;
		CppCompileWarningSettings.UndefinedIdentifierWarningLevel = WarningLevel.Off;
		PrivateDependencyModuleNames.Add("Core");
		PublicIncludePaths.Add(Path.GetFullPath(Path.Combine(ModuleDirectory, "..", "..", "..", "EIFormats")));
		// lua.h's LUA_USE_* choices: nothing platform specific (no dlopen, popen or readline);
		// LUA_ANSI is defined by the two wrapper files (Private/EILuaVm.cpp, EILuaKernel.cpp).
		// The vendored sources' notice travels with the game (Godot's NATIVE_LUA_NOTICES).
		RuntimeDependencies.Add("$(ProjectDir)/Resources/Licenses/LUA-LICENSE.txt");
		RuntimeDependencies.Add("$(ProjectDir)/Resources/Licenses/MISSION-LUA-LICENSE.txt");
	}
}
