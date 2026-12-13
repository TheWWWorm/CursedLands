"""Install AMD's FSR plugin into an Unreal project of this port, as a local file.

The plugin stays out of the repositories: `Plugins/FSR/` is git-ignored and the build works
without it (the FSR options then report unavailable). Nothing here touches an engine.

    python install_fsr_plugin.py --plugin <FSR-580 folder> --project <folder with the .uproject>
    python install_fsr_plugin.py --project <folder with the .uproject> --refresh

The project compiles its own copy (UBT rebuilds a project plugin on either engine anyway), so
AMD's Binaries and Intermediate are left behind. The source edits fail loudly if AMD's code moved:
NvRTX's private D3D12 headers need NVAPI on the plugin's include path; its sampled lighting asks a
screen-space denoiser for the indirect signal, which the plugin's wrapper asserts on; and a run
without a window (-RenderOffscreen) has no viewport, which the plugin also asserts on.
The FSR swap-chain provider claims D3D12 only when its proxy is requested, leaving other providers
eligible when FSR frame generation is off.
"""
import argparse
from pathlib import Path
import shutil

NVAPI_LINE = 'AddEngineThirdPartyPrivateStaticDependencies(Target, "NVAPI");'
DX12_LINE = 'AddEngineThirdPartyPrivateStaticDependencies(Target, "DX12");'
BACKEND_RULES = "Source/FFXD3D12Backend/FFXD3D12Backend.Build.cs"
BACKEND = "Source/FFXD3D12Backend/Private/FFXD3D12Backend.cpp"
UNCONDITIONAL_PROVIDER = """	bool SupportsRHI(ERHIInterfaceType RHIType) const
	{
		return RHIType == ERHIInterfaceType::D3D12;
	}
"""
OPT_IN_PROVIDER = """	bool SupportsRHI(ERHIInterfaceType RHIType) const
	{
		// UE picks the first compatible provider. Claim D3D12 only when FSR will install its proxy.
		return RHIType == ERHIInterfaceType::D3D12 &&
			(CVarFSROverrideSwapChainDX12.GetValueOnAnyThread() != 0 || FParse::Param(FCommandLine::Get(), TEXT("fsrswapchain")));
	}
"""
UPSCALER = "Source/FFXFSRTemporalUpscaling/Private/FFXFSRTemporalUpscaler.cpp"
UNREACHED_INDIRECT = """	// This code path doesn't denoise indirect specular. It should not be hit at all.
	check(0);

	FSSDSignalTextures DummyReturn;
	return DummyReturn;
"""
INTERPOLATION = "Source/FFXFrameInterpolation/Private/FFXFrameInterpolation.cpp"
ASSERTED_RESOURCE = """	check(ViewportRHI);

	SlateWindowMap.Add(&SlateWindow, ViewportRHI);
"""
CHECKED_RESOURCE = """	if (!ViewportRHI)
	{
		return nullptr;  // no window to present to (-RenderOffscreen)
	}

	SlateWindowMap.Add(&SlateWindow, ViewportRHI);
"""
ASSERTED_CREATED = """		check(ViewportRHI.IsValid());
#else
"""
CHECKED_CREATED = """		if (ViewportRHI.IsValid())
#else
"""
FORWARDED_INDIRECT = """	// NvRTX's sampled lighting does hit this path: the wrapped denoiser answers, as for every other signal.
	return WrappedDenoiser->DenoiseIndirect(GraphBuilder, View, PreviousViewInfos, SceneTextures, Inputs, Config);
"""


def source_descriptor(text):
    """A source build compiles the plugin: its descriptor must not claim to be installed."""
    return text.replace('"Installed": true', '"Installed": false')


def nvapi_rules(text):
    """NvRTX's private D3D12RHI headers include nvapi.h; the plugin's backend includes those."""
    if NVAPI_LINE in text:
        return text
    if DX12_LINE not in text:
        raise ValueError("The plugin's backend rules changed; review the NvRTX edit.")
    newline = "\r\n" if "\r\n" in text else "\n"
    return text.replace(DX12_LINE, DX12_LINE + newline + "\t\t\t" + NVAPI_LINE, 1)


def forwarded_denoiser(text):
    """Once FSR has run, its denoiser wrapper stays installed for the session."""
    newline = chr(13) + chr(10) if chr(13) in text else chr(10)
    unreached = UNREACHED_INDIRECT.replace(chr(10), newline)
    forwarded = FORWARDED_INDIRECT.replace(chr(10), newline)
    if forwarded in text:
        return text
    if text.count(unreached) != 1:
        raise ValueError("The plugin's denoiser wrapper changed; review the NvRTX edit.")
    return text.replace(unreached, forwarded)


