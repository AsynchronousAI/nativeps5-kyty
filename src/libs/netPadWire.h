// NPS5_PAD_NET wire format (a controller forwarded from another machine by tools-host/padfwd over a
// loopback TCP stream). Pure, header-only: no sockets, unit-tested in tests/PadTouchTests.cpp.
//
// Packet, little endian:
//   v1 (28 bytes): u16 magic 0x504e | u8 version 1 | u8 flags | u32 seq | u32 sender ms |
//                  u32 buttons (bit n = SDL gamepad button n, 20 = touch pad click) | i16 axes[6]
//   v2 (40 bytes): the v1 fields with version 2, then two touch contacts of 6 bytes each:
//                  u8 flags (bit 0 = finger down) | u8 contact id | u16 x | u16 y
//                  x, y normalised 0..65535 over the touch pad (0,0 = top left), independent of the
//                  pad's resolution.
// Version negotiation, so that old and new ends never break each other:
//   - the listener sends a 4-byte hello right after accepting: 'N' 'P' 'H' <highest version it
//   reads>.
//     An old listener sends nothing.
//   - a sender starts with v1 packets and switches to v2 only once it has read a hello with version
//     >= 2. An old sender never reads the hello and keeps sending v1, which a new listener accepts.
// A listener reads each packet's version byte to know its length; an unknown version or magic is a
// framing error (the connection is dropped, as before).
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace NetPadWire {

constexpr uint16_t kMagic      = 0x504e;
constexpr size_t   kV1Size     = 28;
constexpr size_t   kV2Size     = 40;
constexpr size_t   kMaxSize    = kV2Size;
constexpr uint8_t  kMaxVersion = 2;
constexpr size_t   kHelloSize  = 4;
constexpr int      kTouchPadClick =
    20; // SDL_GAMEPAD_BUTTON_TOUCHPAD (SDL2 SDL_CONTROLLER_BUTTON_TOUCHPAD)

struct Touch {
	bool     down = false;
	uint8_t  id   = 0;
	uint16_t x    = 0; // 0..65535
	uint16_t y    = 0; // 0..65535

	bool operator==(const Touch&) const = default;
};

struct Packet {
	uint8_t  version = 1;
	uint8_t  flags   = 0;
	uint32_t seq     = 0;
	uint32_t ms      = 0;
	uint32_t buttons = 0;
	int16_t  axes[6] {};
	Touch    touch[2] {}; // v2 only (a v1 packet decodes with both fingers up)
};

// Bytes of a packet of this version; 0 for an unknown version.
inline size_t PacketSize(uint8_t version) {
	return version == 1 ? kV1Size : version == 2 ? kV2Size : 0;
}

namespace detail {
inline void Put16(uint8_t* p, uint16_t v) {
	p[0] = static_cast<uint8_t>(v);
	p[1] = static_cast<uint8_t>(v >> 8);
}
inline void Put32(uint8_t* p, uint32_t v) {
	for (int i = 0; i < 4; i++) {
		p[i] = static_cast<uint8_t>(v >> (8 * i));
	}
}
inline uint16_t Get16(const uint8_t* p) {
	return static_cast<uint16_t>(p[0] | (p[1] << 8));
}
inline uint32_t Get32(const uint8_t* p) {
	return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
	       (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}
} // namespace detail

// Writes packet.version's layout to out (kMaxSize bytes available); returns its size, 0 for an
// unknown version.
inline size_t Encode(const Packet& packet, uint8_t* out) {
	const size_t size = PacketSize(packet.version);
	if (size == 0) {
		return 0;
	}
	std::memset(out, 0, size);
	detail::Put16(out, kMagic);
	out[2] = packet.version;
	out[3] = packet.flags;
	detail::Put32(out + 4, packet.seq);
	detail::Put32(out + 8, packet.ms);
	detail::Put32(out + 12, packet.buttons);
	for (int i = 0; i < 6; i++) {
		detail::Put16(out + 16 + 2 * i, static_cast<uint16_t>(packet.axes[i]));
	}
	if (packet.version >= 2) {
		for (int f = 0; f < 2; f++) {
			uint8_t* t = out + 28 + 6 * f;
			t[0]       = packet.touch[f].down ? 1 : 0;
			t[1]       = packet.touch[f].id;
			detail::Put16(t + 2, packet.touch[f].x);
			detail::Put16(t + 4, packet.touch[f].y);
		}
	}
	return size;
}

// Decodes one whole packet (size bytes, which must be PacketSize of its version byte).
inline bool Decode(const uint8_t* in, size_t size, Packet* packet) {
	if (size < 3 || detail::Get16(in) != kMagic || PacketSize(in[2]) == 0 ||
	    PacketSize(in[2]) != size) {
		return false;
	}
	*packet         = {};
	packet->version = in[2];
	packet->flags   = in[3];
	packet->seq     = detail::Get32(in + 4);
	packet->ms      = detail::Get32(in + 8);
	packet->buttons = detail::Get32(in + 12);
	for (int i = 0; i < 6; i++) {
		packet->axes[i] = static_cast<int16_t>(detail::Get16(in + 16 + 2 * i));
	}
	if (packet->version >= 2) {
		for (int f = 0; f < 2; f++) {
			const uint8_t* t      = in + 28 + 6 * f;
			packet->touch[f].down = (t[0] & 1) != 0;
			packet->touch[f].id   = t[1];
			packet->touch[f].x    = detail::Get16(t + 2);
			packet->touch[f].y    = detail::Get16(t + 4);
		}
	}
	return true;
}

// The listener's hello (sent once after accept).
inline void EncodeHello(uint8_t out[kHelloSize], uint8_t version = kMaxVersion) {
	out[0] = 'N';
	out[1] = 'P';
	out[2] = 'H';
	out[3] = version;
}
// The version a sender may use after reading these bytes (1 if they are not a hello).
inline uint8_t SenderVersion(const uint8_t* in, size_t size) {
	if (size < kHelloSize || in[0] != 'N' || in[1] != 'P' || in[2] != 'H' || in[3] < 1) {
		return 1;
	}
	return std::min<uint8_t>(in[3], kMaxVersion);
}

// Reassembles packets of any known version from a byte stream split at arbitrary points.
class Framer {
public:
	// Calls on_packet(const Packet&) for each whole packet; false on a framing error (bad magic or
	// unknown version: the caller drops the connection; the framer is reset).
	template <typename OnPacket>
	bool Feed(const uint8_t* data, size_t size, OnPacket&& on_packet) {
		for (size_t i = 0; i < size;) {
			size_t want = m_size < 3 ? 3 : PacketSize(m_buf[2]);
			if (m_size >= 3 && (want == 0 || detail::Get16(m_buf) != kMagic)) {
				m_size = 0;
				return false;
			}
			const size_t take = std::min(want - m_size, size - i);
			std::memcpy(m_buf + m_size, data + i, take);
			m_size += take;
			i += take;
			if (m_size < 3) {
				continue;
			}
			want = PacketSize(m_buf[2]);
			if (want == 0 || detail::Get16(m_buf) != kMagic) {
				m_size = 0;
				return false;
			}
			if (m_size == want) {
				Packet packet;
				if (!Decode(m_buf, m_size, &packet)) {
					m_size = 0;
					return false;
				}
				m_size = 0;
				on_packet(packet);
			}
		}
		return true;
	}
	void Reset() { m_size = 0; }

private:
	uint8_t m_buf[kMaxSize] {};
	size_t  m_size = 0;
};

} // namespace NetPadWire
