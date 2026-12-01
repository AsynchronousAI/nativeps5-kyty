// nps5 side-host-readback: KYTY_SIDE_HOST_READBACK decision
// (renderer/cache/sideHostReadback.h): mode parse, the guards in order, writer
// state per mode, backlog ticks. Synthetic ticks only.
#include "graphics/host_gpu/renderer/cache/sideHostReadback.h"

#include <cstdio>
#include <initializer_list>

using namespace Libs::Graphics::SideHostReadback;

static int g_failures = 0;

static void Check(bool ok, const char *what) {
  if (!ok) {
    std::printf("FAIL: %s\n", what);
    g_failures++;
  }
}

static bool Is(const Decision &d, Action action, Refusal refusal) {
  return d.action == action && d.refusal == refusal;
}

// Eligible baseline: dirty bytes whose writer (tick 90) completed (known 95),
// current 100.
static Inputs Ready(Mode mode) {
  Inputs in;
  in.mode = mode;
  in.newest_write_tick = 90;
  in.current_tick = 100;
  in.known_done_tick = 95;
  in.has_dirty = true;
  return in;
}

static void TestParse() {
  Check(ParseMode(nullptr) == Mode::Off && ParseMode("") == Mode::Off &&
            ParseMode("0") == Mode::Off && ParseMode("on") == Mode::Off &&
            ParseMode("4") == Mode::Off && ParseMode("12") == Mode::Off,
        "parse: default off, unknown values off");
  Check(ParseMode("1") == Mode::Complete &&
            ParseMode("2") == Mode::WaitWriter &&
            ParseMode("3") == Mode::CountOnly,
        "parse: 1 complete, 2 wait writer, 3 count only");
}

static void TestOff() {
  Check(Is(Decide(Ready(Mode::Off)), Action::SideReadback, Refusal::None),
        "off: eligible read keeps the side readback, nothing counted");
}

static void TestWritersDone() {
  Check(Is(Decide(Ready(Mode::Complete)), Action::HostCopy, Refusal::None),
        "mode 1: all writers done -> host copy");
  Check(Is(Decide(Ready(Mode::WaitWriter)), Action::HostCopy, Refusal::None),
        "mode 2: all writers done -> host copy, no wait");
  Check(Is(Decide(Ready(Mode::CountOnly)), Action::CountOnly, Refusal::None),
        "mode 3: all writers done -> counted, side readback");
  auto edge = Ready(Mode::Complete);
  edge.newest_write_tick = edge.known_done_tick;
  Check(Is(Decide(edge), Action::HostCopy, Refusal::None),
        "writer tick == known done tick counts as complete");
}

static void TestQueuedWriter() {
  auto in = Ready(Mode::Complete);
  in.newest_write_tick = 97; // submitted (< current 100), not known done (95)
  Check(Is(Decide(in), Action::SideReadback, Refusal::QueuedWriter),
        "mode 1: queued writer -> side readback");
  in.mode = Mode::WaitWriter;
  Check(Is(Decide(in), Action::WaitWriterThenCopy, Refusal::None),
        "mode 2: queued writer -> wait for the writer tick, then copy");
  in.mode = Mode::CountOnly;
  Check(Is(Decide(in), Action::SideReadback, Refusal::QueuedWriter),
        "mode 3: queued writer -> counted as queued, side readback");
}

static void TestCurrentWriter() {
  for (const auto mode : {Mode::Complete, Mode::WaitWriter, Mode::CountOnly}) {
    auto in = Ready(mode);
    in.newest_write_tick = 100; // the unsubmitted recording
    Check(Is(Decide(in), Action::SideReadback, Refusal::CurrentWriter),
          "writer in the current recording -> side readback in every mode");
    in.newest_write_tick = 101;
    Check(Is(Decide(in), Action::SideReadback, Refusal::CurrentWriter),
          "writer beyond the current tick -> side readback");
  }
}

static void TestGuards() {
  for (const auto mode : {Mode::Complete, Mode::WaitWriter, Mode::CountOnly}) {
    auto unbounded = Ready(mode);
    unbounded.unbounded_pending = true;
    Check(Is(Decide(unbounded), Action::SideReadback, Refusal::Unbounded),
          "address-writing shader pending -> side readback");
    auto pending = Ready(mode);
    pending.pending_publication = true;
    Check(Is(Decide(pending), Action::SideReadback, Refusal::Pending),
          "pending publication / side readback -> side readback");
    auto image = Ready(mode);
    image.gpu_image = true;
    Check(Is(Decide(image), Action::SideReadback, Refusal::Image),
          "GPU-written image -> side readback");
    auto clean = Ready(mode);
    clean.has_dirty = false;
    Check(Is(Decide(clean), Action::SideReadback, Refusal::NoDirty),
          "no dirty bytes -> side readback");
  }
  // Order matches the fault report's refusal fields: unbounded, pending, image,
  // no dirty, writer.
  auto all = Ready(Mode::WaitWriter);
  all.unbounded_pending = true;
  all.pending_publication = true;
  all.gpu_image = true;
  all.has_dirty = false;
  all.newest_write_tick = 200;
  Check(Decide(all).refusal == Refusal::Unbounded, "order: unbounded first");
  all.unbounded_pending = false;
  Check(Decide(all).refusal == Refusal::Pending, "order: pending second");
  all.pending_publication = false;
  Check(Decide(all).refusal == Refusal::Image, "order: image third");
  all.gpu_image = false;
  Check(Decide(all).refusal == Refusal::NoDirty,
        "order: no dirty before writer state");
  Check(static_cast<int>(Refusal::Unbounded) == 0 &&
            static_cast<int>(Refusal::QueuedWriter) == 5 &&
            static_cast<int>(Refusal::Map) == 6 &&
            static_cast<int>(Refusal::Count) == 7,
        "refusal indices match the report fields");
}

static void TestBacklog() {
  Check(BacklogTicksSkipped(90, 100) == 9,
        "writer 90, current 100: 91..99 skipped");
  Check(BacklogTicksSkipped(99, 100) == 0,
        "writer is the newest submitted tick: none skipped");
  Check(BacklogTicksSkipped(100, 100) == 0 &&
            BacklogTicksSkipped(150, 100) == 0,
        "no underflow");
}

int main() {
  TestParse();
  TestOff();
  TestWritersDone();
  TestQueuedWriter();
  TestCurrentWriter();
  TestGuards();
  TestBacklog();
  if (g_failures != 0) {
    std::printf("side_host_readback_tests: %d failure(s)\n", g_failures);
    return 1;
  }
  std::printf("side_host_readback_tests: all passed\n");
  return 0;
}
