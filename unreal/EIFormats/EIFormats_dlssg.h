#pragma once
// NVIDIA DLSS frame generation (platform/rtx_graphics.gd RtxGraphics, rtx_frame_generation):
// the row's reason (reason_for) and the per-frame gate shares FsrGraphics.campaign_gate's view.
// Pure rules; the Streamline calls live in EIDlssFG.
namespace ei::dlssg {
struct Facts {
	bool engine = false;        // this build has Streamline's DLSS-G (the NvRTX engine)
	bool sr = false;            // DLSS itself runs on this GPU and driver
	bool fg = false;            // Streamline reports DLSS-G supported (RTX 40 or newer, driver, GPU scheduling)
	bool reflex = false;        // NVIDIA Reflex, which DLSS-G needs
	bool runtimeError = false;  // the runtime stopped after it started
};
enum class Block { None, Unavailable, NeedSr, NeedFg, FailedFg, EnableSr };
inline Block block(const Facts& f, int upscaling) {
	if (!f.engine) return Block::Unavailable;
	if (!f.sr) return Block::NeedSr;
	if (f.runtimeError) return Block::FailedFg;
	if (!f.fg || !f.reflex) return Block::NeedFg;
	if (upscaling <= 0) return Block::EnableSr;
	return Block::None;
}
// RtxGraphics' texts, English: EIText translates them.
inline const char* text(Block b) {
	switch (b) {
	case Block::Unavailable: return "This build does not include NVIDIA DLSS.";
	case Block::NeedSr: return "DLSS is unavailable on this GPU or driver, or its runtime could not be loaded.";
	case Block::NeedFg: return "Frame generation is unavailable. Check GPU compatibility, the driver and Windows GPU scheduling.";
	case Block::FailedFg: return "Frame generation stopped after a runtime error. Restart the game to retry.";
	case Block::EnableSr: return "Select DLSS or DLAA first.";
	default: return nullptr;
	}
}
// Streamline's 2X mode: one generated frame per rendered frame, as Godot's bridge asks.
constexpr int GeneratedPerRendered = 1;

// The presentation watchdog (EIDlssFG's gate) while generation is on. Streamline also stops generating without an
// error (a view below its minimum size, which it does not export), and one long hitch is a single frame, so before
// 2026-11-23 any five seconds without a generated frame ended generation for the session (UPS-72d1cea). Now a stall
// needs StallFrames rendered frames and StallSeconds both without a generated present. A stall holds generation off
// until the view changes (a gate block, a resize), which retries; only StallsToFail stalls at one window size are a
// runtime failure, and a new size starts the count again.
constexpr int StallFrames = 120;
constexpr double StallSeconds = 5.0;
constexpr int StallsToFail = 3;
struct Watch {
	int frames = 0;      // rendered frames since the last generated present
	double since = 0.0;  // when the last generated present (or the start) was seen
	int stalls = 0;      // stalls at the current window size
	bool held = false;   // generation held off by a stall until the view changes
};
// Generation was switched on: count from now.
inline void start(Watch& w, double now) { w.frames = 0; w.since = now; }
// One rendered frame while generation is on; generated: the last present included a generated frame. True on a stall.
inline bool observe(Watch& w, bool generated, double now) {
	if (generated) {
		start(w, now);
		return false;
	}
	if (++w.frames < StallFrames || now - w.since < StallSeconds) return false;
	w.held = true;
	++w.stalls;
	return true;
}
// The view changed: retry. A new window size is a new attempt, so its stalls count afresh.
inline void viewChanged(Watch& w, bool resized) {
	w.held = false;
	if (resized) w.stalls = 0;
}
inline bool failed(const Watch& w) { return w.stalls >= StallsToFail; }
}
