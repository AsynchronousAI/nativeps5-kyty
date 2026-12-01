#version 450 core

// nps5: clean-up of a MetalFX frame-interpolated frame (KYTY_METALFX_FG_CLAMP, default on). The interpolator
// rebuilds a frame from the previous and the current game frame with motion and depth; where those are wrong
// (animated face screens, translucent objects, anything the game draws without depth or motion) it fills the
// pixel with what it believes is behind, for example flat sky blue on a character's visor. A pixel whose colour
// lies well outside everything the two real frames show around it (their per-channel box over a small
// neighbourhood) is not a plausible in-between colour; it is replaced by the average of the two real frames.
// Pixels the interpolator got right are within the box and pass through unchanged.

layout(location = 0) out vec4 out_color;

layout(binding = 0) uniform sampler2D interpolated_frame;
layout(binding = 1) uniform sampler2D previous_frame;
layout(binding = 2) uniform sampler2D current_frame;

layout(push_constant) uniform Parameters {
	ivec2 size;
	float threshold;
	float radius;
} parameters;

void main() {
	ivec2 centre = ivec2(gl_FragCoord.xy);
	vec4  guess  = texelFetch(interpolated_frame, centre, 0);
	int   step_px = max(int(parameters.radius), 1);
	vec3  low  = vec3(1.0e30);
	vec3  high = vec3(-1.0e30);
	for (int y = -1; y <= 1; ++y) {
		for (int x = -1; x <= 1; ++x) {
			ivec2 at = clamp(centre + ivec2(x, y) * step_px, ivec2(0), parameters.size - 1);
			vec3  a  = texelFetch(previous_frame, at, 0).rgb;
			vec3  b  = texelFetch(current_frame, at, 0).rgb;
			low  = min(low, min(a, b));
			high = max(high, max(a, b));
		}
	}
	vec3  outside = max(max(low - guess.rgb, guess.rgb - high), vec3(0.0));
	float excess  = max(outside.r, max(outside.g, outside.b));
	float replace = smoothstep(parameters.threshold, parameters.threshold * 2.0, excess);
	vec3  average = 0.5 * (texelFetch(previous_frame, centre, 0).rgb + texelFetch(current_frame, centre, 0).rgb);
	out_color = vec4(mix(guess.rgb, average, replace), guess.a);
}
