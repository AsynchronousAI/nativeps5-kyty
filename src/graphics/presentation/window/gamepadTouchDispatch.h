// The SDL gamepad touch pad event -> Kyty pad (window.cpp ProcessEvent and
// tests/PadTouchE2ETests.cpp). Touch pad 0 only (a DualSense / DualShock 4 has one); positions are
// SDL's normalised 0..1. The click is the separate SDL_GAMEPAD_BUTTON_TOUCHPAD button, so a touch
// from a game controller never presses it.
#pragma once

#include "libs/controller.h"

#include <SDL3/SDL.h>

namespace Libs::Graphics {

inline void DispatchGamepadTouchpad(const SDL_GamepadTouchpadEvent& touch) {
	if (touch.touchpad == 0) {
		Controller::SetTouchPad(static_cast<int>(touch.which), touch.finger,
		                        touch.type != SDL_EVENT_GAMEPAD_TOUCHPAD_UP, touch.x, touch.y);
	}
}

} // namespace Libs::Graphics
