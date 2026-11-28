module;

#include <algorithm>
#include <array>
#include <cmath>
#include <initializer_list>
#include <limits>
#include <numbers>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

export module PreviewView;

import <glm/glm.hpp>;
import <glm/gtc/matrix_transform.hpp>;

/// The Model Editor's preview views, ground grid, forward arrow and size figure: the math, without Qt or GL.
/// MDX space: Z up, models face +X, the model's right is -Y. The camera angles are ModelEditorCamera's.

export enum class PreviewViewKind { game, front, side, top };
export enum class PreviewBackground { grey_green, dark_grey, grey };

/// One setting for the whole Model Editor.
export struct PreviewOptions {
	bool grid = true;
	bool arrow = true;
	bool figure = true;
	PreviewBackground background = PreviewBackground::grey_green;
};

/// The vertical field of view of the Model Editor camera, in radians (about 50.7 degrees). The camera used to pass 70 to
/// glm::perspective, which reads radians: 70 rad has the same half-angle tangent as 70 - 22 pi, so this is the projection the
/// perspective view always had, written honestly.
export inline const float preview_fov_y = static_cast<float>(70.0 - 22.0 * std::numbers::pi);

export struct ViewAngles {
	float horizontal;
	float vertical;
};

export ViewAngles preview_view_angles(const PreviewViewKind view) {
	constexpr float quarter = std::numbers::pi_v<float> / 2.f;
	switch (view) {
		case PreviewViewKind::front: // from +X, level
			return { -quarter, 0.f };
		case PreviewViewKind::side: // from the model's right (-Y), forward points right
			return { 0.f, 0.f };
		case PreviewViewKind::top: // straight down, forward points down the screen
			return { -quarter, -quarter };
		case PreviewViewKind::game:
		default: // from +X, 56 degrees down
			return { -quarter, -56.f * std::numbers::pi_v<float> / 180.f };
	}
}

export struct ViewBasis {
	glm::vec3 right;
	glm::vec3 up;
	glm::vec3 forward; // from the camera into the scene
};

/// Worked out from the angles rather than from a world up vector, so it also holds straight down.
export ViewBasis view_basis(const float horizontal, const float vertical) {
	const glm::vec3 forward = glm::normalize(
		glm::vec3(std::cos(vertical) * std::sin(horizontal), std::cos(vertical) * std::cos(horizontal), std::sin(vertical)));
	const glm::vec3 right(std::cos(horizontal), -std::sin(horizontal), 0.f);
	return { right, glm::normalize(glm::cross(right, forward)), forward };
}

/// Half the height an orthographic view shows. It equals what the perspective camera shows at the orbit centre, so going from one
/// to the other keeps the apparent size there.
export float ortho_half_height(const float distance) {
	return distance * std::tan(preview_fov_y * 0.5f);
}

export glm::mat4 preview_projection(
	const bool orthographic,
	const float distance,
	const float aspect,
	const float near_plane,
	const float far_plane
) {
	if (orthographic) {
		const float half_height = ortho_half_height(distance);
		const float half_width = half_height * aspect;
		// Behind the eye too: zooming in must not cut the near side of the model away.
		return glm::ortho(-half_width, half_width, -half_height, half_height, -far_plane, far_plane);
	}
	return glm::perspective(preview_fov_y, aspect, near_plane, far_plane);
}

export struct PreviewBounds {
	glm::vec3 minimum;
	glm::vec3 maximum;
};

export inline const PreviewBounds default_preview_bounds { glm::vec3(-64.f, -64.f, 0.f), glm::vec3(64.f, 64.f, 128.f) };

/// Extents come from files: only finite, ordered, non-empty boxes of a sane size can be framed.
export bool usable_bounds(const PreviewBounds& bounds) {
	constexpr float limit = 100'000.f;
	for (int axis = 0; axis < 3; ++axis) {
		const float low = bounds.minimum[axis];
		const float high = bounds.maximum[axis];
		if (!std::isfinite(low) || !std::isfinite(high) || low > high || std::abs(low) > limit || std::abs(high) > limit) {
			return false;
		}
	}
	return glm::length(bounds.maximum - bounds.minimum) > 0.001f;
}

/// The first usable box of the candidates (the sequence's, then the model's), else a unit sized default.
export PreviewBounds choose_bounds(const std::initializer_list<PreviewBounds> candidates) {
	for (const PreviewBounds& bounds : candidates) {
		if (usable_bounds(bounds)) {
			return bounds;
		}
	}
	return default_preview_bounds;
}

// --- Forward arrow ------------------------------------------------------------------------------------------------------------------

export constexpr float arrow_head_length = 32.f;
export constexpr float arrow_head_half_width = 14.f;

/// Along +X from the origin: the larger of 160 and the model's reach along +X plus 48.
export float arrow_length(const PreviewBounds& bounds) {
	return std::max(160.f, bounds.maximum.x + 48.f);
}

/// Where the shaft ends (inside the head).
export glm::vec3 arrow_shaft_end(const float length) {
	return { length - 24.f, 0.f, 0.f };
}

