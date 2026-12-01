#pragma once

// nps5 prepresume (v1.4.6): one extra line on the "PREPARING SHADERS X / T" loading card
// (systemOverlay.cpp), under the count. `nps5 cache prepare` passes it as KYTY_PREPARE_CARD_NOTE
// when it CONTINUES a prepare that was stopped ("resuming (2207 of 3952 already prepared)"): Kyty
// replays the whole list again on a kept cache (cacheUpgrade.h: Resume), most of it as cache hits,
// and the card says why the count restarts. Unset or empty (every other start): nothing is drawn
// and nothing changes. Header only, no GPU (tests/PrepareCardNoteTests.cpp).

#include <cstddef>
#include <cstdlib>
#include <string>

namespace Libs::Graphics::PrepareCardNote {

inline constexpr size_t kMaxChars = 60;

// Printable ASCII only (the card font has nothing else; a control byte must never reach ImGui),
// runs of spaces folded, ends trimmed, cut at kMaxChars.
inline std::string Sanitize(const char* value) {
	std::string out;
	if (value == nullptr) return out;
	for (const char* p = value; *p != '\0' && out.size() < kMaxChars; p++) {
		const auto c = static_cast<unsigned char>(*p);
		if (c < 0x20 || c > 0x7e) continue;
		if (c == ' ' && (out.empty() || out.back() == ' ')) continue;
		out.push_back(static_cast<char>(c));
	}
	while (!out.empty() && out.back() == ' ')
		out.pop_back();
	return out;
}

// The note of this process (read once).
inline const std::string& Get() {
	static const std::string note = Sanitize(std::getenv("KYTY_PREPARE_CARD_NOTE"));
	return note;
}

} // namespace Libs::Graphics::PrepareCardNote