def swapchain_provider(text):
    """Let another provider use the swap chain while the FSR proxy is disabled."""
    newline = "\r\n" if "\r\n" in text else "\n"
    old = UNCONDITIONAL_PROVIDER.replace("\n", newline)
    new = OPT_IN_PROVIDER.replace("\n", newline)
    if new in text:
        return text
    if text.count(old) != 1:
        raise ValueError("The plugin's swap-chain provider changed; review the edit.")
    return text.replace(old, new)


def windowless_viewport(text):
    """A session with no window must not assert: the plugin simply has no viewport to present to."""
    newline = chr(13) + chr(10) if chr(13) in text else chr(10)
    edits = ((ASSERTED_RESOURCE, CHECKED_RESOURCE), (ASSERTED_CREATED, CHECKED_CREATED))
    for asserted, checked in edits:
        asserted, checked = asserted.replace(chr(10), newline), checked.replace(chr(10), newline)
        if checked in text:
            continue
        if text.count(asserted) != 1:
            raise ValueError("The plugin's viewport code changed; review the edit.")
        text = text.replace(asserted, checked)
    return text


def render_frame_ids(text):
    """CL-701. The render thread advances once per frame, even when several worlds tick."""
    for dest in ("PrepareDescOuter.frameID", "interpolateParams->frameID"):
        old = f"{dest} = View->Family->FrameCounter;"
        new = f"{dest} = GFrameNumberRenderThread;"
        if text.count(old) + text.count(new) != 1:
            raise ValueError("The plugin's frame generation IDs changed. Review the prepare and dispatch paths.")
        text = text.replace(old, new)
    if text.count("ConfigDesc.frameID = interpolateParams->frameID;") != 1:
        raise ValueError("Check that FSR configuration and dispatch still share the same ID.")
    return text


def presentation_time(text, interpolation):
    """CL-716: EI supplies the whole rendered interval on the game view."""
    target, view = ("PrepareDescOuter", "View->") if interpolation else ("FsrDispatchParams", "View.")
    family = view + "Family->"
    prefix = target + ".frameTimeDelta = "
    world = family + "Time.GetDeltaWorldTimeSeconds()"
    real = family + "Time.GetDeltaRealTimeSeconds()"
    old = prefix + world + " * 1000.f;"
    new = prefix + f"(!GIsEditor && {family}bIsMainViewFamily ? {real} : {world}) * 1000.f;"
    if text.count(old) + text.count(new) != 1:
        raise ValueError(f"unrecognized FSR timing for {target}")
    return text.replace(old, new)


def install(plugin, project):
    source = Path(plugin) / "FSR"
    if not (source / "FSR.uplugin").is_file():
        raise SystemExit(f"{source} is not AMD's FSR plugin folder")
    destination = Path(project) / "Plugins/FSR"
    if destination.exists():
        raise SystemExit(f"{destination} already exists")
    destination.parent.mkdir(exist_ok=True)
    shutil.copytree(source, destination, ignore=shutil.ignore_patterns("Binaries", "Intermediate"))
    return refresh(project)


def refresh(project):
    destination = Path(project) / "Plugins/FSR"
    if not (destination / "FSR.uplugin").is_file():
        raise SystemExit(f"{destination} is not an installed AMD FSR plugin")
    edits = (("FSR.uplugin", source_descriptor), (BACKEND_RULES, nvapi_rules), (BACKEND, swapchain_provider),
             (UPSCALER, lambda text: presentation_time(forwarded_denoiser(text), False)),
             (INTERPOLATION, lambda text: presentation_time(render_frame_ids(windowless_viewport(text)), True)))
    changed = {}
    for name, edit in edits:
        path = destination / name
        source = path.read_bytes()
        updated = edit(source.decode("utf-8")).encode("utf-8")
        if updated != source:
            changed[path] = updated
    for path, updated in changed.items():
        path.write_bytes(updated)
    return destination


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--plugin")
    mode.add_argument("--refresh", action="store_true")
    parser.add_argument("--project", required=True)
    args = parser.parse_args()
    print(refresh(args.project) if args.refresh else install(args.plugin, args.project))


if __name__ == "__main__":
    main()