/// Two crossed triangles, so the head shows from above and from the side.
export std::array<glm::vec3, 6> arrow_head(const float length) {
	const glm::vec3 tip(length, 0.f, 0.f);
	const float back = length - arrow_head_length;
	return { tip, { back, arrow_head_half_width, 0.f }, { back, -arrow_head_half_width, 0.f },
		tip, { back, 0.f, arrow_head_half_width }, { back, 0.f, -arrow_head_half_width } };
}

// --- Size figure --------------------------------------------------------------------------------------------------------------------

export constexpr float figure_height = 184.f;
export constexpr float figure_gap = 60.f;

namespace {
	struct Ring {
		float x;
		float z;
		float radius;
		float depth;
	};

	/// The surface through `rings` (bottom to top) with both ends closed, as triangles.
	void add_part(std::vector<glm::vec3>& out, const std::span<const Ring> rings) {
		constexpr int segments = 20;
		const auto point = [](const Ring& ring, const int i) {
			const float angle = static_cast<float>(i % segments) / segments * 2.f * std::numbers::pi_v<float>;
			return glm::vec3(ring.x + ring.radius * std::cos(angle), ring.depth * std::sin(angle), ring.z);
		};
		for (std::size_t r = 0; r + 1 < rings.size(); ++r) {
			for (int i = 0; i < segments; ++i) {
				out.insert(out.end(), { point(rings[r], i), point(rings[r], i + 1), point(rings[r + 1], i + 1) });
				out.insert(out.end(), { point(rings[r], i), point(rings[r + 1], i + 1), point(rings[r + 1], i) });
			}
		}
		for (const Ring* cap : { &rings.front(), &rings.back() }) {
			const glm::vec3 centre(cap->x, 0.f, cap->z);
			for (int i = 0; i < segments; ++i) {
				out.insert(out.end(), { centre, point(*cap, i), point(*cap, i + 1) });
			}
		}
	}
}

/// The 184 unit figure of the Storm VFX preview tool as a triangle list. Local space: x to the viewer's right, y depth, z up,
/// standing at the origin.
export std::vector<glm::vec3> figure_triangles() {
	std::vector<glm::vec3> out;
	for (const float side : { -1.f, 1.f }) {
		const std::array leg { Ring { 11.f * side, 0.f, 8.f, 8.f }, Ring { 11.f * side, 82.f, 10.f, 10.f } };
		add_part(out, leg);
		const std::array arm { Ring { 44.f * side, 84.f, 5.f, 5.f }, Ring { 26.f * side, 142.f, 7.f, 7.f } };
		add_part(out, arm);
	}
	const std::array torso { Ring { 0.f, 80.f, 19.f, 12.f }, Ring { 0.f, 145.f, 28.f, 15.f }, Ring { 0.f, 152.f, 12.f, 10.f } };
	add_part(out, torso);
	std::array<Ring, 9> head;
	for (int i = 0; i < 9; ++i) {
		const float z = -1.f + i / 4.f;
		const float radius = 17.f * std::sqrt(std::max(1.f - z * z, 0.01f));
		head[i] = { 0.f, figure_height - 17.f + 17.f * z, radius, radius };
	}
	add_part(out, head);
	return out;
}

/// How far along the screen's right axis the figure stands (negative: left): 60 units outside the model.
export float figure_offset(const PreviewBounds& bounds, const glm::vec3& right) {
	float reach = 0.f;
	for (int corner = 0; corner < 8; ++corner) {
		const glm::vec3 point(
			(corner & 1) ? bounds.maximum.x : bounds.minimum.x,
			(corner & 2) ? bounds.maximum.y : bounds.minimum.y,
			0.f);
		reach = std::min(reach, glm::dot(point, right));
	}
	return reach - figure_gap;
}

/// Local figure space to the world: turned to face the camera (about Z only) and moved `offset` along its right axis.
export glm::mat4 figure_transform(const glm::vec3& right, const float offset) {
	const glm::vec3 depth(-right.y, right.x, 0.f);
	return glm::mat4(
		glm::vec4(right, 0.f), glm::vec4(depth, 0.f), glm::vec4(0.f, 0.f, 1.f, 0.f), glm::vec4(right * offset, 1.f));
}

// --- Framing ------------------------------------------------------------------------------------------------------------------------

export struct PreviewFraming {
	glm::vec3 target; // the orbit centre, in the middle of the picture
	float distance;
};

export constexpr float framing_margin = 1.12f;

