#ifndef EMULATOR_SRC_GRAPHICS_HOST_GPU_RENDERER_PIPELINE_EXITPROGRAMFLUSH_H_
#define EMULATOR_SRC_GRAPHICS_HOST_GPU_RENDERER_PIPELINE_EXITPROGRAMFLUSH_H_

// Program cache save on the exits that skip the renderer teardown (KYTY_PROGRAM_CACHE_SAVE_ON_EXIT,
// default on; 0/off/false/no turns it off).
//
// The window-close / Cmd+Q exit (PipelineCache::SaveForClose, the host ends the process right after
// it) and the SIGTERM exit (KYTY_PIPELINE_CACHE_SAVE_ON_TERM, how timed runs end) saved the driver
// pipeline cache and KosmicKrisp's archive, but not the program cache (<title>.programs.bin): its
// own saver writes only after 16 new records or 60 s, so the programs translated in a session's
// last minute were translated again by the next launch. These exits now flush it too, before the
// driver cache (a few hundred ms to ~1 s at normal I/O priority, against several seconds for the
// multi-GB driver cache, so it lands first when a SIGKILL follows the SIGTERM).
//
// ProgramDiskCache::Flush writes only when records were added, to "<file>.tmp", then renames it
// over the file in one step: a kill during the write leaves the previous complete file.
//
// Header only and templated on the cache type, so the tests run it on a stand-in and on the real
// ProgramDiskCache without the renderer. Not in the codegen-version set (the program cache key
// does not change with this file).

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <mutex>
#include <optional>
#include <stop_token>

namespace Libs::Graphics::ExitProgramFlush {

[[nodiscard]] inline bool EnabledFromValue(const char* value) {
	if (value == nullptr || *value == '\0') return true;
	for (const char* off: {"0", "off", "false", "no", "OFF", "FALSE", "NO"}) {
		if (std::strcmp(value, off) == 0) return false;
	}
	return true;
}

// Read once (the exit paths run once).
[[nodiscard]] inline bool Enabled() {
	static const bool enabled = EnabledFromValue(std::getenv("KYTY_PROGRAM_CACHE_SAVE_ON_EXIT"));
	return enabled;
}

enum class Result { Off, NoCache, Flushed, Failed };

[[nodiscard]] inline const char* Name(Result result) {
	switch (result) {
		case Result::Off: return "off (KYTY_PROGRAM_CACHE_SAVE_ON_EXIT=0)";
		case Result::NoCache: return "no program cache";
		case Result::Flushed: return "done";
		case Result::Failed: return "failed";
	}
	return "?";
}

// Cache: anything with `bool Flush()` (ProgramDiskCache: writes pending records, true when nothing
// was pending or the write succeeded).
template <typename Cache>
[[nodiscard]] Result Run(Cache* cache, bool enabled) {
	if (!enabled) return Result::Off;
	if (cache == nullptr) return Result::NoCache;
	return cache->Flush() ? Result::Flushed : Result::Failed;
}

// The SIGTERM flush runs once, from whichever thread gets there first: the term watcher (its own
// thread, so a periodic driver-cache save that is still running, 5-40 s on GTA, does not hold the
// program flush back past the runner's SIGKILL 5 s later) or the driver saver's SIGTERM path
// (which must not pass the signal on before the program flush is done). A later caller waits for
// the first one's result and does not flush again.
class Once {
public:
	struct Outcome {
		Result result;
		bool   ran_here; // false: another thread ran it (this call waited for it)
	};
	template <typename Cache>
	[[nodiscard]] Outcome Run(Cache* cache, bool enabled) {
		uint32_t expected = 0;
		if (m_state.compare_exchange_strong(expected, 1u, std::memory_order_acq_rel)) {
			const auto result = ExitProgramFlush::Run(cache, enabled);
			{
				std::scoped_lock lock(m_mutex);
				m_result = result;
				m_state.store(2u, std::memory_order_release);
			}
			m_done.notify_all();
			return {result, true};
		}
		std::unique_lock lock(m_mutex);
		m_done.wait(lock, [this] { return m_state.load(std::memory_order_acquire) == 2u; });
		return {m_result, false};
	}
	[[nodiscard]] bool Started() const { return m_state.load(std::memory_order_acquire) != 0u; }
	[[nodiscard]] bool Done() const { return m_state.load(std::memory_order_acquire) == 2u; }

private:
	std::atomic<uint32_t>   m_state {0}; // 0 not started, 1 running, 2 done
	std::mutex              m_mutex;
	std::condition_variable m_done;
	Result                  m_result = Result::Off;
};

// The term watcher's loop: polls `requested()` every `poll` until it is true (then runs the flush
// through `once` and returns its outcome) or `stop` is requested (returns nullopt). Signal-safe:
// the SIGTERM handler only sets the flag `requested()` reads; the flush runs on this thread.
template <typename Requested, typename GetCache>
[[nodiscard]] std::optional<Once::Outcome> WatchTerm(const std::stop_token& stop, Once& once,
                                                     Requested requested, GetCache get_cache,
                                                     bool enabled, std::chrono::milliseconds poll) {
	std::mutex                  mutex;
	std::condition_variable_any wake;
	std::unique_lock            lock(mutex);
	while (!stop.stop_requested()) {
		if (requested()) {
			lock.unlock();
			return once.Run(get_cache(), enabled);
		}
		wake.wait_for(lock, stop, poll, [] { return false; });
	}
	return std::nullopt;
}

} // namespace Libs::Graphics::ExitProgramFlush

#endif /* EMULATOR_SRC_GRAPHICS_HOST_GPU_RENDERER_PIPELINE_EXITPROGRAMFLUSH_H_ */
