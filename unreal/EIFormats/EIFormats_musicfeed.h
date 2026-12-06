// The music deck's feed cursor between the game thread and the audio callback (AUD-429492c).
//
// The callback reads the cursor, queues a block and publishes the cursor after it. A rewind or a seek
// written straight into the cursor by the game thread could be overwritten by a callback already
// past its read (it published frame 12,288 after the rewind wrote 0). So only the callback writes the
// cursor: the game thread posts a seek, and the callback's next block starts there. Godot asks its
// player to seek (music_system.gd), which the player applies on its own thread the same way.
#pragma once
#include <algorithm>
#include <atomic>
#include <cstdint>

namespace ei {
namespace music {

struct FeedCursor {
	struct Block { int64_t at = 0, frames = 0; };

	// Game thread: the next block starts at `at` (clamped to the track).
	void seek(int64_t at, int64_t total) { pending_.store(std::clamp<int64_t>(at, 0, std::max<int64_t>(total, 0))); }
	// Audio callback: the block to queue (frames 0 at the end of the data). A posted seek applies first.
	Block take(int64_t want, int64_t total) {
		const int64_t seekTo = pending_.exchange(-1);
		if (seekTo >= 0) cursor_.store(seekTo);
		const int64_t at = cursor_.load();
		return {at, std::max<int64_t>(0, std::min(want, total - at))};
	}
	// Audio callback, after queueing the block take() gave.
	void fed(const Block& b) { cursor_.store(b.at + b.frames); }
	// Frames fed so far, or the posted seek's place while it waits for the callback.
	int64_t fedFrames() const {
		const int64_t seekTo = pending_.load();
		return seekTo >= 0 ? seekTo : cursor_.load();
	}
	bool seekPending() const { return pending_.load() >= 0; }

private:
	std::atomic<int64_t> cursor_{0};
	std::atomic<int64_t> pending_{-1};
};

} // namespace music
} // namespace ei
