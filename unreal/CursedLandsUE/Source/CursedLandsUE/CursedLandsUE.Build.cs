using System.IO;
using UnrealBuildTool;

public class CursedLandsUE : ModuleRules
{
	public CursedLandsUE(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		// CL-404: the EIFormats rules mirror the original's float arithmetic (f32 products, fistp half to even); a game
		// target's default /fp:fast reassociates and folds divisions into reciprocals, so the shipped game must compile
		// them as the editor and every test do.
		FPSemantics = FPSemanticsMode.Precise;
		// Android's clang flags `for (TActorIterator<A> It(World); It; ++It) return *It;`, the engine's own
		// first-actor idiom, as a loop that runs once. A warning there, not a failed build.
		if (Target.Platform == UnrealTargetPlatform.Android) CppCompileWarningSettings.UnreachableCodeWarningLevel = WarningLevel.Warning;
		// EIFormats uses the standard library (streams, mutexes).
		bEnableExceptions = true;
		PublicDependencyModuleNames.AddRange(new string[] {
			"Core", "CoreUObject", "Engine", "InputCore", "RenderCore", "RHI",
			"MeshDescription", "StaticMeshDescription", "Json",
			// Play mode: characters, AI controllers, perception, runtime navmesh, input.
			"AIModule", "GameplayTasks", "NavigationSystem", "EnhancedInput",
			// HUD text: Slate fonts rasterized at the drawn size.
			"Slate", "SlateCore", "ApplicationCore", "UMG",
			// The menu's update check (ui/update_notice.gd): GitHub's public release API.
			"HTTP",
			"EngineSettings",
			// Levers: runtime-posed figures.
			"ProceduralMeshComponent",
			// The gameplay options as project settings (UEIGameplaySettings).
			"DeveloperSettings",
			// Options reverse_stereo / cave_echo: the samples' submix effects.
			"AudioMixer",
			// UEIPcmWave's sound generator (the wave's proxy data factory lives there).
			"AudioExtensions",
			// The screen ramp pass (brightness / contrast / gamma over the interface too).
			"CursedLandsShaders",
		});
		// Music: the engine's MP3 frame decoder (stream/*.mp3).
		PrivateDependencyModuleNames.Add("dr_libs");
		// dr_libs names its Android library by a path relative to Engine/Source, which the Android link cannot
		// resolve; the same file by its full path links the decoder.
		string Mp3Android = Path.Combine(EngineDirectory, "Source", "ThirdParty", "dr_libs", "dr_libs", "lib", "Android", "arm64-v8a", "libdr_libs_mp3-Android-Shipping.a");
		if (Target.Platform == UnrealTargetPlatform.Android && File.Exists(Mp3Android)) PublicAdditionalLibraries.Add(Mp3Android);
		// Actual primary-view input rectangle via public FXRenderingUtils API.
		PrivateDependencyModuleNames.Add("Renderer");
		PrivateDependencyModuleNames.Add("AssetRegistry"); // EIShaderWarmup preloads the materials
		// Formula mods: the bounded Lua kernel (EILua).
		PrivateDependencyModuleNames.Add("EILua");
		PrivateDependencyModuleNames.Add("CursedLandsEarly");
		// Bounded co-op NetDriver address validation.
		PrivateDependencyModuleNames.AddRange(new string[] { "NetCore", "Sockets", "Networking", "HTTP" });
		// The wiki's reading font, the file Godot's wiki uses (SIL Open Font License; the licence travels with it).
		RuntimeDependencies.Add("$(ProjectDir)/Resources/WikiFonts/LiberationSans-Regular.ttf");
		// Headings and emphasis (EIUIFont::WikiBold) and the serif face (WikiSerif): before, only the editor found them,
		// and a package fell back to the regular face (AUD-e8fd552).
		RuntimeDependencies.Add("$(ProjectDir)/Resources/WikiFonts/LiberationSans-Bold.ttf");
		RuntimeDependencies.Add("$(ProjectDir)/Resources/WikiFonts/LiberationSerif-Regular.ttf");
		RuntimeDependencies.Add("$(ProjectDir)/Resources/WikiFonts/LiberationMono-Regular.ttf");
		RuntimeDependencies.Add("$(ProjectDir)/Resources/WikiFonts/LICENSE.txt");
		// Stage Unreal's installed-project marker so packaged desktop saves use the OS user directory.
		if (Target.Type == TargetType.Game &&
			(Target.Platform == UnrealTargetPlatform.Win64 || Target.Platform == UnrealTargetPlatform.Linux || Target.Platform == UnrealTargetPlatform.Mac))
			RuntimeDependencies.Add("$(ProjectDir)/Resources/Installed/InstalledProjectBuild.txt", StagedFileType.NonUFS);

		// Authored linear material data, used only with matching original UV atlases.
		if (Target.Platform != UnrealTargetPlatform.Android)
			RuntimeDependencies.Add("$(ProjectDir)/Resources/SurfaceDetail/*.png", StagedFileType.UFS);
		// Authored sides. The original centres are read from the installed game.
		RuntimeDependencies.Add("$(ProjectDir)/Resources/Widescreen/*.png", StagedFileType.UFS);
		RuntimeDependencies.Add("$(ProjectDir)/Resources/Widescreen/loading-screens.json", StagedFileType.UFS);
		// AMD FSR plugin (MIT): its notice ships with the game (records/fsr-port-2026-11-06.md).
		RuntimeDependencies.Add("$(ProjectDir)/Resources/Licenses/AMD-FSR-LICENSE.txt");
		if (Target.Platform == UnrealTargetPlatform.Win64)
		{
			foreach (string File in new[] { "CursedLandsArtUpscale.dll", "realesr-general-x4v3.bin", "Real-ESRGAN.txt", "ncnn.txt", "glslang.txt" })
				RuntimeDependencies.Add("$(ProjectDir)/Resources/ArtUpscale/" + File, StagedFileType.NonUFS);
		}
		bool HasDLSS = Target.Platform == UnrealTargetPlatform.Win64 && File.Exists(Path.Combine(EngineDirectory, "Plugins", "Runtime", "Nvidia", "DLSS", "Source", "DLSSBlueprint", "DLSSBlueprint.Build.cs"));
		PublicDefinitions.Add("EI_WITH_DLSS=" + (HasDLSS ? "1" : "0"));
		if (HasDLSS) PrivateDependencyModuleNames.Add("DLSSBlueprint");
		// DLSS frame generation: NVIDIA's Streamline plugins, shipped by the NvRTX engine (not the stock one).
		bool HasDLSSG = HasDLSS && File.Exists(Path.Combine(EngineDirectory, "Plugins", "Runtime", "Nvidia", "StreamlineDLSSG", "Source", "StreamlineDLSSGBlueprint", "StreamlineDLSSGBlueprint.Build.cs"))
			&& File.Exists(Path.Combine(EngineDirectory, "Plugins", "Runtime", "Nvidia", "StreamlineReflex", "Source", "StreamlineReflexBlueprint", "StreamlineReflexBlueprint.Build.cs"));
		PublicDefinitions.Add("EI_WITH_DLSSG=" + (HasDLSSG ? "1" : "0"));
		if (HasDLSSG) PrivateDependencyModuleNames.AddRange(new string[] { "StreamlineDLSSGBlueprint", "StreamlineReflexBlueprint" });
		// AMD FSR: AMD's plugin, a local install in this project's Plugins folder (never in the
		// repository). Without it the options report unavailable.
		string FsrPlugin = Target.ProjectFile == null ? "" : Path.Combine(Target.ProjectFile.Directory.FullName, "Plugins", "FSR");
		bool HasFSR = Target.Platform == UnrealTargetPlatform.Win64 && File.Exists(Path.Combine(FsrPlugin, "FSR.uplugin"));
		PublicDefinitions.Add("EI_WITH_FSR=" + (HasFSR ? "1" : "0"));
		if (HasFSR)
		{
			// Interfaces and the SDK's header-only query descriptions; the plugin links nothing here.
			PrivateIncludePathModuleNames.AddRange(new string[] { "FFXFrameInterpolation", "FFXShared" });
			string Kit = Path.Combine(FsrPlugin, "Source", "fidelityfx-sdk", "Kits", "FidelityFX");
			PrivateIncludePaths.Add(Path.Combine(Kit, "upscalers", "include"));
			PrivateIncludePaths.Add(Path.Combine(Kit, "framegeneration", "include"));
		}
		if (Target.bBuildEditor)
		{
			// EIImportCommandlet: asset creation and level saving.
			PrivateDependencyModuleNames.AddRange(new string[] { "UnrealEd", "AssetRegistry" });
		}
		// The engine-independent decoders shared with the standalone tests.
		PrivateIncludePaths.Add(Path.GetFullPath(Path.Combine(ModuleDirectory, "..", "..", "..", "EIFormats")));
		// Save export and import: the system's file dialogs.
		if (Target.Platform == UnrealTargetPlatform.Win64) PublicSystemLibraries.Add("comdlg32.lib");
		// EIDocumentPicker: the system document picker on Android (GameActivity additions, JNI).
		if (Target.Platform == UnrealTargetPlatform.Android)
		{
			PrivateDependencyModuleNames.Add("Launch");
			AdditionalPropertiesForReceipt.Add("AndroidPlugin", Path.Combine(ModuleDirectory, "CursedLandsUE_APL.xml"));
		}
		// EIPadLight: the DualSense / DualShock 4 light bar through HID output reports.
		if (Target.Platform == UnrealTargetPlatform.Win64) PublicSystemLibraries.AddRange(new string[] { "hid.lib", "setupapi.lib" });
		// Mod downloads: the system's HTTP client with redirects under our control; folder dialog.
		if (Target.Platform == UnrealTargetPlatform.Win64) PublicSystemLibraries.AddRange(new string[] { "winhttp.lib", "shell32.lib" });
		if (Target.Platform == UnrealTargetPlatform.Win64) PublicSystemLibraries.Add("iphlpapi.lib");  // GetIpForwardTable (EICoopNetServices)
		if (Target.Platform == UnrealTargetPlatform.Win64) PublicSystemLibraries.Add("dxgi.lib");  // EIVideoMemory: the video memory budget (CL-545)
	}
}
