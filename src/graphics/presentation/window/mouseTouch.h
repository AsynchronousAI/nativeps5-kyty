// The mouse as the touch pad (USER 2026-12-03, playing without a DualSense): a left-button drag in
// the game window is one touch-pad finger (down on press, moving while held, up on release), and a
// short click is a short contact, not the touch-pad click (that stays on its own key/button). Pure
// helpers, unit-tested in tests/MouseTouchTests.cpp; hostInput.cpp does the SDL side.
//
// NPS5_MOUSE_TOUCHPAD: unset or 1 = on unless the active game controller has a touch pad of its own
// (a real pad's touch wins); 0 = off; "force" = on even with a touch-pad controller. The F6
// emulated touch-pad mode keeps its own behaviour when it is on.
#pragma once

#include <algorithm>
#include <cstring>

namespace Libs::Graphics::MouseTouch {

enum class Setting { Auto, Off, Force };

inline Setting ParseSetting(const char* value) {
	if (value == nullptr || *value == '\0') {
		return Setting::Auto;
	}
	if (std::strcmp(value, "0") == 0 || std::strcmp(value, "off") == 0) {
		return Setting::Off;
	}
	if (std::strcmp(value, "force") == 0 || std::strcmp(value, "2") == 0) {
		return Setting::Force;
	}
	return Setting::Auto;
}

// Whether a left-button press starts a touch: not with the F6 mode (it has its own path), not when
// a custom input map binds the left button to a control, not when the active pad has a touch pad
// (Auto).
inline bool Active(Setting setting, bool f6_mode, bool left_button_mapped, bool pad_has_touchpad) {
	if (setting == Setting::Off || f6_mode || left_button_mapped) {
		return false;
	}
	return setting == Setting::Force || !pad_has_touchpad;
}

// Window coordinates (pixels, origin top left) to the touch pad's normalised 0..1, clamped: a drag
// that leaves the window stays on the pad's edge. Kyty scales 0..1 to its pad space and the hybrid
// relay to the host's 1920x1080 (hybrid/padTouch.h).
struct Point {
	float x = 0.5f;
	float y = 0.5f;
};
inline Point Normalize(float x, float y, int width, int height) {
	if (width <= 0 || height <= 0) {
		return {};
	}
	return {std::clamp(x / static_cast<float>(width), 0.0f, 1.0f),
	        std::clamp(y / static_cast<float>(height), 0.0f, 1.0f)};
}

// One finger's life: only a press that the window received starts it (a drag that began outside,
// or the click that only activated the window, moves nothing); moves only while it is down.
class Finger {
public:
	// Returns true when the finger state should be sent (down, position).
	bool Press(Point p) {
		m_down = true;
		m_at   = p;
		return true;
	}
	bool Move(Point p) {
		if (!m_down) {
			return false;
		}
		m_at = p;
		return true;
	}
	bool Release(Point p) {
		if (!m_down) {
			return false;
		}
		m_down = false;
		m_at   = p;
		return true;
	}
	[[nodiscard]] bool  Down() const { return m_down; }
	[[nodiscard]] Point At() const { return m_at; }

private:
	bool  m_down = false;
	Point m_at {};
};

} // namespace Libs::Graphics::MouseTouch
