// Regression test for a gameplay crash: SIGBUS on the GPU thread in memcmp,
// BufferCache::SettleHotPages <- InvalidateContentRevisions, at a page the
// guest had just unmapped (AMM UnmapToPrt). A hot page stayed in the tracker's
// hot set through the unmap, and the next global settle listed it for a compare
// with its shadow. KYTY_UNMAP_HOT_DROP (unmapHotDrop.h,
// BufferCache::DropHotPagesForUnmap): the unmap returns the range's hot pages
// to normal tracking, so no later settle, sweep or collection reaches them.
// CPU-only, no Vulkan; runs on 16 KiB-page hosts (guest protection is a
// recording stub). Synthetic pages only.
//  - the switch text and the page span of an unmap;
//  - as before the fix: the settle lists the unmapped range's hot page (the
//  faulting read);
//  - with the drop: the pages are really unmapped, the settle lists only the
//  other hot page, its
//    compare runs, and no protection change touches the unmapped range.

#include "common/virtualMemory.h"
#include "graphics/host_gpu/memoryTracker.h"
#include "graphics/host_gpu/pageManager.h"
#include "graphics/host_gpu/renderer/cache/unmapHotDrop.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <utility>
#include <vector>

#include <sys/mman.h>
#include <unistd.h>

namespace {

using Libs::Graphics::MemoryTracker;
using Libs::Graphics::PageManager;
using Libs::Graphics::TRACKER_PAGE_SIZE;
namespace Drop = Libs::Graphics::UnmapHotDrop;

void Check(bool value, const char *text) {
  if (!value) {
    std::fprintf(stderr, "UnmapHotDropTests: failed: %s\n", text);
    std::abort();
  }
}

std::mutex g_protect_mutex;
std::vector<std::pair<uint64_t, uint64_t>> g_protect_calls;

bool ProtectTouched(uint64_t address, uint64_t size) {
  std::lock_guard lock(g_protect_mutex);
  return std::any_of(g_protect_calls.begin(), g_protect_calls.end(),
                     [&](const auto &call) {
                       return call.first < address + size &&
                              call.first + call.second > address;
                     });
}

struct Harness {
  explicit Harness(MemoryTracker::FaultPolicy policy)
      : tracker(page_manager, false, policy) {}
  PageManager page_manager;
  MemoryTracker tracker;
};

MemoryTracker::FaultPolicy HotPolicy() {
  MemoryTracker::FaultPolicy policy;
  policy.hot_frames = 1;
  policy.hot_max = 8;
  return policy;
}

// Inside the tracker's guest address space, aligned to the host page.
uint8_t *AllocateGuest(uint64_t size) {
  constexpr uintptr_t first_base = 0x0000000200040000ull;
  constexpr uintptr_t stride = 0x0000000100000000ull;
  for (uintptr_t attempt = 0; attempt < 256; attempt++) {
    auto *wanted = reinterpret_cast<void *>(first_base + attempt * stride);
    void *raw = ::mmap(wanted, size, PROT_READ | PROT_WRITE,
                       MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (raw == wanted) {
      return static_cast<uint8_t *>(raw);
    }
    if (raw != MAP_FAILED) {
      ::munmap(raw, size);
    }
  }
  Check(false, "no free guest address found");
  return nullptr;
}

void UploadAll(MemoryTracker &tracker, uint64_t address, uint64_t size) {
  tracker.ForEachUploadRange(
      address, size, false, [](uint64_t, uint64_t) noexcept {},
      []() noexcept {});
}

// A guest write fault as RenderContext::HandleFault reports it.
void WriteFault(MemoryTracker &tracker, uint64_t address) {
  tracker.InvalidateRegionOnWriteFault(
      address, 1, [] {}, [](uint64_t, uint64_t) noexcept {});
}

// The tracker half of RenderContext::UnmapMemory
// (BufferCache::InvalidateMemory).
void UnmapInvalidate(MemoryTracker &tracker, uint64_t address, uint64_t size) {
  tracker.InvalidateRegion(address, size, [] {});
}

void TestSwitchAndSpan() {
  Check(!Drop::ParseEnabled(nullptr) && !Drop::ParseEnabled("") &&
            !Drop::ParseEnabled("0") && !Drop::ParseEnabled("on") &&
            !Drop::ParseEnabled("11") && Drop::ParseEnabled("1"),
        "switch text");
  constexpr uint64_t Page = 0x1000;
  // An unmap of 64 KiB holds a faulting page near its end (synthetic
  // addresses).
  const auto span = Drop::PageSpan(0x7f00010000ull, 0x10000, Page);
  Check(span.first == 0x7f00010000ull && span.end == 0x7f00020000ull &&
            span.Bytes() == 0x10000 && span.first <= 0x7f0001e000ull &&
            0x7f0001e000ull < span.end,
        "page span of a 64 KiB unmap");
  // Partly covered pages are included.
  const auto part = Drop::PageSpan(0x200010ull, 0x1ff0, Page);
  Check(part.first == 0x200000ull && part.end == 0x202000ull,
        "page span of an unaligned range");
  const auto one = Drop::PageSpan(0x200fffull, 1, Page);
  Check(one.first == 0x200000ull && one.end == 0x201000ull,
        "page span of one byte");
  Check(Drop::PageSpan(0x200000ull, 0, Page).Empty() &&
            Drop::PageSpan(UINT64_MAX - 8, 64, Page).Empty() &&
            Drop::PageSpan(UINT64_MAX - 0x1800, 0x1000, Page).Empty() &&
            Drop::PageSpan(0x200000ull, 0x1000, 0).Empty() &&
            Drop::PageSpan(0x200000ull, 0x1000, 0x1800).Empty() &&
            Drop::PageSpan(0x200000ull, 0, Page).Bytes() == 0,
        "empty spans");
}

// As before the fix (and with the switch off): what the global settle hands its
// caller.
void TestSettleListsUnmappedHotPage() {
  Harness harness(HotPolicy());
  auto &tracker = harness.tracker;
  const auto page = TRACKER_PAGE_SIZE;
  const auto size = page * 8;
  auto *memory = AllocateGuest(size);
  const auto address = reinterpret_cast<uint64_t>(memory);

  UploadAll(tracker, address, size);
  WriteFault(tracker, address + page);
  Check(tracker.HotPageCount() == 1 &&
            tracker.IsRegionHot(address + page, page),
        "page was not promoted");
  UnmapInvalidate(tracker, address, page * 4);
  Check(tracker.IsRegionHot(address + page, page),
        "an unmap's invalidation alone demoted the hot page (the premise of "
        "the fix changed)");
  const auto listed = tracker.SettleHotPages(0, 0);
  Check(listed.size() == 1 && listed[0] == address + page,
        "the settle did not list the unmapped range's hot page");
  tracker.UntrackMemory(address, size);
  ::munmap(memory, size);
}

void TestDropKeepsSettleOffUnmappedPages() {
  Harness harness(HotPolicy());
  auto &tracker = harness.tracker;
  const auto page = TRACKER_PAGE_SIZE;
  const auto host = static_cast<uint64_t>(::sysconf(_SC_PAGESIZE));
  const auto pages = std::max<uint64_t>(host / page, 1) * 2; // two host pages
  const auto half = page * (pages / 2);
  const auto size = page * pages;
  auto *memory = AllocateGuest(size);
  const auto address = reinterpret_cast<uint64_t>(memory);

  UploadAll(tracker, address, size);
  const auto gone_hot =
      address + half - page; // last tracker page of the first host page
  const auto kept_hot = address + half; // first tracker page of the second
  WriteFault(tracker, gone_hot);
  WriteFault(tracker, kept_hot);
  Check(tracker.HotPageCount() == 2, "pages were not promoted");

  // The unmap, as RenderContext::UnmapMemory with the switch: drop, then
  // invalidate. The guest range is not page-aligned here; the span is.
  const auto span = Drop::PageSpan(address + 0x10, half - 0x20, page);
  Check(span.first == address && span.end == address + half,
        "span of the unmapped range");
  tracker.DemoteHotPages(span.first, span.Bytes());
  UnmapInvalidate(tracker, address, half);
  Check(tracker.HotPageCount() == 1 && !tracker.IsRegionHot(address, half) &&
            tracker.IsRegionHot(kept_hot, page),
        "exactly the unmapped range's hot page must leave the hot set");
  Check(tracker.IsRegionCpuModified(gone_hot, page),
        "a dropped page must stay CPU-dirty (uploaded again if the range is "
        "mapped again)");

  // The guest's pages go away for real. From here on nothing may read them or
  // change their protection.
  Check(::munmap(memory, half) == 0, "munmap of the first half failed");
  {
    std::lock_guard lock(g_protect_mutex);
    g_protect_calls.clear();
  }
  const auto listed = tracker.SettleHotPages(0, 0);
  Check(listed.size() == 1 && listed[0] == kept_hot,
        "a global settle listed a page of the unmapped range");
  // BufferCache::SettleHotPages: every listed page is compared with its shadow.
  std::vector<uint8_t> shadow(page, 0);
  for (const auto address_listed : listed) {
    Check(address_listed >= address + half,
          "a listed page lies in the unmapped range");
    Check(std::memcmp(shadow.data(),
                      reinterpret_cast<const void *>(address_listed),
                      page) == 0,
          "fresh page did not compare equal");
  }
  tracker.SweepHotPages(0);
  Check(tracker.SettleHotPages(0, 0).empty() && tracker.HotPageCount() == 0,
        "hot pages left after the settle");
  Check(!ProtectTouched(address, half),
        "a protection change reached the unmapped range after the drop");

  // A drop with nothing hot, and over a range the tracker never saw, changes
  // nothing.
  tracker.DemoteHotPages(address + half, half);
  tracker.DemoteHotPages(0x0000000300000000ull, 0x10000);
  Check(tracker.HotPageCount() == 0, "empty drops changed the hot count");

  tracker.UntrackMemory(address + half, half);
  ::munmap(memory + half, half);
}

} // namespace

namespace Libs::LibKernel::Memory {

// The tests run as the host process that owns guest memory; protection calls
// are recorded.
bool HostedActive() noexcept { return true; }

bool ProtectGuestHostMemory(uint64_t vaddr, uint64_t size,
                            Common::VirtualMemory::Mode) {
  std::lock_guard lock(g_protect_mutex);
  g_protect_calls.emplace_back(vaddr, size);
  return true;
}

} // namespace Libs::LibKernel::Memory

int main() {
  TestSwitchAndSpan();
  TestSettleListsUnmappedHotPage();
  TestDropKeepsSettleOffUnmappedPages();
  std::puts("UnmapHotDropTests: all cases passed");
  return 0;
}
