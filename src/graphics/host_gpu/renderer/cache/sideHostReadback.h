#ifndef EMULATOR_SRC_GRAPHICS_HOST_GPU_RENDERER_CACHE_SIDEHOSTREADBACK_H_
#define EMULATOR_SRC_GRAPHICS_HOST_GPU_RENDERER_CACHE_SIDEHOSTREADBACK_H_

// nps5 side-host-readback: the decision of a host readback (BufferCache::TryHostReadback), shared
// by the write-fault drain (KYTY_FAULT_HOST_READBACK) and the command processor's side-readback
// reads (KYTY_SIDE_HOST_READBACK).
//
// KosmicKrisp has one memory type (host-visible, coherent, device-local), so GPU-written buffer
// bytes can be copied on the CPU from the mapped device buffer once every writer completed. The
// side readback instead records a GPU copy at the end of the one queue and waits for it: for the
// whole queued backlog, even when the bytes' writer finished long ago.
//
// KYTY_SIDE_HOST_READBACK (live, default off; GPU thread reads on the side path only):
//   1  host copy when every writer of the window's GPU-dirty bytes is known complete;
//   2  also when the newest writer is submitted but not complete: wait for the WRITER's tick
//      (not the backlog behind it), then host copy;
//   3  evaluate and count only, always side readback (stats for the off arm).
// Never when the newest writer is in the unsubmitted recording, an address-writing shader is not
// known complete, a publication or side readback is pending over the window, or an image the GPU
// wrote overlaps it: those keep the side readback.
//
// Header only, no project includes, so the unit test builds it alone.

#include <cstdint>

namespace Libs::Graphics::SideHostReadback {

enum class Mode : uint8_t {
	Off        = 0,
	Complete   = 1, // host copy only when every writer is complete
	WaitWriter = 2, // also wait for a submitted writer's tick, then host copy
	CountOnly  = 3, // count eligibility, never copy
};

// "1", "2", "3" select the mode; anything else (unset, "0", "on") is off.
[[nodiscard]] inline Mode ParseMode(const char* value) {
	if (value == nullptr || value[0] == '\0' || value[1] != '\0') {
		return Mode::Off;
	}
	switch (value[0]) {
		case '1': return Mode::Complete;
		case '2': return Mode::WaitWriter;
		case '3': return Mode::CountOnly;
		default: return Mode::Off;
	}
}

enum class Action : uint8_t {
	SideReadback,       // keep the existing path (side readback / drain)
	HostCopy,           // copy from the mapped device buffer now
	WaitWriterThenCopy, // wait for the newest writer's tick, then copy
	CountOnly,          // eligible, but mode 3: counted, side readback
};

// Refusal order and indices match the "refused:" fields of the 10 s reports.
enum class Refusal : uint8_t {
	Unbounded     = 0, // an address-writing shader is not known complete
	Pending       = 1, // a backing publication or side readback is pending over the window
	Image         = 2, // a GPU-written image overlaps the window
	NoDirty       = 3, // the window holds no exact GPU-dirty bytes
	CurrentWriter = 4, // the newest writer is in the unsubmitted recording
	QueuedWriter  = 5, // the newest writer is submitted, not complete (modes 1 and 3)
	Map           = 6, // the buffer could not be read on the host (sparse, imported, ...)
	Count         = 7,
	None          = 8,
};

struct Inputs {
	Mode     mode                = Mode::Off;
	uint64_t newest_write_tick   = 0;     // max write tick of the window's GPU-dirty bytes
	uint64_t current_tick        = 0;     // the unsubmitted recording's tick
	uint64_t known_done_tick     = 0;     // newest tick known complete on the GPU
	bool     unbounded_pending   = false; // address-writing shader not known complete
	bool     pending_publication = false; // publication or side readback over the window
	bool     gpu_image           = false; // GPU-written image over the window
	bool     has_dirty           = false; // any exact GPU-dirty bytes in the window
};

struct Decision {
	Action  action  = Action::SideReadback;
	Refusal refusal = Refusal::None;
};

[[nodiscard]] constexpr Decision Decide(const Inputs& in) {
	if (in.mode == Mode::Off) {
		return {Action::SideReadback, Refusal::None};
	}
	if (in.unbounded_pending) {
		return {Action::SideReadback, Refusal::Unbounded};
	}
	if (in.pending_publication) {
		return {Action::SideReadback, Refusal::Pending};
	}
	if (in.gpu_image) {
		return {Action::SideReadback, Refusal::Image};
	}
	if (!in.has_dirty) {
		return {Action::SideReadback, Refusal::NoDirty};
	}
	if (in.newest_write_tick > in.known_done_tick) {
		if (in.newest_write_tick >= in.current_tick) {
			return {Action::SideReadback, Refusal::CurrentWriter};
		}
		if (in.mode == Mode::WaitWriter) {
			return {Action::WaitWriterThenCopy, Refusal::None};
		}
		return {Action::SideReadback, Refusal::QueuedWriter};
	}
	if (in.mode == Mode::CountOnly) {
		return {Action::CountOnly, Refusal::None};
	}
	return {Action::HostCopy, Refusal::None};
}

// Ticks of GPU backlog a writer wait skips compared to the side copy, which runs behind every
// submitted tick (current - 1): how far the writer is ahead of nothing, i.e. behind the backlog.
[[nodiscard]] constexpr uint64_t BacklogTicksSkipped(uint64_t newest_write_tick,
                                                     uint64_t current_tick) {
	return current_tick > newest_write_tick + 1 ? current_tick - 1 - newest_write_tick : 0;
}

} // namespace Libs::Graphics::SideHostReadback

#endif // EMULATOR_SRC_GRAPHICS_HOST_GPU_RENDERER_CACHE_SIDEHOSTREADBACK_H_
