// End-to-end touch pad regression (touch swipes must reach the game; input-regression rule: SDL virtual
// pads at realistic event rates, a button in the same step).
//  1. Real pad path: an SDL3 virtual DualSense with a 2-finger touch pad swipes at 250 Hz through SDL's
//     real event queue, the window loop's per-step drain (DrainEvents), the window's touch dispatch
//     (gamepadTouchDispatch.h), the production controller.cpp and PadReadState, then the hybrid relay's
//     slot map (hybrid/padTouch.h) into the host's 1920x1080 space. Checks: contact down for the whole
//     swipe, positions monotonic and on the expected line, the end point at the pad's edge maps to the
//     host's edge, no touch-pad click from a touch, the click button works on its own, a second finger
//     keeps its slot when the first lifts, a button pressed during the swipe is read in its own step.
//  2. NPS5_PAD_NET: the production listener (controller.cpp NetPadRun) on a loopback port: the hello
//     says v2, an old v1 sender's buttons still work, a v2 sender's touch contacts and touch-pad click
//     reach PadReadState, a silent sender releases the touch.
#include <SDL3/SDL.h>

#include <arpa/inet.h>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <netinet/in.h>
#include <string>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>

#include "graphics/presentation/window/eventDrain.h"
#include "graphics/presentation/window/gamepadTouchDispatch.h"
#include "graphics/presentation/window/padFocus.h"
#include "hybrid/padTouch.h"

#include "libs/controller.cpp"

namespace Libs::Controller {
int PadVrPortHand(int) { return -1; }
int PadVrPort(int, int, int, bool) { return PAD_ERROR_INVALID_ARG; }
int PadVrCheckHandle(int) { return PAD_ERROR_INVALID_HANDLE; }
int PadVrClose(int) { return PAD_ERROR_INVALID_HANDLE; }
} // namespace Libs::Controller
namespace Libs::Controller::DualSenseHaptics {
bool SetVibration(int, uint8_t, uint8_t, uint32_t) { return false; }
void Shutdown() {}
} // namespace Libs::Controller::DualSenseHaptics
namespace Libs::LibKernel {
uint64_t KYTY_SYSV_ABI KernelGetProcessTime() {
	return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(
	                                 std::chrono::steady_clock::now().time_since_epoch())
	                                 .count());
}
} // namespace Libs::LibKernel
namespace Loader::Timer {
double GetTimeMs() {
	return static_cast<double>(SDL_GetTicks());
}
} // namespace Loader::Timer

namespace {
using namespace Libs::Controller;
namespace PT = Hybrid::PadTouch;

int g_failures = 0;
void Check(bool ok, const char* what, int detail = 0) {
	if (!ok) {
		std::fprintf(stderr, "PadTouchE2ETests: FAILED: %s (%d)\n", what, detail);
		g_failures++;
	}
}

constexpr int kStepMs = 16; // ~62 window steps/s, like the stepped hybrid window loop

struct VirtualDualSense {
	SDL_Joystick*  joystick = nullptr;
	SDL_JoystickID id       = 0;
};

bool AttachDualSense(VirtualDualSense* pad) {
	static const SDL_VirtualJoystickTouchpadDesc touchpads[1] = {{2, {0, 0, 0}}};
	SDL_VirtualJoystickDesc                      desc;
	SDL_INIT_INTERFACE(&desc);
	desc.type        = SDL_JOYSTICK_TYPE_GAMEPAD;
	desc.vendor_id   = 0x054c;
	desc.product_id  = 0x0ce6;
	desc.naxes       = 6;
	desc.nbuttons    = SDL_GAMEPAD_BUTTON_TOUCHPAD + 1;
	desc.button_mask = (1u << (SDL_GAMEPAD_BUTTON_TOUCHPAD + 1)) - 1;
	desc.axis_mask   = 0x3f;
	desc.ntouchpads  = 1;
	desc.touchpads   = touchpads;
	desc.name        = "Virtual DualSense touch";
	pad->id          = SDL_AttachVirtualJoystick(&desc);
	if (pad->id == 0) {
		return false;
	}
	pad->joystick = SDL_OpenJoystick(pad->id);
	return pad->joystick != nullptr;
}

// One window step: drain SDL events the way the window loop does and dispatch them like window.cpp.
void Step(bool* connected) {
	SDL_Event ev;
	Libs::Graphics::DrainEvents(
	    [&](int timeout) { return timeout > 0 ? SDL_WaitEventTimeout(&ev, timeout) : SDL_PollEvent(&ev); },
	    [&] {
		    switch (ev.type) {
			    case SDL_EVENT_GAMEPAD_ADDED: {
				    auto* gp = SDL_OpenGamepad(ev.gdevice.which);
				    if (gp != nullptr) {
					    Connect(static_cast<int>(SDL_GetJoystickID(SDL_GetGamepadJoystick(gp))));
					    *connected = true;
				    }
				    break;
			    }
			    case SDL_EVENT_GAMEPAD_TOUCHPAD_DOWN:
			    case SDL_EVENT_GAMEPAD_TOUCHPAD_MOTION:
			    case SDL_EVENT_GAMEPAD_TOUCHPAD_UP: Libs::Graphics::DispatchGamepadTouchpad(ev.gtouchpad); break;
			    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
			    case SDL_EVENT_GAMEPAD_BUTTON_UP:
				    if (ev.gbutton.button == SDL_GAMEPAD_BUTTON_SOUTH) {
					    SetButton(static_cast<int>(ev.gbutton.which), PAD_BUTTON_CROSS, ev.gbutton.down);
				    } else if (ev.gbutton.button == SDL_GAMEPAD_BUTTON_TOUCHPAD) {
					    SetButton(static_cast<int>(ev.gbutton.which), PAD_BUTTON_TOUCH_PAD, ev.gbutton.down);
				    }
				    break;
			    default: break;
		    }
	    },
	    [] {
		    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(
		                                     std::chrono::steady_clock::now().time_since_epoch())
		                                     .count());
	    },
	    kStepMs / 2, Libs::Graphics::kEventDrainBudget);
}

