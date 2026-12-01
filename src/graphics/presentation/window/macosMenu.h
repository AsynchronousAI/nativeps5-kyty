#ifndef EMULATOR_SRC_GRAPHICS_PRESENTATION_WINDOW_MACOSMENU_H_
#define EMULATOR_SRC_GRAPHICS_PRESENTATION_WINDOW_MACOSMENU_H_

struct SDL_Window;

namespace Libs::Graphics {

// Builds the macOS menu bar (Quit Cmd+Q, Fullscreen, Overlay, and live MetalFX Upscaling /
// Frame Generation selectors) on the main thread when the window is created, only with
// KYTY_MACOS_MENUBAR=1 (macosMenuConfig.h): off, the application keeps its own main menu. No-op
// outside Apple.
void MacosMenuInit(SDL_Window* window);
void MacosMenuSync();
void MacosMenuShutdown();

} // namespace Libs::Graphics

#endif // EMULATOR_SRC_GRAPHICS_PRESENTATION_WINDOW_MACOSMENU_H_
