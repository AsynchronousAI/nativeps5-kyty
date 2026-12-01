// Program cache save on the window-close / Cmd+Q / SIGTERM exits (pipeline/exitProgramFlush.h):
// the switch, the result for each case on a stand-in cache, and the real ProgramDiskCache on
// synthetic records in a temporary directory: an exit flush writes records its periodic saver had
// not written yet, a later launch loads them, and a write cut short (a stale or truncated
// "<file>.tmp") never damages the file. No GPU, no game data.
#include "graphics/host_gpu/renderer/pipeline/exitProgramFlush.h"
#include "graphics/host_gpu/renderer/pipeline/programDiskCache.h"

#include <cstdint>
#include <cstdlib>
#include <memory>
#include <unistd.h>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

using Libs::Graphics::ProgramDiskCache;
namespace Exit = Libs::Graphics::ExitProgramFlush;

int g_failures = 0;

void Expect(bool condition, const char* what) {
	if (!condition) {
		std::printf("ExitProgramFlushTests: failed: %s\n", what);
		g_failures++;
	}
}

struct FakeCache {
	bool ok      = true;
	int  flushes = 0;
	bool Flush() {
		flushes++;
		return ok;
	}
};

void TestSwitch() {
	Expect(Exit::EnabledFromValue(nullptr), "unset = on");
	Expect(Exit::EnabledFromValue(""), "empty = on");
	Expect(Exit::EnabledFromValue("1"), "1 = on");
	Expect(!Exit::EnabledFromValue("0"), "0 = off");
	Expect(!Exit::EnabledFromValue("off"), "off = off");
	Expect(!Exit::EnabledFromValue("false"), "false = off");
	Expect(!Exit::EnabledFromValue("no"), "no = off");
}

void TestRunOnStandIn() {
	FakeCache cache;
	Expect(Exit::Run(&cache, false) == Exit::Result::Off && cache.flushes == 0, "off: no flush");
	Expect(Exit::Run(static_cast<FakeCache*>(nullptr), true) == Exit::Result::NoCache,
	       "no cache: nothing");
	Expect(Exit::Run(&cache, true) == Exit::Result::Flushed && cache.flushes == 1, "on: one flush");
	cache.ok = false;
	Expect(Exit::Run(&cache, true) == Exit::Result::Failed, "a failed write is reported");
	Expect(std::string(Exit::Name(Exit::Result::Flushed)) == "done", "name of a flush");
}

ProgramDiskCache::Settings MakeSettings(const std::filesystem::path& path) {
	ProgramDiskCache::Settings settings;
	settings.path           = path;
	settings.identity       = {1, 2, 3, 4};
	settings.periodic_saves = true; // the real saver runs, but its rules hold a save back (below)
	settings.min_new        = 1000;
	settings.settle_ns      = 3600'000'000'000ull;
	settings.interval_ns    = 3600'000'000'000ull;
	settings.quiet          = true;
	return settings;
}

ProgramDiskCache::SourceKey MakeKey(uint64_t hash, const std::vector<uint32_t>& code) {
	ProgramDiskCache::SourceKeyInputs inputs;
	inputs.stage     = 2;
	inputs.hash      = hash;
	inputs.code_size = static_cast<uint32_t>(code.size());
	inputs.code      = code;
	ProgramDiskCache::SourceKey key;
	ProgramDiskCache::BuildSourceKey(inputs, key);
	return key;
}

void AddProgram(ProgramDiskCache& cache, const ProgramDiskCache::SourceKey& key, uint32_t salt) {
	const std::vector<uint8_t>  plan = {static_cast<uint8_t>(salt), 0x11, 0x22};
	const std::vector<uint8_t>  spec = {static_cast<uint8_t>(salt), 0x33};
	const std::vector<uint8_t>  info = {0x44, static_cast<uint8_t>(salt)};
	const std::vector<uint32_t> spirv(64, 0x07230203u + salt);
	cache.AddSource(key, false, plan);
	cache.AddPermutation(key.digest, 0, spec, info, spirv, {});
}