void TestRealPad() {
	std::fprintf(stderr, "PadTouchE2ETests: virtual DualSense touch pad\n");
	Initialize();
	Check(PadInit() == 0 && PadOpen(Config::GetUserId(), 0, 0, nullptr) == 1, "pad port did not open");
	VirtualDualSense pad;
	Check(AttachDualSense(&pad), "virtual joystick did not attach");
	bool connected = false;
	for (int i = 0; i < 20 && !connected; i++) {
		Step(&connected);
	}
	Check(connected, "virtual DualSense not connected");

	PT::SlotMap slots;
	auto        read = [&](PadData* data, PT::Contact out[2]) {
        *data = {};
        Check(PadReadState(1, data) == 0, "pad read failed");
        slots.Map(data->touch_data.touch_num, data->touch_data.touch, out);
	};

	// A left-to-right swipe at mid height, 4 samples per step (250 Hz) over 30 steps (~0.5 s), to the
	// right edge; cross pressed in step 10 and released in step 20.
	constexpr int kSwipeSteps = 30;
	bool          down_all = true, monotonic = true, click_seen = false, cross_in_step = false,
	     cross_released = false, on_line = true;
	uint16_t last_x = 0;
	uint16_t end_x = 0, end_y = 0;
	for (int step = 0; step < kSwipeSteps; step++) {
		const auto start = std::chrono::steady_clock::now();
		for (int k = 1; k <= 4; k++) {
			const float x = std::min(1.0f, static_cast<float>(step * 4 + k) / (kSwipeSteps * 4));
			(void)SDL_SetJoystickVirtualTouchpad(pad.joystick, 0, 0, true, x, 0.5f, 1.0f);
		}
		if (step == 10) (void)SDL_SetJoystickVirtualButton(pad.joystick, SDL_GAMEPAD_BUTTON_SOUTH, true);
		if (step == 20) (void)SDL_SetJoystickVirtualButton(pad.joystick, SDL_GAMEPAD_BUTTON_SOUTH, false);
		Step(&connected);
		PadData     data;
		PT::Contact c[2];
		read(&data, c);
		if (std::getenv("PAD_TOUCH_E2E_TRACE") != nullptr) {
			std::fprintf(stderr, "  step %d: num %u slot0 %d (%u,%u) slot1 %d buttons 0x%x\n", step,
			             data.touch_data.touch_num, c[0].active, c[0].x, c[0].y, c[1].active, data.buttons);
		}
		down_all   = down_all && c[0].active && !c[1].active;
		monotonic  = monotonic && c[0].x >= last_x;
		on_line    = on_line && std::abs(static_cast<int>(c[0].y) - 540) <= 1;
		last_x     = c[0].x;
		end_x      = c[0].x;
		end_y      = c[0].y;
		click_seen = click_seen || (data.buttons & PAD_BUTTON_TOUCH_PAD) != 0;
		if (step == 10) cross_in_step = (data.buttons & PAD_BUTTON_CROSS) != 0;
		if (step == 20) cross_released = (data.buttons & PAD_BUTTON_CROSS) == 0;
		std::this_thread::sleep_until(start + std::chrono::milliseconds(kStepMs));
	}
	std::fprintf(stderr, "  swipe end at host (%u,%u)\n", end_x, end_y);
	Check(down_all, "the finger was not down for the whole swipe (or a phantom second finger)");
	Check(monotonic, "swipe positions went backwards");
	Check(on_line, "swipe y left the mid line (host 540)");
	Check(end_x == PT::kHostWidth - 1, "the right edge does not reach the host's right edge", end_x);
	Check(!click_seen, "a touch pressed the touch-pad click");
	Check(cross_in_step && cross_released, "a button during the swipe was not handled in its own step");

	// Bottom edge maps to the host's bottom edge (1080 rows, not Kyty's 943).
	(void)SDL_SetJoystickVirtualTouchpad(pad.joystick, 0, 0, true, 0.25f, 1.0f, 1.0f);
	Step(&connected);
	{
		PadData     data;
		PT::Contact c[2];
		read(&data, c);
		Check(c[0].active && c[0].y == PT::kHostHeight - 1 && c[0].x == 480, "bottom edge does not map to host row 1079",
		      c[0].y);
	}
	// Second finger joins, then the first lifts: the second stays in slot 1 with its own id.
	(void)SDL_SetJoystickVirtualTouchpad(pad.joystick, 0, 1, true, 0.75f, 0.25f, 1.0f);
	Step(&connected);
	PadData     data;
	PT::Contact c[2];
	read(&data, c);
	const uint8_t id1 = c[1].id;
	Check(c[0].active && c[1].active && c[1].x == 1440 && c[0].id != c[1].id, "second finger not in slot 1");
	(void)SDL_SetJoystickVirtualTouchpad(pad.joystick, 0, 0, false, 0.25f, 1.0f, 0.0f);
	Step(&connected);
	read(&data, c);
	Check(!c[0].active && c[1].active && c[1].id == id1 && c[1].x == 1440,
	      "the remaining finger changed slot when the other lifted");
	(void)SDL_SetJoystickVirtualTouchpad(pad.joystick, 0, 1, false, 0.75f, 0.25f, 0.0f);
	Step(&connected);
	read(&data, c);
	Check(!c[0].active && !c[1].active && data.touch_data.touch_num == 0, "fingers still down after lifting");
	// The click is its own button.
	(void)SDL_SetJoystickVirtualButton(pad.joystick, SDL_GAMEPAD_BUTTON_TOUCHPAD, true);
	Step(&connected);
	read(&data, c);
	Check((data.buttons & PAD_BUTTON_TOUCH_PAD) != 0 && !c[0].active, "touch-pad click not read (or read as a touch)");
	(void)SDL_SetJoystickVirtualButton(pad.joystick, SDL_GAMEPAD_BUTTON_TOUCHPAD, false);
	Step(&connected);

	SDL_CloseJoystick(pad.joystick);
	SDL_DetachVirtualJoystick(pad.id);
	SDL_PumpEvents();
	SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
	Shutdown();
}

