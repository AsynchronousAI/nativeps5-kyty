// KYTY_PREPARE_CARD_NOTE (graphics/prepareCardNote.h): the loading card's resume line is printable
// ASCII, folded, trimmed and bounded; unset / empty / unprintable gives no line. No GPU.
#include "graphics/prepareCardNote.h"

#include <cstdio>
#include <cstdlib>
#include <string>

using namespace Libs::Graphics::PrepareCardNote;

static int g_failed = 0;
static int g_checks = 0;
#define CHECK(cond)                                                       \
	do {                                                                  \
		g_checks++;                                                       \
		if (!(cond)) {                                                    \
			std::printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #cond); \
			g_failed++;                                                   \
		}                                                                 \
	} while (0)

int main() {
	CHECK(Sanitize(nullptr).empty());
	CHECK(Sanitize("").empty());
	CHECK(Sanitize("   ").empty());
	CHECK(Sanitize("\x01\x1b[31m\x7f").size() == 4); // only "[31m" is printable
	CHECK(Sanitize("resuming (2207 of 3952 already prepared)") ==
	      "resuming (2207 of 3952 already prepared)");
	CHECK(Sanitize("  resuming\t (1 of 2)\n  ") == "resuming (1 of 2)");
	CHECK(Sanitize("caf\xc3\xa9") == "caf"); // UTF-8 bytes dropped: the card font is ASCII
	const std::string long_text(200, 'x');
	CHECK(Sanitize(long_text.c_str()).size() == kMaxChars);
	// Get() reads the environment once
	setenv("KYTY_PREPARE_CARD_NOTE", " resuming (5 of 9 already prepared) ", 1);
	CHECK(Get() == "resuming (5 of 9 already prepared)");
	setenv("KYTY_PREPARE_CARD_NOTE", "changed", 1);
	CHECK(Get() == "resuming (5 of 9 already prepared)");
	std::printf("PrepareCardNoteTests: %d checks, %d failed\n", g_checks, g_failed);
	return g_failed == 0 ? 0 : 1;
}