bool HasProgram(ProgramDiskCache& cache, const ProgramDiskCache::SourceKey& key, uint32_t salt) {
	const std::vector<uint8_t> spec = {static_cast<uint8_t>(salt), 0x33};
	return cache.FindSource(key).has_value() && cache.FindPermutation(key.digest, 0, spec).has_value();
}

void TestRealCache() {
	const auto dir = std::filesystem::temp_directory_path() /
	                 ("kyty_exit_flush_" + std::to_string(static_cast<long>(getpid())));
	std::filesystem::remove_all(dir);
	std::filesystem::create_directories(dir);
	const auto path = dir / "TEST.programs.bin";
	const auto a    = MakeKey(0x1111, {1, 2, 3, 4});
	const auto b    = MakeKey(0x2222, {5, 6, 7, 8, 9});

	// Session 1: one program, and the exit flush (the saver would not save it for an hour).
	{
		auto cache = std::make_unique<ProgramDiskCache>(MakeSettings(path));
		AddProgram(*cache, a, 1);
		Expect(!std::filesystem::exists(path), "the periodic saver held the record back");
		Expect(Exit::Run(cache.get(), true) == Exit::Result::Flushed, "exit flush done");
		Expect(std::filesystem::exists(path), "the exit flush wrote the file");
		Expect(!std::filesystem::exists(path.string() + ".tmp"), "no temporary file left");
		const auto size = std::filesystem::file_size(path);
		Expect(Exit::Run(cache.get(), true) == Exit::Result::Flushed, "a second flush is a no-op");
		Expect(std::filesystem::file_size(path) == size, "nothing pending: file unchanged");
	}
	// Session 2: loads session 1's program, adds one more; a kill in the middle of the next
	// write leaves a truncated temporary file behind.
	{
		ProgramDiskCache cache(MakeSettings(path));
		Expect(HasProgram(cache, a, 1), "session 2 finds session 1's program");
		Expect(cache.GetStats().loaded_permutations == 1, "one permutation loaded");
		AddProgram(cache, b, 2);
		Expect(Exit::Run(&cache, true) == Exit::Result::Flushed, "session 2 exit flush");
	}
	{
		std::ofstream tmp(path.string() + ".tmp", std::ios::binary | std::ios::trunc);
		tmp << "KYPROGC1-truncated-write";
	}
	// Session 3: the truncated temporary file does not matter; both programs are there, and the
	// next flush replaces the stale temporary file.
	{
		ProgramDiskCache cache(MakeSettings(path));
		Expect(HasProgram(cache, a, 1) && HasProgram(cache, b, 2), "both programs after a cut write");
		Expect(cache.GetStats().rejected_records == 0, "no damaged records");
		const auto c = MakeKey(0x3333, {10, 11});
		AddProgram(cache, c, 3);
		Expect(Exit::Run(&cache, true) == Exit::Result::Flushed, "flush over a stale .tmp");
		Expect(!std::filesystem::exists(path.string() + ".tmp"), "stale .tmp replaced and renamed");
	}
	{
		ProgramDiskCache cache(MakeSettings(path));
		Expect(cache.GetStats().loaded_permutations == 3, "three permutations after session 3");
	}
	// Off: nothing written.
	{
		const auto off_path = dir / "OFF.programs.bin";
		{
			ProgramDiskCache cache(MakeSettings(off_path));
			AddProgram(cache, a, 1);
			Expect(Exit::Run(&cache, false) == Exit::Result::Off, "off");
			Expect(!std::filesystem::exists(off_path), "off: no exit write");
		}
	}
	std::filesystem::remove_all(dir);
}

} // namespace

int main() {
	TestSwitch();
	TestRunOnStandIn();
	TestRealCache();
	if (g_failures == 0) {
		std::printf("ExitProgramFlushTests: all passed\n");
		return 0;
	}
	std::printf("ExitProgramFlushTests: %d failure(s)\n", g_failures);
	return 1;
}