int FreePort() {
	const int fd = socket(AF_INET, SOCK_STREAM, 0);
	sockaddr_in a {};
	a.sin_family      = AF_INET;
	a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	a.sin_port        = 0;
	socklen_t len     = sizeof a;
	int       port    = 0;
	if (bind(fd, reinterpret_cast<sockaddr*>(&a), sizeof a) == 0 &&
	    getsockname(fd, reinterpret_cast<sockaddr*>(&a), &len) == 0) {
		port = ntohs(a.sin_port);
	}
	close(fd);
	return port;
}

int Dial(int port) {
	for (int i = 0; i < 100; i++) {
		const int   fd = socket(AF_INET, SOCK_STREAM, 0);
		sockaddr_in a {};
		a.sin_family      = AF_INET;
		a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
		a.sin_port        = htons(static_cast<uint16_t>(port));
		if (connect(fd, reinterpret_cast<sockaddr*>(&a), sizeof a) == 0) {
			return fd;
		}
		close(fd);
		std::this_thread::sleep_for(std::chrono::milliseconds(10));
	}
	return -1;
}

void SendPacket(int fd, const NetPadWire::Packet& p) {
	uint8_t buf[NetPadWire::kMaxSize];
	const size_t n = NetPadWire::Encode(p, buf);
	Check(send(fd, buf, n, 0) == static_cast<ssize_t>(n), "send failed");
}

// Polls the pad until pred holds (the listener applies packets on its own thread).
template <typename Pred>
bool WaitPad(Pred pred, PadData* data) {
	for (int i = 0; i < 100; i++) {
		*data = {};
		if (PadReadState(1, data) == 0 && pred(*data)) {
			return true;
		}
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}
	return false;
}

