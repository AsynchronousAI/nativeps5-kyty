#ifndef EMULATOR_SRC_GRAPHICS_HOST_GPU_RENDERER_METALFXLOGIC_H_
#define EMULATOR_SRC_GRAPHICS_HOST_GPU_RENDERER_METALFXLOGIC_H_

// nps5 MetalFX: the environment parsing and the small calculations of metalfx.cpp and swapchain.cpp
// that need no GPU, in one header so tests/MetalFxLogicTests.cpp can run them stand-alone (no
// Vulkan, no Metal).
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>

namespace Libs::Graphics::MetalFx {

enum class Mode : uint8_t { Off = 0, Spatial = 1, Temporal = 2 };

// KYTY_METALFX: "1" or "temporal" = temporal, "spatial" = spatial, any other text = off. Unset =
// off.
[[nodiscard]] inline Mode ParseUpscaleMode(const char* value) {
	if (value == nullptr) {
		return Mode::Off;
	}
	if (std::strcmp(value, "1") == 0 || std::strcmp(value, "temporal") == 0) {
		return Mode::Temporal;
	}
	return std::strcmp(value, "spatial") == 0 ? Mode::Spatial : Mode::Off;
}

// KYTY_METALFX_FG: "1", "on", "true" or "2x" = frame generation on. Unset or anything else = off.
[[nodiscard]] inline bool ParseFrameGen(const char* value) {
	return value != nullptr && (std::strcmp(value, "1") == 0 || std::strcmp(value, "on") == 0 ||
	                            std::strcmp(value, "true") == 0 || std::strcmp(value, "2x") == 0);
}

// Requested(): true when anything of MetalFX is switched on. With no environment variable set it is
// false, so a title that never asks for MetalFX takes none of its code paths.
[[nodiscard]] inline bool RequestedFlag(Mode mode, bool frame_gen, bool find, bool find_wide,
                                        bool ue) {
	return mode != Mode::Off || frame_gen || find || find_wide || ue;
}

// A number from the environment inside [low, high]; unset, not a number or out of range = fallback.
// (KYTY_METALFX_FG_CLAMP_THRESHOLD and _RADIUS.)
[[nodiscard]] inline float ClampEnvValue(const char* text, float fallback, float low, float high) {
	const float parsed = text != nullptr ? std::strtof(text, nullptr) : -1.0f;
	return parsed >= low && parsed <= high ? parsed : fallback;
}

// Frame pacing of the generated frame: the interpolated frame is shown for just under half of the
// frame interval (0.48), never longer than 22 ms. dt_s = seconds between the two real frames.
[[nodiscard]] inline int64_t PaceHalfIntervalNs(float dt_s) {
	return std::min<int64_t>(static_cast<int64_t>(dt_s * 0.48f * 1e9f), 22'000'000LL);
}

// What the game's 576-byte camera constant buffer says about the projection (offset 128 = 4x4
// floats): m0 = f / aspect, m5 = f = 1 / tan(fov / 2), m10 = -far / (far - near), m11 = +-1, m14 =
// near * far / (far - near).
struct Projection {
	float near_plane = 0.1f;
	float far_plane  = 1000.0f;
	float fov_deg    = 60.0f;
	float aspect     = 16.0f / 9.0f;
};

// True when m[0..15] is a perspective projection of this game: both scales above 0.2, aspect (m5 /
// m0) between 1.6 and 1.9, no skew (m1, m4 zero), m15 zero and |m11| = 1. Fills `out` with the near
// and far plane, the vertical field of view and the aspect ratio.
[[nodiscard]] inline bool DetectProjection(const float* m, Projection& out) {
	const auto zero = [](float v) { return std::fabs(v) < 1e-6f; };
	if (!(m[0] > 0.2f && m[5] > 0.2f) || m[5] / m[0] < 1.6f || m[5] / m[0] > 1.9f || !zero(m[1]) ||
	    !zero(m[4]) || !zero(m[15]) || std::fabs(std::fabs(m[11]) - 1.0f) > 1e-5f) {
		return false;
	}
	const float a = m[10], b = m[14];
	out.near_plane = a != 0.0f ? std::clamp(std::fabs(b / a), 0.01f, 10.0f) : 0.1f;
	out.far_plane  = std::fabs(a + 1.0f) > 1e-5f
	                     ? std::clamp(std::fabs(b / (a + 1.0f)), out.near_plane + 1.0f, 100000.0f)
	                     : 1000.0f;
	out.fov_deg    = 2.0f * std::atan(1.0f / m[5]) * (180.0f / 3.14159265f);
	out.aspect     = m[5] / m[0];
	return true;
}

// Whether a pass's sizes take the scaler (TryMetalFxUpscale): a real upscale, the input smaller
// than the output in both directions, from an input no wider than max_in_w (KYTY_METALFX_MAX_IN_W).
// allow_same (KYTY_METALFX_AA=1, Playroom layout only) also takes an input of the output's own size
// (MetalFX as a temporal anti-aliasing filter), never a larger input and never one wider than
// max_in_w.
[[nodiscard]] inline bool UpscaleSizesOk(uint32_t in_w, uint32_t in_h, uint32_t out_w,
                                         uint32_t out_h, uint32_t max_in_w, bool allow_same) {
	if (in_w > max_in_w) {
		return false;
	}
	return allow_same ? in_w <= out_w && in_h <= out_h : in_w < out_w && in_h < out_h;
}

} // namespace Libs::Graphics::MetalFx

#endif // EMULATOR_SRC_GRAPHICS_HOST_GPU_RENDERER_METALFXLOGIC_H_
