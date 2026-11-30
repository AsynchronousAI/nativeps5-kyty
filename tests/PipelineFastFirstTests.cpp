#include "graphics/host_gpu/renderer/pipeline/pipelineFastFirst.h"
#include "graphics/host_gpu/renderer/pipeline/pipelineStats.h"

#include <atomic>
#include <barrier>
#include <cstdio>
#include <future>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

using namespace Libs::Graphics;

static int g_failed = 0;
#define CHECK(expr)                                                                  \
	do {                                                                             \
		if (!(expr)) {                                                               \
			std::printf("PipelineFastFirstTests: FAILED: %s (line %d)\n", #expr, __LINE__); \
			++g_failed;                                                              \
		}                                                                            \
	} while (0)

int main() {
	// KYTY_PIPELINE_FAST_FIRST values: a number (0 off), or "nvidia" (on for vendor 0x10de only).
	{
		CHECK(!FastFirstForVendor(nullptr, 0x10deu));
		CHECK(!FastFirstForVendor("", 0x10deu));
		CHECK(!FastFirstForVendor("0", 0x10deu));
		CHECK(FastFirstForVendor("1", 0x1002u));
		CHECK(FastFirstForVendor("nvidia", 0x10deu));
		CHECK(!FastFirstForVendor("nvidia", 0x1002u));
		CHECK(!FastFirstForVendor("nvidia", 0x8086u));
		CHECK(!FastFirstForVendor("amd", 0x1002u));
	}

	// Retire list: nothing expires early, expired entries leave in order, age 0 keeps all.
	{
		FastFirstRetireList<int> list;
		list.Add(1, 100);
		list.Add(2, 200);
		list.Add(3, 300);
		CHECK(list.TakeExpired(150, 0).empty());
		CHECK(list.TakeExpired(250, 100).size() == 1);
		CHECK(list.Size() == 2);
		const auto expired = list.TakeExpired(1000, 100);
		CHECK((expired == std::vector<int> {2, 3}));
		CHECK(list.Size() == 0);
		list.Add(4, 10);
		list.Add(5, 20);
		CHECK(list.TakeExpired(5, 1).empty()); // a clock before the entry never expires it
		const auto all = list.TakeAll();
		CHECK((all == std::vector<int> {4, 5}));
		CHECK(list.Size() == 0);
	}

	// Log gate: one claim per interval, even with several threads racing.
	{
		FastFirstLogGate gate(0, 100);
		CHECK(!gate.TryClaim(99));
		CHECK(gate.TryClaim(100));
		CHECK(!gate.TryClaim(150));
		CHECK(gate.TryClaim(200));
		FastFirstLogGate           racing(0, 1000);
		std::atomic<int>           winners {0};
		std::vector<std::thread>   threads;
		std::barrier               go(8);
		for (int i = 0; i < 8; ++i) {
			threads.emplace_back([&] {
				go.arrive_and_wait();
				if (racing.TryClaim(5000)) ++winners;
			});
		}
		for (auto& t: threads) t.join();
		CHECK(winners == 1);
	}

	// Report text carries the counts.
	{
		FastFirstCounters counters;
		counters.graphics_fast = 7;
		counters.compute_fast  = 3;
		counters.swaps         = 9;
		counters.saved_ns      = 2'500'000'000ull;
		const auto text = FormatFastFirst(SnapshotFastFirst(counters, 4));
		CHECK(text.find("10 fast builds (7 graphics, 3 compute") != std::string::npos);
		CHECK(text.find("9 optimized swaps") != std::string::npos);
		CHECK(text.find("saved 2500.0 ms") != std::string::npos);
		CHECK(text.find("4 pending") != std::string::npos);
	}

	// Scheduler: the cap counts reserved plus running work, a released slot is reusable, and the
	// peak is tracked.
	{
		FastFirstScheduler scheduler(2, 3);
		CHECK(scheduler.TryReserve());
		CHECK(scheduler.TryReserve());
		CHECK(scheduler.TryReserve());
		CHECK(!scheduler.TryReserve());
		CHECK(scheduler.Pending() == 3);
		scheduler.Release();
		CHECK(scheduler.TryReserve());
		scheduler.Release();
		scheduler.Release();
		scheduler.Release();
		CHECK(scheduler.Pending() == 0);
		CHECK(scheduler.Peak() == 3);
	}

	// Tasks run in parallel on the workers and release their slots.
	{
		FastFirstScheduler scheduler(2, 8);
		std::barrier       ready(3);
		std::promise<void> release;
		auto               gate = release.get_future().share();
		std::atomic<int>   done {0};
		for (int i = 0; i < 2; ++i) {
			CHECK(scheduler.TryReserve());
			CHECK(scheduler.Submit([&] {
				ready.arrive_and_wait();
				gate.wait();
				++done;
			}));
		}
		ready.arrive_and_wait();
		CHECK(scheduler.Pending() == 2);
		release.set_value();
		scheduler.Stop(10'000);
		CHECK(done == 2);
		CHECK(scheduler.Pending() == 0);
		CHECK(!scheduler.TryReserve());
		CHECK(!scheduler.Submit([] {}));
	}

	// Stop with a drain budget runs queued work; with none it skips it (and reports the skip).
	{
		std::atomic<int> ran {0}, skipped {0};
		FastFirstScheduler scheduler(1, 64);
		std::promise<void> entered, unblock;
		auto               unblocked = unblock.get_future().share();
		CHECK(scheduler.TryReserve());
		CHECK(scheduler.Submit([&] {
			entered.set_value();
			unblocked.wait();
			++ran;
		}));
		entered.get_future().wait();
		for (int i = 0; i < 10; ++i) {
			CHECK(scheduler.TryReserve());
			CHECK(scheduler.Submit([&] { ++ran; }, [&] { ++skipped; }));
		}
		std::thread stopper([&] { scheduler.Stop(0); });
		while (!scheduler.Stopped()) std::this_thread::yield();
		unblock.set_value();
		stopper.join();
		CHECK(ran == 1);     // the running task finished, the queued ones were skipped
		CHECK(skipped == 10);
		CHECK(scheduler.Pending() == 0);
	}
	{
		std::atomic<int> ran {0}, skipped {0};
		FastFirstScheduler scheduler(1, 64);
		std::promise<void> entered, unblock;
		auto               unblocked = unblock.get_future().share();
		CHECK(scheduler.TryReserve());
		CHECK(scheduler.Submit([&] {
			entered.set_value();
			unblocked.wait();
			++ran;
		}));
		entered.get_future().wait();
		for (int i = 0; i < 10; ++i) {
			CHECK(scheduler.TryReserve());
			CHECK(scheduler.Submit([&] { ++ran; }, [&] { ++skipped; }));
		}
		std::thread stopper([&] { scheduler.Stop(60'000); });
		while (!scheduler.Stopped()) std::this_thread::yield();
		unblock.set_value();
		stopper.join();
		CHECK(ran == 11);
		CHECK(skipped == 0);
	}

	// The "Pipelines 10s" line: interval deltas by kind, quiet intervals skipped.
	{
		PipelineStatsValues before;
		before.gfx_fast  = 5;
		before.gfx_cp_ns = 1'000'000;
		PipelineStatsValues now = before;
		CHECK(!PipelineStatsChanged(now, before));
		now.gfx_hit       = 3;
		now.gfx_fast      = 7;
		now.gfx_full      = 1;
		now.cs_fast       = 2;
		now.gfx_cp_ns     = 6'000'000;
		now.cs_cp_ns      = 500'000;
		now.programs      = 4;
		now.journal_built = 9;
		CHECK(PipelineStatsChanged(now, before));
		const auto line = FormatPipelineStats(now, before, 2'500'000, 10.0);
		CHECK(line.find("Pipelines 10s: gfx 6 (hit 3, fast 2, full 1, other 0)") == 0);
		CHECK(line.find("cs 2 (hit 0, fast 2, full 0; prewarmed 0)") != std::string::npos);
		CHECK(line.find("CP wait 5.5 ms (gfx 5.0, cs 0.5;") != std::string::npos);
		CHECK(line.find("worst 2.5)") != std::string::npos);
		CHECK(line.find("shaders 4 ") != std::string::npos);
		CHECK(line.find("journal 9 built") != std::string::npos);
		// A counter that went backwards (another cache instance) reads as zero, not a wrap.
		PipelineStatsValues lower;
		CHECK(FormatPipelineStats(lower, now, 0, 10.0).find("gfx 0 (hit 0") != std::string::npos);
	}

	// Stage pins (Sons of Sparta crash, 2026-11-30): a background optimized compile must not use a
	// shader module that is destroyed after the unoptimized build returns. A fake of the module
	// registry (pipelineCache.cpp ShaderModuleRegistry): registered modules can be pinned, and a
	// destroyed pinned module dies at its last unpin; transient modules (the rect-list TCS/TES)
	// are never registered and are destroyed right after the build.
	{
		struct FakeRegistry {
			struct Info {
				int  pins   = 0;
				bool doomed = false;
			};
			std::mutex          mutex;
			std::map<int, Info> registered;
			std::map<int, bool> alive; // every module ever created
			void Create(int m, bool registered_module) {
				std::scoped_lock lock(mutex);
				alive[m] = true;
				if (registered_module) registered[m] = {};
			}
			bool Pin(int m) {
				std::scoped_lock lock(mutex);
				auto found = registered.find(m);
				if (found == registered.end() || found->second.doomed) return false;
				found->second.pins++;
				return true;
			}
			void Unpin(int m) {
				std::scoped_lock lock(mutex);
				auto found = registered.find(m);
				if (found == registered.end() || --found->second.pins != 0 || !found->second.doomed) return;
				registered.erase(found);
				alive[m] = false;
			}
			void Destroy(int m) { // ShaderModuleRegistry::Destroy, or a plain destroy if unregistered
				std::scoped_lock lock(mutex);
				auto found = registered.find(m);
				if (found != registered.end()) {
					if (found->second.pins != 0) {
						found->second.doomed = true;
						return;
					}
					registered.erase(found);
				}
				alive[m] = false;
			}
			int Pins(int m) {
				std::scoped_lock lock(mutex);
				auto found = registered.find(m);
				return found == registered.end() ? -1 : found->second.pins;
			}
			bool Alive(int m) {
				std::scoped_lock lock(mutex);
				return alive[m];
			}
		} registry;
		const auto pin   = [&](int m) { return registry.Pin(m); };
		const auto unpin = [&](int m) { registry.Unpin(m); };
		constexpr int VS = 1, PS = 2, TCS = 3, TES = 4;
		registry.Create(VS, true);
		registry.Create(PS, true);

		// A rect-list pipeline: VS, transient TCS and TES, PS. Not eligible, and nothing stays pinned.
		registry.Create(TCS, false);
		registry.Create(TES, false);
		{
			const std::vector<int> stages {VS, TCS, TES, PS};
			CHECK(FastFirstStagePins<int>::TryPinAll(stages, pin, unpin) == nullptr);
			CHECK(registry.Pins(VS) == 0);
			CHECK(registry.Pins(PS) == 0);
		}
		registry.Destroy(TCS); // shaders.cpp destroy_tess_modules
		registry.Destroy(TES);

		// An ordinary VS+PS pipeline: pinned while its optimized compile is queued or running. The
		// program cache destroying the VS meanwhile is deferred to the last unpin, so the worker
		// never sees a dead module.
		{
			const std::vector<int> stages {VS, PS};
			auto                   pins = FastFirstStagePins<int>::TryPinAll(stages, pin, unpin);
			CHECK(pins != nullptr);
			CHECK(pins != nullptr && pins->Count() == 2);
			CHECK(registry.Pins(VS) == 1 && registry.Pins(PS) == 1);

			FastFirstScheduler scheduler(1, 4);
			std::promise<void> destroyed;
			auto               destroyed_future = destroyed.get_future().share();
			std::atomic<bool>  saw_alive {false};
			CHECK(scheduler.TryReserve());
			// The capture is the EnqueueGraphics one: the pins move into the task.
			CHECK(scheduler.Submit([&, destroyed_future, pins = std::move(pins)] {
				destroyed_future.wait();
				saw_alive = registry.Alive(VS) && registry.Alive(PS);
			}));
			registry.Destroy(VS); // concurrent program-cache destroy: only doomed
			CHECK(registry.Alive(VS));
			// A doomed module cannot be pinned by a later pipeline.
			CHECK(FastFirstStagePins<int>::TryPinAll(std::vector<int> {VS, PS}, pin, unpin) == nullptr);
			CHECK(registry.Pins(PS) == 1);
			destroyed.set_value();
			scheduler.Stop(1000);
			CHECK(saw_alive.load());
			CHECK(!registry.Alive(VS)); // destroyed at the task's unpin
			CHECK(registry.Pins(PS) == 0);
		}

		// A task dropped at exit (drain deadline passed) still releases its pins.
		{
			registry.Create(5, true);
			FastFirstScheduler scheduler(1, 4);
			std::promise<void> go;
			auto               go_future = go.get_future().share();
			CHECK(scheduler.TryReserve());
			CHECK(scheduler.Submit([go_future] { go_future.wait(); }));
			auto pins = FastFirstStagePins<int>::TryPinAll(std::vector<int> {5}, pin, unpin);
			CHECK(pins != nullptr);
			CHECK(scheduler.TryReserve());
			bool ran = false;
			CHECK(scheduler.Submit([&ran, pins = std::move(pins)] { ran = true; }));
			std::thread release([&] {
				std::this_thread::sleep_for(std::chrono::milliseconds(20));
				go.set_value();
			});
			scheduler.Stop(0);
			release.join();
			CHECK(!ran);
			CHECK(registry.Pins(5) == 0);
		}
		// No stages: nothing to pin.
		CHECK(FastFirstStagePins<int>::TryPinAll(std::vector<int> {}, pin, unpin) != nullptr);
	}

	if (g_failed != 0) {
		std::printf("PipelineFastFirstTests: %d checks failed\n", g_failed);
		return 1;
	}
	std::puts("Pipeline fast-first: retire list, log gate, report, cap, parallelism, drain, the stats line and the stage pins passed");
	return 0;
}
