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

#include <cstdlib>
#include <cstring>
#include <initializer_list>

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

} // namespace Libs::Graphics::ExitProgramFlush

#endif /* EMULATOR_SRC_GRAPHICS_HOST_GPU_RENDERER_PIPELINE_EXITPROGRAMFLUSH_H_ */
