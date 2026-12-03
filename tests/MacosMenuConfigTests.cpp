// macOS menu bar (macosMenuConfig.h): the menu-bar switch, the rule that saved choices are used only outside an
// nps5 run, and that an environment variable wins over a saved choice. No window. Standalone:
//   clang++ -std=c++20 -O2 -Isrc tests/MacosMenuConfigTests.cpp -o /tmp/menucfg && /tmp/menucfg
// CMake target: macos_menu_config_tests.
#include "graphics/presentation/window/macosMenuConfig.h"

#include <cstdio>
#include <cstring>
#include <map>
#include <string>

using namespace Libs::Graphics::MenuConfig;

static int g_checks = 0, g_failed = 0;
#define CHECK(c)                                                                                   \
	do {                                                                                           \
		g_checks++;                                                                                \
		if (!(c)) {                                                                                \
			g_failed++;                                                                            \
			std::printf("FAILED line %d: %s\n", __LINE__, #c);                                     \
		}                                                                                          \
	} while (0)

static std::map<std::string, std::string> g_env;
static const char* Env(const char* name) {
	const auto it = g_env.find(name);
	return it == g_env.end() ? nullptr : it->second.c_str();
}

int main() {
	// the menu bar is off unless KYTY_MACOS_MENUBAR=1
	g_env.clear();
	CHECK(!MenuBarEnabled(Env));
	g_env["KYTY_MACOS_MENUBAR"] = "0";
	CHECK(!MenuBarEnabled(Env));
	g_env["KYTY_MACOS_MENUBAR"] = "";
	CHECK(!MenuBarEnabled(Env));
	g_env["KYTY_MACOS_MENUBAR"] = "yes";
	CHECK(!MenuBarEnabled(Env)); // exactly "1"
	g_env["KYTY_MACOS_MENUBAR"] = "1";
	CHECK(MenuBarEnabled(Env));

	// saved choices: need a settings directory and no nps5 run
	g_env.clear();
	CHECK(!UnderNps5Run(Env));
	CHECK(!SavedConfigAllowed(Env)); // no PS4RECOMP_DATA_DIR
	g_env["PS4RECOMP_DATA_DIR"] = "/tmp/x";
	CHECK(SavedConfigAllowed(Env));
	g_env["NPS5_TITLE_RUN"] = "1";
	CHECK(UnderNps5Run(Env) && !SavedConfigAllowed(Env));
	g_env["NPS5_TITLE_RUN"] = "0";
	CHECK(!UnderNps5Run(Env) && SavedConfigAllowed(Env));
	g_env.erase("NPS5_TITLE_RUN");
	g_env["NPS5_RUN_TAG"] = "bench-1";
	CHECK(UnderNps5Run(Env) && !SavedConfigAllowed(Env));
	g_env["NPS5_RUN_TAG"] = "";
	CHECK(!UnderNps5Run(Env) && SavedConfigAllowed(Env)); // an empty tag is no run
	g_env.erase("NPS5_RUN_TAG");
	g_env["NPS5_RUN_CLASS"] = "func";
	CHECK(UnderNps5Run(Env) && !SavedConfigAllowed(Env));
	g_env["NPS5_RUN_TAG"] = "t";
	CHECK(UnderNps5Run(Env) && !SavedConfigAllowed(Env)); // both set

	// parsing: nothing in the environment, the file decides
	auto saved = ParseSaved("upscale=temporal\nframegen=1\n", false, false);
	CHECK(saved.upscale == Upscale::Temporal && saved.frame_gen == 1);
	saved = ParseSaved("upscale=spatial\nframegen=0\n", false, false);
	CHECK(saved.upscale == Upscale::Spatial && saved.frame_gen == 0);
	saved = ParseSaved("upscale=off\r\nframegen=1\r\n", false, false); // CRLF
	CHECK(saved.upscale == Upscale::Off && saved.frame_gen == 1);
	saved = ParseSaved("", false, false);
	CHECK(saved.upscale == Upscale::Unset && saved.frame_gen == -1);
	saved = ParseSaved("upscale=bogus\nframegen=\nnoequals\n", false, false);
	CHECK(saved.upscale == Upscale::Unset && saved.frame_gen == 0); // an empty framegen value reads as 0
	saved = ParseSaved("upscale=temporal", false, false); // no trailing newline
	CHECK(saved.upscale == Upscale::Temporal && saved.frame_gen == -1);

	// the environment wins
	saved = ParseSaved("upscale=temporal\nframegen=1\n", true, false);
	CHECK(saved.upscale == Upscale::Unset && saved.frame_gen == 1);
	saved = ParseSaved("upscale=temporal\nframegen=1\n", false, true);
	CHECK(saved.upscale == Upscale::Temporal && saved.frame_gen == -1);
	saved = ParseSaved("upscale=temporal\nframegen=1\n", true, true);
	CHECK(saved.upscale == Upscale::Unset && saved.frame_gen == -1);

	// what the menu writes reads back
	CHECK(FormatSaved(Upscale::Temporal, true) == "upscale=temporal\nframegen=1\n");
	CHECK(FormatSaved(Upscale::Spatial, false) == "upscale=spatial\nframegen=0\n");
	CHECK(FormatSaved(Upscale::Off, false) == "upscale=off\nframegen=0\n");
	for (const auto up : {Upscale::Off, Upscale::Spatial, Upscale::Temporal}) {
		for (const bool fg : {false, true}) {
			const auto text = FormatSaved(up, fg);
			const auto back = ParseSaved(text.c_str(), false, false);
			CHECK(back.upscale == up && back.frame_gen == (fg ? 1 : 0));
		}
	}

	// the render-size choice file of a title with a render_scale patch
	g_env.clear();
	CHECK(GameSettingsFile(Env).empty());
	g_env["PS4RECOMP_DATA_DIR"] = "/u/data";
	CHECK(GameSettingsFile(Env).empty()); // no app0 folder
	g_env["NPS5_APP0_DIR"] = "/games/TITLE01/";
	CHECK(GameSettingsFile(Env) == "/u/data/settings/TITLE01.cfg"); // last folder, trailing slashes dropped
	g_env["NPS5_APP0_DIR"] = "app0";
	CHECK(GameSettingsFile(Env) == "/u/data/settings/app0.cfg");
	g_env["NPS5_APP0_DIR"] = "/";
	CHECK(GameSettingsFile(Env).empty());
	g_env["PS4RECOMP_DATA_DIR"] = "";
	g_env["NPS5_APP0_DIR"] = "/games/TITLE01";
	CHECK(GameSettingsFile(Env).empty());

	static const char* const kKeys[] = {"native", "p1440", "p1080", "p720"};
	CHECK(ParseRenderChoice("", kKeys, 4) == 0);
	CHECK(ParseRenderChoice("patch.render_scale=p1080\n", kKeys, 4) == 2);
	CHECK(ParseRenderChoice("a=1\npatch.render_scale=p720", kKeys, 4) == 3);              // no trailing newline
	CHECK(ParseRenderChoice("patch.render_scale=p720\npatch.render_scale=p1440\n", kKeys, 4) == 1); // the last line wins
	CHECK(ParseRenderChoice("patch.render_scale=bogus\n", kKeys, 4) == 0);
	CHECK(ParseRenderChoice("xpatch.render_scale=p720\n", kKeys, 4) == 0);                // only a line that starts with the key
	CHECK(WithRenderChoice("", "p1080") == "patch.render_scale=p1080\n");
	CHECK(WithRenderChoice("a=1\npatch.render_scale=p720\nb=2", "native") == "a=1\nb=2\npatch.render_scale=native\n");
	CHECK(WithRenderChoice("patch.render_scale=p720\npatch.render_scale=p1440\n", "p720") == "patch.render_scale=p720\n");
	for (int i = 0; i < 4; i++) {
		CHECK(ParseRenderChoice(WithRenderChoice("x=y\n", kKeys[i]), kKeys, 4) == i); // what the menu writes reads back
	}

	std::printf("MacosMenuConfigTests: %d checks, %d failed\n", g_checks, g_failed);
	return g_failed == 0 ? 0 : 1;
}