/// Frames the model, and the arrow and figure when they are shown, for an orthographic view along `basis`.
export PreviewFraming frame_preview(
	const PreviewBounds& bounds,
	const ViewBasis& basis,
	const float aspect,
	const bool with_arrow,
	const bool with_figure
) {
	glm::vec2 low(std::numeric_limits<float>::max());
	glm::vec2 high(std::numeric_limits<float>::lowest());
	const auto include = [&](const glm::vec3& point) {
		const glm::vec2 screen(glm::dot(point, basis.right), glm::dot(point, basis.up));
		low = glm::min(low, screen);
		high = glm::max(high, screen);
	};
	for (int corner = 0; corner < 8; ++corner) {
		include({ (corner & 1) ? bounds.maximum.x : bounds.minimum.x,
			(corner & 2) ? bounds.maximum.y : bounds.minimum.y,
			(corner & 4) ? bounds.maximum.z : bounds.minimum.z });
	}
	include(glm::vec3(0.f));
	if (with_arrow) {
		for (const glm::vec3& point : arrow_head(arrow_length(bounds))) {
			include(point);
		}
	}
	if (with_figure) {
		const glm::mat4 place = figure_transform(basis.right, figure_offset(bounds, basis.right));
		for (const glm::vec3& point : figure_triangles()) {
			include(glm::vec3(place * glm::vec4(point, 1.f)));
		}
	}

	const glm::vec2 centre = (low + high) * 0.5f;
	const glm::vec2 half = (high - low) * 0.5f;
	const float safe_aspect = aspect > 0.001f ? aspect : 1.f;
	const float half_height = std::max(half.y, half.x / safe_aspect) * framing_margin;
	const float depth = glm::dot((bounds.minimum + bounds.maximum) * 0.5f, basis.forward);
	return { basis.right * centre.x + basis.up * centre.y + basis.forward * depth,
		std::clamp(half_height / std::tan(preview_fov_y * 0.5f), 1.f, 20'000.f) };
}

// --- Ground grid --------------------------------------------------------------------------------------------------------------------

export enum class GroundLineKind { minor, major, axis };

export struct GroundLine {
	glm::vec3 from;
	glm::vec3 to;
	GroundLineKind kind;
	float width; // pixels at 100 % scale
};

export constexpr float grid_half_size = 512.f;
export constexpr float grid_spacing = 64.f;

/// 1024 x 1024 at height 0: a line every 64 units, brighter every 128, the two through the origin last (on top). In the fixed
/// Front and Side views (`view`) only those two are drawn: one of them is the ground line, the other is seen end-on.
export std::vector<GroundLine> ground_lines(const std::optional<PreviewViewKind> view) {
	std::vector<GroundLine> lines;
	const bool front = view == PreviewViewKind::front;
	const bool side = view == PreviewViewKind::side;
	constexpr float e = grid_half_size;
	if (!front && !side) {
		for (const GroundLineKind kind : { GroundLineKind::minor, GroundLineKind::major }) {
			const int count = static_cast<int>(grid_half_size / grid_spacing);
			for (int i = -count; i <= count; ++i) {
				if (i == 0 || (i % 2 == 0) != (kind == GroundLineKind::major)) {
					continue;
				}
				const float c = i * grid_spacing;
				lines.push_back({ { c, -e, 0.f }, { c, e, 0.f }, kind, 1.f });
				lines.push_back({ { -e, c, 0.f }, { e, c, 0.f }, kind, 1.f });
			}
		}
	}
	lines.push_back({ { -e, 0.f, 0.f }, { e, 0.f, 0.f }, GroundLineKind::axis, side ? 1.5f : 1.f });
	lines.push_back({ { 0.f, -e, 0.f }, { 0.f, e, 0.f }, GroundLineKind::axis, front ? 1.5f : 1.f });
	return lines;
}

// --- Names and colours --------------------------------------------------------------------------------------------------------------

export std::string_view preview_view_name(const PreviewViewKind view) {
	constexpr std::array<std::string_view, 4> names { "Game", "Front", "Side", "Top" };
	return names[static_cast<std::size_t>(view)];
}

/// The value remembered in the settings.
export std::string_view preview_view_key(const PreviewViewKind view) {
	constexpr std::array<std::string_view, 4> keys { "game", "front", "side", "top" };
	return keys[static_cast<std::size_t>(view)];
}

export std::optional<PreviewViewKind> parse_preview_view(const std::string_view key) {
	for (const PreviewViewKind view : { PreviewViewKind::game, PreviewViewKind::front, PreviewViewKind::side, PreviewViewKind::top }) {
		if (preview_view_key(view) == key) {
			return view;
		}
	}
	return std::nullopt;
}

export std::string_view preview_background_key(const PreviewBackground background) {
	constexpr std::array<std::string_view, 3> keys { "greygreen", "darkgrey", "grey" };
	return keys[static_cast<std::size_t>(background)];
}

export std::optional<PreviewBackground> parse_preview_background(const std::string_view key) {
	for (const PreviewBackground background : { PreviewBackground::grey_green, PreviewBackground::dark_grey, PreviewBackground::grey }) {
		if (preview_background_key(background) == key) {
			return background;
		}
	}
	return std::nullopt;
}

export glm::vec3 preview_background_color(const PreviewBackground background) {
	switch (background) {
		case PreviewBackground::dark_grey:
			return glm::vec3(0x2e, 0x2e, 0x2e) / 255.f;
		case PreviewBackground::grey: // the viewport's colour before there was a choice
			return glm::vec3(0.3f);
		case PreviewBackground::grey_green:
		default:
			return glm::vec3(0x2f, 0x3d, 0x2c) / 255.f;
	}
}
