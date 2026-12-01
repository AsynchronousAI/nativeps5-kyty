#ifndef EMULATOR_SRC_GRAPHICS_PRESENTATION_WINDOW_MACOSMENUCONFIG_H_
#define EMULATOR_SRC_GRAPHICS_PRESENTATION_WINDOW_MACOSMENUCONFIG_H_

// nps5: the rules of the macOS menu bar (macosMenu.cpp) that need no window, in one header so
// tests/MacosMenuConfigTests.cpp can run them stand-alone:
//  - the menu bar is off unless KYTY_MACOS_MENUBAR=1;
//  - the choices the menu saved (<settings dir>/metalfx_menu.cfg) are read and written only outside
//  an nps5
//    run, so a click in one session never changes a later test run;
//  - an environment variable (KYTY_METALFX, KYTY_METALFX_FG) always wins over the saved choice.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace Libs::Graphics::MenuConfig {

// Looks a variable up (std::getenv, or a table in the tests).
using GetEnvFn = const char* (*)(const char* name);

[[nodiscard]] inline bool Set(GetEnvFn get, const char* name) {
	const char* value = get(name);
	return value != nullptr && value[0] != '\0';
}

// KYTY_MACOS_MENUBAR=1 puts Kyty's menu bar (Quit, Fullscreen, Overlay, MetalFX) in place of the
// application's main menu. Off by default: the host application keeps the menu it has.
[[nodiscard]] inline bool MenuBarEnabled(GetEnvFn get) {
	const char* value = get("KYTY_MACOS_MENUBAR");
	return value != nullptr && std::strcmp(value, "1") == 0;
}

// An nps5 run (scripts/nps5 run, the title runner, a test session): NPS5_TITLE_RUN=1, or a run tag
// or class set.
[[nodiscard]] inline bool UnderNps5Run(GetEnvFn get) {
	const char* title_run = get("NPS5_TITLE_RUN");
	return (title_run != nullptr && title_run[0] == '1') || Set(get, "NPS5_RUN_TAG") ||
	       Set(get, "NPS5_RUN_CLASS");
}

// The saved choices are read and written only outside an nps5 run and with a settings directory.
[[nodiscard]] inline bool SavedConfigAllowed(GetEnvFn get) {
	return !UnderNps5Run(get) && Set(get, "PS4RECOMP_DATA_DIR");
}

enum class Upscale { Unset, Off, Spatial, Temporal };

struct Saved {
	Upscale upscale   = Upscale::Unset; // Unset: keep what the environment or the default says
	int     frame_gen = -1;             // -1 unset, 0 off, 1 on
};

// Parses the file text ("upscale=temporal\nframegen=1\n"). A choice the environment already decides
// (env_upscale: KYTY_METALFX is set; env_frame_gen: KYTY_METALFX_FG is set) is left Unset: the
// environment wins.
[[nodiscard]] inline Saved ParseSaved(const char* text, bool env_upscale, bool env_frame_gen) {
	Saved       saved;
	const char* line = text;
	while (line != nullptr && *line != '\0') {
		const char*       end = std::strchr(line, '\n');
		const std::string row(line,
		                      end != nullptr ? static_cast<size_t>(end - line) : std::strlen(line));
		line          = end != nullptr ? end + 1 : nullptr;
		const auto eq = row.find('=');
		if (eq == std::string::npos) {
			continue;
		}
		const std::string key = row.substr(0, eq);
		std::string       val = row.substr(eq + 1);
		while (!val.empty() && (val.back() == '\r' || val.back() == ' ')) {
			val.pop_back();
		}
		if (!env_upscale && key == "upscale") {
			if (val == "temporal") {
				saved.upscale = Upscale::Temporal;
			} else if (val == "spatial") {
				saved.upscale = Upscale::Spatial;
			} else if (val == "off") {
				saved.upscale = Upscale::Off;
			}
		} else if (!env_frame_gen && key == "framegen") {
			saved.frame_gen = std::atoi(val.c_str()) != 0 ? 1 : 0;
		}
	}
	return saved;
}

[[nodiscard]] inline std::string FormatSaved(Upscale upscale, bool frame_gen) {
	const char* name = upscale == Upscale::Temporal  ? "temporal"
	                   : upscale == Upscale::Spatial ? "spatial"
	                                                 : "off";
	return std::string("upscale=") + name + "\nframegen=" + (frame_gen ? "1" : "0") + "\n";
}

} // namespace Libs::Graphics::MenuConfig

#endif // EMULATOR_SRC_GRAPHICS_PRESENTATION_WINDOW_MACOSMENUCONFIG_H_
