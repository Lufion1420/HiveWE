#version 450 core

in vec4 v_color;
noperspective in vec2 v_pixel;
flat in float v_half_width;
flat in float v_mode;

out vec4 out_color;

void main() {
	float coverage = v_mode < 1.5 ? clamp(v_half_width + 0.5 - length(v_pixel), 0.0, 1.0) : 1.0;
	out_color = vec4(v_color.rgb, v_color.a * coverage);
	if (out_color.a < 0.004) {
		discard; // nothing to see, so nothing written to the depth buffer
	}
}
