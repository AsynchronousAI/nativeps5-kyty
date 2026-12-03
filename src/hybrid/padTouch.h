// Touch pad contacts of Kyty's pad, relayed to the host's pad library (hybrid bridge). Pure
// helpers: no SDL calls, unit-tested without a controller (tests/PadTouchTests.cpp).
//
// Kyty keeps touch positions in its own pad space: x 0..1920, y 0..943 (controller.cpp, the PS4-era
// resolution its own scePadGetControllerInformation reports). In the hybrid bridge the game talks
// to the host's pad library, which reports a 1920x1080 touch pad (ScePadTouchPadInformation), so a
// position is rescaled to that range, or a finger at the bottom edge would read as 87 % of the way
// down.
//
// Kyty's PadData packs the active contacts (touch_data.touch[0..touch_num)), so when finger 0 lifts
// while finger 1 stays, finger 1 moves to index 0. The host library tracks a contact by its index
// (a new contact id when an index goes from inactive to active), so the relay keeps each contact in
// the slot it started in, matched by Kyty's contact id.
#pragma once

#include <algorithm>
#include <cstdint>

namespace Hybrid::PadTouch {

// Kyty's pad space (Libs::Controller::GameController::TouchPad).
constexpr uint32_t kKytyWidth  = 1920;
constexpr uint32_t kKytyHeight = 943;
// The host pad library's touch pad (AnyPS5 PadState.hpp kTouchPadWidth / kTouchPadHeight).
constexpr uint32_t kHostWidth  = 1920;
constexpr uint32_t kHostHeight = 1080;

struct Contact {
	bool     active = false;
	uint16_t x      = 0;
	uint16_t y      = 0;
	uint8_t  id     = 0;

	bool operator==(const Contact&) const = default;
};

// One position from Kyty's pad space to the host's (0..kHostWidth-1, 0..kHostHeight-1).
inline uint16_t ToHostX(uint32_t x) {
	return static_cast<uint16_t>(std::min<uint32_t>(kHostWidth - 1, x * kHostWidth / kKytyWidth));
}
inline uint16_t ToHostY(uint32_t y) {
	return static_cast<uint16_t>(
	    std::min<uint32_t>(kHostHeight - 1, (y * kHostHeight + kKytyHeight / 2) / kKytyHeight));
}

// Keeps each contact in the slot it touched down in (see the top of this file).
class SlotMap {
public:
	// in: Kyty's packed contacts (num of them, at most 2 used), positions in Kyty's space.
	// out: two slots for the host, positions in the host's space.
	template <typename PackedTouch>
	void Map(uint8_t num, const PackedTouch* in, Contact out[2]) {
		const int n         = std::min<int>(num, 2);
		bool      used[2]   = {false, false};
		bool      placed[2] = {false, false};
		Contact   next[2] {};
		// Contacts that continue keep their slot.
		for (int i = 0; i < n; ++i) {
			for (int s = 0; s < 2; ++s) {
				if (m_slots[s].active && !used[s] && m_slots[s].id == in[i].id) {
					next[s]   = {true, ToHostX(in[i].x), ToHostY(in[i].y), in[i].id};
					used[s]   = true;
					placed[i] = true;
					break;
				}
			}
		}
		// New contacts take the first free slot.
		for (int i = 0; i < n; ++i) {
			if (placed[i]) {
				continue;
			}
			for (int s = 0; s < 2; ++s) {
				if (!used[s]) {
					next[s] = {true, ToHostX(in[i].x), ToHostY(in[i].y), in[i].id};
					used[s] = true;
					break;
				}
			}
		}
		for (int s = 0; s < 2; ++s) {
			m_slots[s] = next[s];
			out[s]     = next[s];
		}
	}

	void Reset() { m_slots[0] = m_slots[1] = {}; }

private:
	Contact m_slots[2] {};
};

} // namespace Hybrid::PadTouch
