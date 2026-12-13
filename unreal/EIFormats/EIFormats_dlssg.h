#pragma once
// NVIDIA DLSS frame generation (platform/rtx_graphics.gd RtxGraphics, rtx_frame_generation):
// the row's reason (reason_for) and the per-frame gate shares FsrGraphics.campaign_gate's view.
// Pure rules; the Streamline calls live in EIDlssFG.
namespace ei::dlssg {
// CL-717: count distinct rendered frames reporting multiple presents. A mode
// request or a stale measurement on one frame cannot demonstrate recovery.
struct PresentWindow {
    unsigned frame = 0, samples = 0;
    double start = 0, last = 0;
    bool seen = false;
    bool observe(unsigned rendered, double now, bool generated) {
        if (seen && rendered == frame) return false;
        frame = rendered;
        seen = true;
        if (!generated || now - last > .25 || now < last) samples = 0;
        if (!generated) return false;
        if (!samples++) start = now;
        last = now;
        return samples >= 3 && now - start >= .25;
    }
};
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
// CL-556: a frame counts at most MaxFrameSeconds towards StallSeconds. On an RTX 4090 Laptop's first launch, generation
// started just before a 13 s map load and DLSS-G setup; that one frame met StallSeconds, so the stall came 120 frames
// later, before Streamline reported its first generated present (about 120 frames after the switch), and generation
// stayed off for the session in a still view.
constexpr int StallFrames = 120;
constexpr double StallSeconds = 5.0;
constexpr double MaxFrameSeconds = 0.25;
constexpr int StallsToFail = 3;
// CL-643: a stall in a still view was held until the view changed, which in a still view never comes. At 4K path
// tracing (about 40 rendered fps) DLSS-G once presented nothing for the first 5 s after a reload, and generation stayed
// off for the rest of the session without a word. A held stall is now retried after RetrySeconds as well; the retries
// count towards StallsToFail, so a view where Streamline never generates still ends in the reported failure.
// CL-665: the count lasted the whole session at one window size, so three separate stalls, each followed by working
// generation, ended it for good ("Restart the game to retry"). StallFrames generated presents in a row, or the player
// turning the option off, now start the count again.
constexpr double RetrySeconds = 10.0;
struct Watch {
	int frames = 0;      // rendered frames since the last generated present
	double since = 0.0;  // when the last generated present (or the start) was seen, moved on past each hitch's excess
	double last = 0.0;   // the previous observed frame
	int stalls = 0;      // stalls at the current window size since generation last worked
	int good = 0;        // generated presents in a row
	bool held = false;   // generation held off by a stall until the view changes or RetrySeconds pass
	double heldAt = 0.0; // when the stall began holding
};
// Generation was switched on: count from now.
inline void start(Watch& w, double now) { w.frames = 0; w.since = now; w.last = now; }
// One rendered frame while generation is on; generated: the last present included a generated frame. True on a stall.
inline bool observe(Watch& w, bool generated, double now) {
	if (generated) {
		start(w, now);
		if (++w.good >= StallFrames) w.stalls = 0;
		return false;
	}
	w.good = 0;
	if (now - w.last > MaxFrameSeconds) w.since += now - w.last - MaxFrameSeconds;
	w.last = now;
	if (++w.frames < StallFrames || now - w.since < StallSeconds) return false;
	w.held = true;
	w.heldAt = now;
	++w.stalls;
	return true;
}
// A held stall is retried once RetrySeconds have passed (CL-643), unless the stalls already make a failure.
inline bool retryDue(Watch& w, double now) {
	if (!w.held || w.stalls >= StallsToFail || now - w.heldAt < RetrySeconds) return false;
	w.held = false;
	return true;
}
// The view changed: retry. A new window size is a new attempt, so its stalls count afresh.
inline void viewChanged(Watch& w, bool resized) {
	w.held = false;
	if (resized) w.stalls = 0;
}
// The player turned the option off: turning it on again is a new attempt (CL-665).
inline void turnedOff(Watch& w) { viewChanged(w, true); }
inline bool failed(const Watch& w) { return w.stalls >= StallsToFail; }
}
