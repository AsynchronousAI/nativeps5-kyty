#ifndef KYTY_GRAPHICS_HOST_GPU_RENDERER_CACHE_UNMAPHOTDROP_H_
#define KYTY_GRAPHICS_HOST_GPU_RENDERER_CACHE_UNMAPHOTDROP_H_

#include <cstdint>
#include <cstring>

// nps5 unmap-hot-drop: KYTY_UNMAP_HOT_DROP=1 (default off, read once).
//
// A hot page (MemoryTracker: sticky CPU-dirty, writable, compared with its shadow instead of
// faulting) stayed in the hot set when the guest unmapped its range: RenderContext::UnmapMemory
// invalidates the range, which leaves hot bits alone. Until the idle sweep demoted it
// (KYTY_HOT_PAGE_QUIET_FRAMES later), every global settle (BufferCache::SettleHotPages(0, 0) from
// InvalidateContentRevisions: a dispatch or draw with unbounded address writes) write-protected
// and then READ the page to compare it with its shadow. The guest's pages are gone by then:
// an AMM UnmapToPrt of a 64 KiB range was followed by a SIGBUS in memcmp on the GPU thread at a
// page of that range.
//
// With the switch the unmap returns the range's hot pages to normal tracking (CPU-dirty, not hot)
// and forgets their shadows, on the GPU thread, while the pages still exist (the host calls
// unregister_memory before it unmaps). Nothing reads them afterwards: a later settle or hot-page
// collection no longer lists them. A range mapped again starts cold.
//   unset / anything but "1": off (as before).
// Header only, no project includes: tests/UnmapHotDropTests.cpp.

namespace Libs::Graphics::UnmapHotDrop {

// Pure: the switch text (nullptr = unset).
[[nodiscard]] inline bool ParseEnabled(const char* text) noexcept {
	return text != nullptr && std::strcmp(text, "1") == 0;
}

// Pure: the 4 KiB page span [first, end) an unmap of [vaddr, vaddr + size) drops hot state for.
// A page the range only touches partly is included (its mapping changes as a whole host page at
// the least). Empty (first == end) for an empty or overflowing range.
struct Span {
	uint64_t               first = 0;
	uint64_t               end   = 0;
	[[nodiscard]] bool     Empty() const noexcept { return first >= end; }
	[[nodiscard]] uint64_t Bytes() const noexcept { return Empty() ? 0 : end - first; }
};
[[nodiscard]] inline Span PageSpan(uint64_t vaddr, uint64_t size, uint64_t page_size) noexcept {
	if (size == 0 || page_size == 0 || (page_size & (page_size - 1)) != 0 ||
	    size > UINT64_MAX - vaddr || vaddr + size > UINT64_MAX - (page_size - 1)) {
		return {};
	}
	return {vaddr & ~(page_size - 1), (vaddr + size + page_size - 1) & ~(page_size - 1)};
}

} // namespace Libs::Graphics::UnmapHotDrop

#endif /* KYTY_GRAPHICS_HOST_GPU_RENDERER_CACHE_UNMAPHOTDROP_H_ */