void TestNetPad() {
	std::fprintf(stderr, "PadTouchE2ETests: NPS5_PAD_NET listener\n");
	const int port = FreePort();
	setenv("NPS5_PAD_NET", std::to_string(port).c_str(), 1);
	Initialize();
	Check(PadInit() == 0 && PadOpen(Config::GetUserId(), 0, 0, nullptr) == 1, "pad port did not open");
	PadData data;

	// Old sender: never reads the hello, sends v1.
	int fd = Dial(port);
	Check(fd >= 0, "cannot connect to the listener");
	NetPadWire::Packet v1;
	v1.version = 1;
	v1.buttons = 1u << 0; // SDL south = cross
	SendPacket(fd, v1);
	Check(WaitPad([](const PadData& d) { return (d.buttons & PAD_BUTTON_CROSS) != 0; }, &data),
	      "v1 sender: cross not read");
	Check(data.touch_data.touch_num == 0, "v1 sender: phantom touch");
	close(fd);
	Check(WaitPad([](const PadData& d) { return (d.buttons & PAD_BUTTON_CROSS) == 0; }, &data),
	      "disconnect did not release cross");

	// New sender: reads the hello, upgrades to v2, sends a touch swipe and the click.
	fd = Dial(port);
	Check(fd >= 0, "cannot reconnect");
	uint8_t hello[NetPadWire::kHelloSize] = {};
	size_t  got                           = 0;
	timeval tv {1, 0};
	setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
	while (got < sizeof hello) {
		const auto n = recv(fd, hello + got, sizeof hello - got, 0);
		if (n <= 0) break;
		got += static_cast<size_t>(n);
	}
	Check(NetPadWire::SenderVersion(hello, got) == 2, "listener hello does not offer v2", static_cast<int>(got));
	NetPadWire::Packet v2;
	v2.version = 2;
	uint16_t last_x = 0;
	bool     ok     = true;
	for (int i = 0; i <= 10; i++) {
		v2.seq++;
		v2.touch[0] = {true, 1, static_cast<uint16_t>(6553 * i), 32768};
		SendPacket(fd, v2);
		const uint16_t want = static_cast<uint16_t>(std::min(1920.0f, 6553.0f * i / 65535.0f * 1920.0f));
		ok = ok && WaitPad(
		               [&](const PadData& d) {
			               return d.touch_data.touch_num == 1 && std::abs(d.touch_data.touch[0].x - want) <= 1;
		               },
		               &data);
		ok     = ok && data.touch_data.touch[0].x >= last_x && (data.buttons & PAD_BUTTON_TOUCH_PAD) == 0;
		last_x = data.touch_data.touch[0].x;
	}
	Check(ok, "v2 sender: swipe positions not read in order (or a touch clicked)");
	Check(std::abs(data.touch_data.touch[0].y - 471) <= 1, "v2 sender: y not mid pad", data.touch_data.touch[0].y);
	// Two fingers, then the click on its own button.
	v2.touch[1] = {true, 2, 0, 0};
	SendPacket(fd, v2);
	Check(WaitPad([](const PadData& d) { return d.touch_data.touch_num == 2; }, &data), "v2 sender: second finger");
	v2.touch[0] = v2.touch[1] = {};
	v2.buttons                = 1u << NetPadWire::kTouchPadClick;
	SendPacket(fd, v2);
	Check(WaitPad(
	          [](const PadData& d) {
		          return d.touch_data.touch_num == 0 && (d.buttons & PAD_BUTTON_TOUCH_PAD) != 0;
	          },
	          &data),
	      "v2 sender: lift + touch-pad click");
	// A finger down, then silence: released after 500 ms.
	v2.buttons  = 0;
	v2.touch[0] = {true, 3, 100, 100};
	SendPacket(fd, v2);
	Check(WaitPad([](const PadData& d) { return d.touch_data.touch_num == 1; }, &data), "v2 sender: touch before silence");
	std::this_thread::sleep_for(std::chrono::milliseconds(700));
	Check(WaitPad([](const PadData& d) { return d.touch_data.touch_num == 0; }, &data),
	      "silent sender did not release the touch");
	// Garbage drops the connection and releases.
	SendPacket(fd, v2);
	Check(WaitPad([](const PadData& d) { return d.touch_data.touch_num == 1; }, &data), "touch after silence");
	const uint8_t junk[3] = {0x4e, 0x50, 0x09};
	(void)send(fd, junk, sizeof junk, 0);
	Check(WaitPad([](const PadData& d) { return d.touch_data.touch_num == 0; }, &data),
	      "a framing error did not release the touch");
	close(fd);
	Shutdown();
	unsetenv("NPS5_PAD_NET");
}
} // namespace

int main() {
	Config::Initialize();
	(void)Libs::Graphics::ApplyPadBackgroundInput(nullptr);
	SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI, "0");
	SDL_SetHint(SDL_HINT_JOYSTICK_MFI, "0");
	if (!SDL_Init(SDL_INIT_GAMEPAD)) {
		std::fprintf(stderr, "PadTouchE2ETests: SDL_Init failed: %s\n", SDL_GetError());
		return 1;
	}
	TestRealPad();
	TestNetPad();
	SDL_Quit();
	Config::Shutdown();
	std::fprintf(stderr, "PadTouchE2ETests: %d failures\n", g_failures);
	return g_failures == 0 ? 0 : 1;
}
