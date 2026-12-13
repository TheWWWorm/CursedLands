#pragma once
// AMD FSR's player rules (platform/fsr_graphics.gd FsrGraphics, ui/options_panel.gd): what each
// row needs, which upscaler owns the frame, and when frames may be generated. Header only.
#include <array>
#include <string>
#include <vector>

namespace ei {
namespace fsr {

// What this build and machine offer. Without the plugin everything is false.
struct Facts {
	bool engine = false;  // the plugin is in the build and loaded
	bool api = false;     // Direct3D 12 on a real GPU
	bool sr3 = false, sr4 = false, fg3 = false, fg4 = false;
};

// FsrGraphics.SCALES: the view's fraction of the window per fsr_quality row.
constexpr std::array<float, 4> Scales = {1.0f, 2.0f / 3.0f, 1.0f / 1.7f, 0.5f};
inline float scale(int quality) { return Scales[size_t(quality < 0 ? 0 : quality > 3 ? 3 : quality)]; }
// r.FidelityFX.FSR.Sharpness (RCAS) per fsr_quality row. The plugin's default 0 left the upscaled view soft next to the
// crisp unit previews (owner, 2026-11-16); native AA (row 0) draws every pixel and takes none.
constexpr float UpscaleSharpness = 0.3f;
inline float sharpness(int quality) { return scale(quality) < 1.0f ? UpscaleSharpness : 0.0f; }

enum class Block {
	None,
	NotInBuild,   // UNAVAILABLE
	NeedsApi,     // NEED_API
	NeedsUpscaler,// NEED_SR
	NeedsFrames,  // NEED_FG
	SelectFirst,  // ENABLE_SR
	DlssSelected, // RtxGraphics.selected: the two upscalers exclude each other
	Launch,       // a launch option owns the upscaler
};

inline bool upscalerSupported(const Facts& f, int version) { return version == 1 ? f.sr3 : version == 2 ? f.sr4 : f.sr3 || f.sr4; }
inline bool framesSupported(const Facts& f, int version) { return version == 1 ? f.fg3 : version == 2 ? f.fg4 : f.fg3 || f.fg4; }

// FsrGraphics.reason_for, with the upscaler exclusion the Screen rows of this port need.
inline Block blockUpscaling(const Facts& f, int version, bool dlssSelected, bool launch) {
	if (!f.engine) return Block::NotInBuild;
	if (!f.api) return Block::NeedsApi;
	if (launch) return Block::Launch;
	if (dlssSelected) return Block::DlssSelected;
	return upscalerSupported(f, version) ? Block::None : Block::NeedsUpscaler;
}
inline Block blockQuality(const Facts& f, int version, bool dlssSelected, bool launch) {
	const Block b = blockUpscaling(f, version, dlssSelected, launch);
	if (b != Block::None) return b;
	return version > 0 ? Block::None : Block::SelectFirst;
}
inline Block blockFrames(const Facts& f, int version) {
	if (!f.engine) return Block::NotInBuild;
	if (!f.api) return Block::NeedsApi;
	return framesSupported(f, version) ? Block::None : Block::NeedsFrames;
}

// FsrGraphics.sr_active: DLSS, when selected, keeps the frame.
inline bool upscalingActive(const Facts& f, int version, bool dlssSelected, bool launch) {
	return version > 0 && blockUpscaling(f, version, dlssSelected, launch) == Block::None;
}

// The selectable versions of a row ("Unavailable versions are disabled"), Off first.
inline std::vector<int> upscalingChoices(const Facts& f) {
	std::vector<int> c = {0};
	if (f.sr3) c.push_back(1);
	if (f.sr4) c.push_back(2);
	return c;
}
inline std::vector<int> framesChoices(const Facts& f) {
	std::vector<int> c = {0};
	if (f.fg3) c.push_back(1);
	if (f.fg4) c.push_back(2);
	return c;
}
// UPS-6f40884: a stored frame-generation version this computer cannot run (FSR 4 on an NVIDIA GPU, one a driver
// dropped): the row reads Off, but the early module installs FSR's swap chain for any stored value at every start and
// so blocks DLSS frame generation. Once the facts are known (the plugin on Direct3D 12) it is stored as Off. A build
// without FSR, another API or a null renderer leaves the stored value for a computer that can run it.
inline bool storedFramesStale(const Facts& f, int stored) {
	if (stored <= 0 || !f.engine || !f.api) return false;
	for (int id : framesChoices(f))
		if (id == stored) return false;
	return true;
}

// r.FidelityFX.FSR.RequestProvider picks the upscaler's major version. Frame generation's
// override only reaches FSR 3 (the plugin ignores 4 and above): 0 is its best provider, the ML
// one on hardware that has it, so FSR 4 means "no override" and is offered only with fg4.
inline int upscalerProvider(int version) { return version == 2 ? 4 : 3; }
inline int framesProvider(int version) { return version == 1 ? 3 : 0; }
// FsrGraphics._process: the frame generation request is the option's version while the gate is open (0 closed),
// and the adapter writes whenever it changes, a provider-only change too (AUD-c4942a9: only on/off was compared,
// so FSR 3.1 -> FSR 4 kept the old provider until the gate closed and opened again).
struct FramesState {
	int request = 0;
	struct Write {
		bool any = false, enabled = false;
		int provider = 0;
	};
	Write update(bool open, int option) {
		const int next = open && option > 0 ? option : 0;
		Write w;
		if (next == request) return w;
		request = next;
		w.any = true;
		w.enabled = next > 0;
		w.provider = framesProvider(next);
		return w;
	}
};

// FsrGraphics.campaign_gate and _process: frames are generated only in the live campaign view. CL-565: an open HUD
// panel (Tab objectives, the journal, the Esc menu) and a pause no longer stop generation: each stop and restart
// changed the frame generator's latency and skipped presents, which made the UI blink, and both providers keep the UI
// out of the generated frames themselves (Streamline's UI colour and HUD-less tags, FSR's UI extraction). hudPanel
// and paused stay as facts for the diagnostics. A conversation still stops it: its shots cut the camera.
struct Gate {
	bool option = false;      // fsr_frame_generation > 0
	bool supported = false;   // blockFrames == None
	bool swapchain = false;   // the frame-pacing swap chain exists (it needs a restart to appear)
	bool campaignView = false;
	bool loading = false;
	bool movie = false;
	bool hudPanel = false;      // diagnostics only (CL-565)
	bool paused = false;        // diagnostics only (CL-565)
	bool focused = false;
	bool conversation = false;  // a conversation or briefing on this seat
};
inline std::vector<std::string> blockers(const Gate& g) {
	std::vector<std::string> b;
	if (!g.campaignView) b.push_back("no_active_campaign_view");
	if (g.loading) b.push_back("loading");
	if (g.movie) b.push_back("movie");
	if (g.conversation) b.push_back("conversation");
	if (!g.option) b.push_back("option_off");
	if (!g.supported) b.push_back("unsupported");
	if (!g.swapchain) b.push_back("restart_required");
	if (!g.focused) b.push_back("window_unfocused");
	return b;
}
inline bool generates(const Gate& g) { return blockers(g).empty(); }

// The FPS counter's second line belongs to a session generating frames; without a measurement
// yet it says so rather than repeating the rendered rate (frame_rate_meter.gd).
inline bool showsPresented(bool generating) { return generating; }

// The swap chain is chosen before the first window: a player not generating frames keeps the
// engine's ordinary one, so nothing changes for them.
inline bool wantsSwapChain(int frameGeneration, const Facts& f) { return frameGeneration > 0 && f.engine; }
// So a session that started without that swap chain cannot generate frames until the game restarts.
// frameGeneration is the value the player is choosing, not the saved one: the row's help says so while the
// choice is still pending.
inline bool restartNeeded(int frameGeneration, const Facts& f, bool swapchain) { return wantsSwapChain(frameGeneration, f) && !swapchain; }
// The message box after the check mark: frame generation newly chosen (or another version) in such a session.
// Before 2026-11-14 the restart was only a line in the row's help, written from the saved value, so a player
// choosing FSR frame generation never saw it.
inline bool restartNotice(int before, int after, const Facts& f, bool swapchain) { return after != before && restartNeeded(after, f, swapchain); }

// The upscaler a player who never chose one gets (owner, 2026-11-08): DLSS where it runs, else FSR 4
// where it runs, else none, which leaves q_aa's TSR. The quality follows NVIDIA's own Auto mode by
// the output's height: Quality up to 1440 lines, Performance up to 2160, Ultra Performance above
// (FSR has no Ultra Performance row: Performance). rtx and fsrQuality are the option rows' values.
struct AutoUpscale { int rtx = 0; int fsr = 0; int fsrQuality = 1; };
inline AutoUpscale autoUpscale(bool dlss, const Facts& f, bool launch, int height, int savedQuality = -1) {
	AutoUpscale a;
	if (launch) return a;
	const int step = height <= 1440 ? 0 : height <= 2160 ? 1 : 2;
	if (dlss) a.rtx = step == 0 ? 2 : step == 1 ? 4 : 5;
	else if (blockUpscaling(f, 2, false, false) == Block::None) {
		a.fsr = 2;
		a.fsrQuality = savedQuality >= 0 && savedQuality <= 3 ? savedQuality : (step == 0 ? 1 : 3);
	}
	return a;
}

}  // namespace fsr
}  // namespace ei
