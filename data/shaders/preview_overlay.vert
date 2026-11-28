#version 450 core

// Model Editor ground grid, forward arrow and size figure. Lines and the dot are widened to a number of pixels here, so they keep
// their thickness at any zoom (a core profile context has no wide lines).

layout (location = 0) in vec3 position;
layout (location = 1) in vec3 other;      // lines: the far end of the segment
layout (location = 2) in vec2 corner;     // lines: x = side seen from this end, y = side along the whole segment; dot: quad corner
layout (location = 3) in float half_width; // pixels
layout (location = 4) in float mode;       // 0 line, 1 dot, 2 plain triangle
layout (location = 5) in vec4 color;

layout (location = 0) uniform mat4 projection_view;
layout (location = 1) uniform vec2 viewport; // pixels

out vec4 v_color;
noperspective out vec2 v_pixel; // distance from the line's middle or the dot's centre, in pixels
flat out float v_half_width;
flat out float v_mode;

void main() {
	v_color = color;
	v_half_width = half_width;
	v_mode = mode;
	v_pixel = vec2(0.0);

	vec4 a = projection_view * vec4(position, 1.0);
	float reach = half_width + 1.0; // one pixel more for the smoothed edge

	if (mode < 0.5) {
		vec4 b = projection_view * vec4(other, 1.0);
		const float near_w = 0.05;
		if (a.w < near_w && b.w < near_w) {
			gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
			return;
		}
		if (a.w < near_w) {
			a = mix(a, b, (near_w - a.w) / (b.w - a.w));
		}
		if (b.w < near_w) {
			b = mix(b, a, (near_w - b.w) / (a.w - b.w));
		}
		vec2 along = (b.xy / b.w - a.xy / a.w) * viewport * 0.5;
		float len = length(along);
		if (len > 0.5) { // a line seen end-on stays empty
			vec2 normal = vec2(-along.y, along.x) / len;
			a.xy += normal * corner.x * reach * 2.0 / viewport * a.w;
			v_pixel = vec2(corner.y * reach, 0.0);
		}
	} else if (mode < 1.5) {
		a.xy += corner * reach * 2.0 / viewport * a.w;
		v_pixel = corner * reach;
	}

	gl_Position = a;
}
