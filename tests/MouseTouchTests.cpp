// The mouse as the touch pad (graphics/presentation/window/mouseTouch.h) with the relay mapping
// (hybrid/padTouch.h): synthetic window sizes and drags, no SDL, no window.
#include "graphics/presentation/window/mouseTouch.h"
#include "hybrid/padTouch.h"

#include <cstdint>
#include <cstdio>

namespace MT = Libs::Graphics::MouseTouch;
namespace PT = Hybrid::PadTouch;

namespace {
int g_checks   = 0;
int g_failures = 0;
void Expect(bool condition, const char* what) {
	++g_checks;
	if (!condition) {
		std::printf("MouseTouchTests: failed: %s\n", what);
		++g_failures;
	}
}

// Window point -> what the host pad library gets: Kyty's 1920x943 pad space (GameController::
// TouchPad) -> the relay's 1920x1080.
void ToHost(MT::Point p, uint16_t* x, uint16_t* y) {
	*x = PT::ToHostX(static_cast<uint32_t>(p.x * 1920.0f));
	*y = PT::ToHostY(static_cast<uint32_t>(p.y * 943.0f));
}
} // namespace

int main() {
	// Settings.
	Expect(MT::ParseSetting(nullptr) == MT::Setting::Auto && MT::ParseSetting("") == MT::Setting::Auto &&
	           MT::ParseSetting("1") == MT::Setting::Auto,
	       "default and 1 are auto (on)");
	Expect(MT::ParseSetting("0") == MT::Setting::Off && MT::ParseSetting("off") == MT::Setting::Off, "0 is off");
	Expect(MT::ParseSetting("force") == MT::Setting::Force, "force");
	Expect(MT::Active(MT::Setting::Auto, false, false, false), "on by default without a touch-pad controller");
	Expect(!MT::Active(MT::Setting::Auto, false, false, true), "a controller's own touch pad wins");
	Expect(MT::Active(MT::Setting::Force, false, false, true), "force: on with a touch-pad controller");
	Expect(!MT::Active(MT::Setting::Off, false, false, false), "off");
	Expect(!MT::Active(MT::Setting::Auto, true, false, false), "F6 mode keeps its own path");
	Expect(!MT::Active(MT::Setting::Force, false, true, false), "a mapped left button stays a control");

	// Mapping: window corners and centre for 1920x1080, 1280x720 and a non-16:9 window.
	for (const auto& size: {std::pair {1920, 1080}, std::pair {1280, 720}, std::pair {1000, 1000}}) {
		const float w = static_cast<float>(size.first), h = static_cast<float>(size.second);
		uint16_t    x = 0, y = 0;
		ToHost(MT::Normalize(0, 0, size.first, size.second), &x, &y);
		Expect(x == 0 && y == 0, "top left -> (0,0)");
		ToHost(MT::Normalize(w, h, size.first, size.second), &x, &y);
		Expect(x == 1919 && y == 1079, "bottom right -> (1919,1079)");
		ToHost(MT::Normalize(w / 2, h / 2, size.first, size.second), &x, &y);
		Expect(x == 960 && (y == 539 || y == 540), "centre -> host centre");
		ToHost(MT::Normalize(-50, h + 80, size.first, size.second), &x, &y);
		Expect(x == 0 && y == 1079, "outside the window clamps to the edge");
	}
	const auto none = MT::Normalize(10, 10, 0, 0);
	Expect(none.x == 0.5f && none.y == 0.5f, "no window size: centre");

	// Finger: press, drag, release; a click is a short contact; moves before a press do nothing.
	MT::Finger f;
	Expect(!f.Move({0.2f, 0.2f}) && !f.Down(), "a drag that started outside the window moves nothing");
	Expect(!f.Release({0.2f, 0.2f}), "a release without a press sends nothing");
	Expect(f.Press({0.1f, 0.5f}) && f.Down() && f.At().x == 0.1f, "press: finger down at the pointer");
	float last  = 0.1f;
	bool  mono  = true;
	for (int i = 1; i <= 10; i++) {
		const float x = 0.1f + 0.08f * static_cast<float>(i);
		mono          = mono && f.Move({x, 0.5f}) && f.At().x >= last;
		last          = f.At().x;
	}
	Expect(mono && f.Down(), "drag: the finger follows the pointer");
	Expect(f.Release({0.9f, 0.5f}) && !f.Down() && f.At().x == 0.9f, "release: finger up at the last point");
	Expect(!f.Move({0.5f, 0.5f}), "after release a move sends nothing");
	Expect(f.Press({0.5f, 0.5f}) && f.Release({0.5f, 0.5f}) && !f.Down(), "a click is a contact down then up");

	std::printf("MouseTouchTests: %d checks, %d failures\n", g_checks, g_failures);
	return g_failures == 0 ? 0 : 1;
}
