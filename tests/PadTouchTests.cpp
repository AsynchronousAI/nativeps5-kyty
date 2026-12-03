// Touch pad relay and NPS5_PAD_NET wire format (hybrid/padTouch.h, libs/netPadWire.h), synthetic data,
// no SDL, no sockets, no controller:
//  - Kyty's 1920x943 pad space -> the host library's 1920x1080 touch pad (corners, rounding, clamps)
//  - contacts keep their slot when the other finger lifts (packed PadData -> per-slot host state)
//  - wire v1 / v2 golden bytes (the same bytes tools-host/padfwd/padfwd_wire_test.c checks), split
//    streams, mixed versions, bad magic / version, the hello and what a sender makes of it.
#include "hybrid/padTouch.h"
#include "libs/netPadWire.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace PT = Hybrid::PadTouch;
namespace NW = NetPadWire;

namespace {
int g_checks   = 0;
int g_failures = 0;

void Expect(bool condition, const char* what) {
	++g_checks;
	if (!condition) {
		std::printf("PadTouchTests: failed: %s\n", what);
		++g_failures;
	}
}

std::vector<uint8_t> Hex(const char* text) {
	std::vector<uint8_t> out;
	for (size_t i = 0; text[i] != '\0' && text[i + 1] != '\0'; i += 2) {
		out.push_back(static_cast<uint8_t>(std::stoi(std::string(text + i, 2), nullptr, 16)));
	}
	return out;
}

// Golden packets (also in tools-host/padfwd/padfwd_wire_test.c).
// v1: seq 1, ms 2, buttons cross + touch pad click (bit 20), axes -32768 32767 0 100 0 32767.
constexpr const char* kGoldenV1 = "4e5001000100000002000000010010000080ff7f000064000000ff7f";
// v2: seq 3, ms 4, buttons cross, axes 0, finger 0 down id 5 at (0, 65535), finger 1 up.
constexpr const char* kGoldenV2 =
    "4e50020003000000040000000100000000000000000000000000000001050000ffff000000000000";

struct Packed {
	uint16_t x;
	uint16_t y;
	uint8_t  id;
	uint8_t  reserve[3];
};

void TestScale() {
	Expect(PT::ToHostX(0) == 0 && PT::ToHostY(0) == 0, "origin stays at the origin");
	Expect(PT::ToHostX(1920) == 1919, "x at Kyty's edge (1920) clamps to 1919");
	Expect(PT::ToHostY(943) == 1079, "y at Kyty's edge (943) clamps to 1079");
	Expect(PT::ToHostY(942) == 1079 || PT::ToHostY(942) == 1078, "y 942 is the bottom row");
	Expect(PT::ToHostX(960) == 960, "x keeps its scale");
	Expect(PT::ToHostY(471) == 539 || PT::ToHostY(471) == 540, "y centre maps to the host centre");
	Expect(PT::ToHostY(1000) == 1079, "out-of-range y clamps");
	uint16_t last = 0;
	bool     monotonic = true;
	for (uint32_t y = 0; y <= 943; ++y) {
		const uint16_t h = PT::ToHostY(y);
		monotonic        = monotonic && h >= last;
		last             = h;
	}
	Expect(monotonic, "y mapping is monotonic");
}

void TestSlots() {
	PT::SlotMap   map;
	PT::Contact   out[2];
	const Packed none[2] {};
	map.Map(0, none, out);
	Expect(!out[0].active && !out[1].active, "no contact: both slots up");

	// Finger A down.
	Packed a[2] = {{100, 200, 7, {}}, {}};
	map.Map(1, a, out);
	Expect(out[0].active && out[0].id == 7 && out[0].x == 100 && out[0].y == PT::ToHostY(200) &&
	           !out[1].active,
	       "first contact takes slot 0, scaled");
	// Finger B joins.
	Packed ab[2] = {{110, 210, 7, {}}, {1500, 800, 8, {}}};
	map.Map(2, ab, out);
	Expect(out[0].active && out[0].id == 7 && out[0].x == 110 && out[1].active && out[1].id == 8 &&
	           out[1].x == 1500 && out[1].y == PT::ToHostY(800),
	       "second contact takes slot 1");
	// A lifts: Kyty packs B into index 0; the host must still see B in slot 1.
	Packed b[2] = {{1490, 790, 8, {}}, {}};
	map.Map(1, b, out);
	Expect(!out[0].active && out[1].active && out[1].id == 8 && out[1].x == 1490,
	       "a contact keeps its slot when the other lifts");
	// A new finger C uses the free slot 0.
	Packed bc[2] = {{1480, 780, 8, {}}, {50, 60, 9, {}}};
	map.Map(2, bc, out);
	Expect(out[0].active && out[0].id == 9 && out[1].active && out[1].id == 8, "new contact takes the free slot");
	// Everything lifts, then a contact with an old id is new again (slot 0).
	map.Map(0, none, out);
	Packed again[2] = {{5, 5, 8, {}}, {}};
	map.Map(1, again, out);
	Expect(out[0].active && out[0].id == 8 && !out[1].active, "after a full lift the next contact is slot 0");
	// touch_num above 2 is capped.
	map.Reset();
	map.Map(5, ab, out);
	Expect(out[0].active && out[1].active, "touch_num > 2 uses two contacts");
}

void TestWireGolden() {
	NW::Packet p1;
	p1.version = 1;
	p1.seq     = 1;
	p1.ms      = 2;
	p1.buttons = 0x100001;
	const int16_t axes1[6] = {-32768, 32767, 0, 100, 0, 32767};
	std::memcpy(p1.axes, axes1, sizeof(axes1));
	uint8_t buf[NW::kMaxSize];
	Expect(NW::Encode(p1, buf) == NW::kV1Size, "v1 encodes to 28 bytes");
	Expect(std::vector<uint8_t>(buf, buf + 28) == Hex(kGoldenV1), "v1 bytes match the golden packet");

	NW::Packet p2;
	p2.version  = 2;
	p2.seq      = 3;
	p2.ms       = 4;
	p2.buttons  = 1;
	p2.touch[0] = {true, 5, 0, 65535};
	Expect(NW::Encode(p2, buf) == NW::kV2Size, "v2 encodes to 40 bytes");
	Expect(std::vector<uint8_t>(buf, buf + 40) == Hex(kGoldenV2), "v2 bytes match the golden packet");

	NW::Packet d;
	const auto g1 = Hex(kGoldenV1);
	Expect(NW::Decode(g1.data(), g1.size(), &d) && d.version == 1 && d.seq == 1 && d.buttons == 0x100001 &&
	           d.axes[0] == -32768 && d.axes[3] == 100 && !d.touch[0].down && !d.touch[1].down,
	       "v1 decodes, no touch");
	const auto g2 = Hex(kGoldenV2);
	Expect(NW::Decode(g2.data(), g2.size(), &d) && d.version == 2 && d.touch[0].down && d.touch[0].id == 5 &&
	           d.touch[0].x == 0 && d.touch[0].y == 65535 && !d.touch[1].down,
	       "v2 decodes with touch");
	Expect(!NW::Decode(g2.data(), 28, &d), "a v2 header with 28 bytes is not a packet");
	Expect(!NW::Decode(g1.data(), 40, &d), "size must match the version");
	auto bad = g1;
	bad[0]   = 0;
	Expect(!NW::Decode(bad.data(), bad.size(), &d), "bad magic is rejected");
	bad    = g1;
	bad[2] = 3;
	Expect(!NW::Decode(bad.data(), bad.size(), &d), "unknown version is rejected");
	NW::Packet p3;
	p3.version = 9;
	Expect(NW::Encode(p3, buf) == 0, "unknown version does not encode");
}

void TestFramer() {
	// A stream of v1, v2, v1 packets (an old sender, then an upgraded one, then a downgraded one), fed
	// in every split size from 1 to 41 bytes.
	std::vector<uint8_t> stream;
	for (const char* g: {kGoldenV1, kGoldenV2, kGoldenV1}) {
		const auto b = Hex(g);
		stream.insert(stream.end(), b.begin(), b.end());
	}
	bool all = true;
	for (size_t chunk = 1; chunk <= 41; ++chunk) {
		NW::Framer               framer;
		std::vector<NW::Packet> got;
		bool                     ok = true;
		for (size_t i = 0; i < stream.size() && ok; i += chunk) {
			ok = framer.Feed(stream.data() + i, std::min(chunk, stream.size() - i),
			                 [&](const NW::Packet& p) { got.push_back(p); });
		}
		all = all && ok && got.size() == 3 && got[0].version == 1 && got[1].version == 2 &&
		      got[1].touch[0].down && got[2].version == 1 && got[2].seq == 1;
	}
	Expect(all, "framer reassembles mixed-version packets at every split");

	NW::Framer framer;
	int        n   = 0;
	auto       bad = Hex(kGoldenV1);
	bad[2]         = 7;
	Expect(!framer.Feed(bad.data(), bad.size(), [&](const NW::Packet&) { ++n; }) && n == 0,
	       "framer rejects an unknown version");
	const auto good = Hex(kGoldenV1);
	Expect(framer.Feed(good.data(), good.size(), [&](const NW::Packet&) { ++n; }) && n == 1,
	       "framer works again after a reset by error");
	auto junk = Hex(kGoldenV1);
	junk[1]   = 0x51;
	Expect(!framer.Feed(junk.data(), 3, [&](const NW::Packet&) { ++n; }), "framer rejects bad magic early");
}

void TestHello() {
	uint8_t hello[NW::kHelloSize];
	NW::EncodeHello(hello);
	Expect(hello[0] == 'N' && hello[1] == 'P' && hello[2] == 'H' && hello[3] == NW::kMaxVersion, "hello bytes");
	Expect(NW::SenderVersion(hello, sizeof hello) == 2, "new listener: sender uses v2");
	Expect(NW::SenderVersion(hello, 0) == 1, "old listener (no hello): sender keeps v1");
	Expect(NW::SenderVersion(hello, 3) == 1, "partial hello: v1");
	uint8_t future[4] = {'N', 'P', 'H', 9};
	Expect(NW::SenderVersion(future, 4) == NW::kMaxVersion, "a newer listener: the sender's newest version");
	uint8_t junk[4] = {'X', 'P', 'H', 2};
	Expect(NW::SenderVersion(junk, 4) == 1, "not a hello: v1");
	// A hello is never taken for a packet by a listener (its third byte, H, is no version).
	NW::Framer framer;
	Expect(!framer.Feed(hello, sizeof hello, [](const NW::Packet&) {}), "a hello is not a packet");
}
} // namespace

int main() {
	TestScale();
	TestSlots();
	TestWireGolden();
	TestFramer();
	TestHello();
	std::printf("PadTouchTests: %d checks, %d failures\n", g_checks, g_failures);
	return g_failures == 0 ? 0 : 1;
}
