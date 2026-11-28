#define DOCTEST_CONFIG_USE_STD_HEADERS
#include <doctest/doctest.h>

import std;
import PreviewView;
import <glm/glm.hpp>;
import <glm/gtc/matrix_transform.hpp>;

// Asana "Storm VFX R3: preview views, ground grid and size figure" (designs/proposals/storm-preview-views).
// MDX space: Z up, the model faces +X, its right is -Y.

namespace {
	constexpr std::array all_views { PreviewViewKind::game, PreviewViewKind::front, PreviewViewKind::side, PreviewViewKind::top };

	ViewBasis basis_of(const PreviewViewKind view) {
		const ViewAngles angles = preview_view_angles(view);
		return view_basis(angles.horizontal, angles.vertical);
	}

	/// Where a world direction points on screen: x right, y up.
	glm::vec2 on_screen(const ViewBasis& basis, const glm::vec3& direction) {
		return { glm::dot(direction, basis.right), glm::dot(direction, basis.up) };
	}

	bool near(const glm::vec3& a, const glm::vec3& b, const float tolerance = 1e-4f) {
		return glm::length(a - b) < tolerance;
	}

	/// Normalised device coordinates of a point seen by the camera a framing describes.
	glm::vec2 ndc(const PreviewFraming& framing, const ViewBasis& basis, const float aspect, const bool orthographic, const glm::vec3& point) {
		const glm::mat4 view = glm::lookAt(framing.target - basis.forward * framing.distance, framing.target, basis.up);
		const glm::vec4 clip = preview_projection(orthographic, framing.distance, aspect, 0.1f, 20'000.f) * view * glm::vec4(point, 1.f);
		return glm::vec2(clip) / clip.w;
	}
}

TEST_CASE("the field of view is the one glm made of 70 radians, about 50.7 degrees") {
	const glm::mat4 old = glm::perspective(70.f, 1.5f, 0.1f, 20'000.f);
	const glm::mat4 now = preview_projection(false, 20.f, 1.5f, 0.1f, 20'000.f);
	for (int column = 0; column < 4; ++column) {
		for (int row = 0; row < 4; ++row) {
			CHECK(now[column][row] == doctest::Approx(old[column][row]).epsilon(1e-5));
		}
	}
	CHECK(glm::degrees(2.f * std::atan(1.f / old[1][1])) == doctest::Approx(50.704).epsilon(1e-4));
	CHECK(glm::degrees(preview_fov_y) == doctest::Approx(50.704).epsilon(1e-4));
}

TEST_CASE("the fixed views look the way the design says") {
	const glm::vec3 forward(1.f, 0.f, 0.f);
	const glm::vec3 up(0.f, 0.f, 1.f);

	const ViewBasis game = basis_of(PreviewViewKind::game);
	CHECK(glm::degrees(std::asin(-game.forward.z)) == doctest::Approx(56.0));
	CHECK(game.forward.x < 0.f); // from +X
	CHECK(on_screen(game, forward).y < 0.f);
	CHECK(on_screen(game, forward).x == doctest::Approx(0.0));

	const ViewBasis front = basis_of(PreviewViewKind::front);
	CHECK(near(front.forward, -forward));
	CHECK(near(front.up, up));

	const ViewBasis side = basis_of(PreviewViewKind::side);
	CHECK(near(side.forward, { 0.f, 1.f, 0.f })); // from the model's right, -Y
	CHECK(near(side.right, forward));             // forward points right
	CHECK(near(side.up, up));

	const ViewBasis top = basis_of(PreviewViewKind::top);
	CHECK(near(top.forward, -up));
	CHECK(near(top.up, -forward)); // forward points down the screen
	CHECK(near(top.right, { 0.f, 1.f, 0.f }));

	for (const PreviewViewKind view : all_views) {
		const ViewBasis basis = basis_of(view);
		CHECK(near(glm::cross(basis.right, basis.up), -basis.forward));
	}
}

TEST_CASE("a framed view shows the model, arrow and figure, as large as the margin allows") {
	const PreviewBounds bounds { { -90.f, -70.f, 0.f }, { 120.f, 70.f, 140.f } };
	for (const PreviewViewKind view : all_views) {
		for (const float aspect : { 0.5f, 1.f, 2.5f }) {
			CAPTURE(preview_view_name(view));
			CAPTURE(aspect);
			const ViewBasis basis = basis_of(view);
			const PreviewFraming framing = frame_preview(bounds, basis, aspect, true, true);

			std::vector<glm::vec3> points(std::from_range, arrow_head(arrow_length(bounds)));
			const glm::mat4 place = figure_transform(basis.right, figure_offset(bounds, basis.right));
			for (const glm::vec3& local : figure_triangles()) {
				points.emplace_back(place * glm::vec4(local, 1.f));
			}
			for (int corner = 0; corner < 8; ++corner) {
				points.push_back({ (corner & 1) ? bounds.maximum.x : bounds.minimum.x,
					(corner & 2) ? bounds.maximum.y : bounds.minimum.y,
					(corner & 4) ? bounds.maximum.z : bounds.minimum.z });
			}
			float largest = 0.f;
			for (const glm::vec3& point : points) {
				const glm::vec2 at = ndc(framing, basis, aspect, true, point);
				largest = std::max({ largest, std::abs(at.x), std::abs(at.y) });
			}
			// The ground origin is framed too, so the largest point sits on the margin or just inside it.
			CHECK(largest <= 1.f / framing_margin + 1e-3f);
			CHECK(largest >= 1.f / framing_margin - 1e-3f);
		}
	}
}

TEST_CASE("going from a fixed view to perspective keeps the apparent size at the orbit centre") {
	const ViewBasis basis = basis_of(PreviewViewKind::game);
	const PreviewFraming framing = frame_preview(default_preview_bounds, basis, 1.3f, false, false);
	const glm::vec3 point = framing.target + basis.right * 30.f + basis.up * 20.f;
	const glm::vec2 flat = ndc(framing, basis, 1.3f, true, point);
	const glm::vec2 deep = ndc(framing, basis, 1.3f, false, point);
	CHECK(flat.x == doctest::Approx(deep.x).epsilon(1e-4));
	CHECK(flat.y == doctest::Approx(deep.y).epsilon(1e-4));
}

TEST_CASE("extents that cannot be framed fall back to the next box, then to a default") {
	const PreviewBounds good { { -1.f, -1.f, 0.f }, { 1.f, 1.f, 2.f } };
	const float nan = std::numeric_limits<float>::quiet_NaN();
	const float inf = std::numeric_limits<float>::infinity();
	CHECK(usable_bounds(good));
	CHECK_FALSE(usable_bounds({ glm::vec3(0.f), glm::vec3(0.f) }));
	CHECK_FALSE(usable_bounds({ glm::vec3(nan, 0.f, 0.f), good.maximum }));
	CHECK_FALSE(usable_bounds({ good.minimum, glm::vec3(inf) }));
	CHECK_FALSE(usable_bounds({ good.maximum, good.minimum }));
	CHECK_FALSE(usable_bounds({ glm::vec3(-1e30f), glm::vec3(1e30f) }));

	CHECK(choose_bounds({ { glm::vec3(0.f), glm::vec3(0.f) }, good }).maximum == good.maximum);
	CHECK(choose_bounds({ { glm::vec3(nan), glm::vec3(nan) } }).maximum == default_preview_bounds.maximum);
}

TEST_CASE("the arrow reaches past the model and the figure stands 60 units outside it on the screen's left") {
	CHECK(arrow_length({ glm::vec3(-10.f), glm::vec3(10.f) }) == 160.f);
	CHECK(arrow_length({ glm::vec3(-10.f), glm::vec3(200.f, 10.f, 10.f) }) == 248.f);

	const PreviewBounds bounds { { -20.f, -90.f, 0.f }, { 50.f, 70.f, 100.f } };
	CHECK(figure_offset(bounds, basis_of(PreviewViewKind::front).right) == doctest::Approx(-150.0)); // right = +Y
	CHECK(figure_offset(bounds, basis_of(PreviewViewKind::side).right) == doctest::Approx(-80.0));   // right = +X
	// A model wholly right of the origin does not pull the figure past the origin.
	CHECK(figure_offset({ { 100.f, 100.f, 0.f }, { 200.f, 200.f, 10.f } }, glm::vec3(0.f, 1.f, 0.f)) == doctest::Approx(-60.0));

	const glm::vec3 right(0.f, 1.f, 0.f);
	CHECK(near(glm::vec3(figure_transform(right, -150.f) * glm::vec4(0.f, 0.f, 0.f, 1.f)), { 0.f, -150.f, 0.f }));
	CHECK(near(glm::vec3(figure_transform(right, -150.f) * glm::vec4(10.f, 0.f, 5.f, 1.f)), { 0.f, -140.f, 5.f }));
}

TEST_CASE("the figure is 184 units high and stands on the ground") {
	const std::vector<glm::vec3> figure = figure_triangles();
	REQUIRE(!figure.empty());
	CHECK(figure.size() % 3 == 0);
	const auto [low, high] = std::ranges::minmax(figure | std::views::transform([](const glm::vec3& p) { return p.z; }));
	CHECK(low == doctest::Approx(0.0));
	CHECK(high == doctest::Approx(figure_height).epsilon(0.001));
}

TEST_CASE("the grid is 1024 wide with brighter lines every 128, and only the axes in Front and Side") {
	const std::vector<GroundLine> game = ground_lines(PreviewViewKind::game);
	CHECK(game.size() == 34); // 17 positions in two directions
	CHECK(std::ranges::count(game, GroundLineKind::minor, &GroundLine::kind) == 16);
	CHECK(std::ranges::count(game, GroundLineKind::major, &GroundLine::kind) == 16);
	CHECK(game.back().kind == GroundLineKind::axis);
	for (const GroundLine& line : game) {
		CHECK(line.from.z == 0.f);
		CHECK(glm::length(line.to - line.from) == doctest::Approx(1024.0));
		if (line.kind == GroundLineKind::major) {
			const float c = line.from.x == line.to.x ? line.from.x : line.from.y;
			CHECK(std::fmod(c, 128.f) == 0.f);
		}
	}
	CHECK(ground_lines(std::nullopt).size() == 34); // orbited by hand
	CHECK(ground_lines(PreviewViewKind::top).size() == 34);

	const std::vector<GroundLine> front = ground_lines(PreviewViewKind::front);
	REQUIRE(front.size() == 2);
	CHECK(front[1].to.y == 512.f); // the ground line, along Y
	CHECK(front[1].width == 1.5f);
	const std::vector<GroundLine> side = ground_lines(PreviewViewKind::side);
	REQUIRE(side.size() == 2);
	CHECK(side[0].to.x == 512.f);
	CHECK(side[0].width == 1.5f);
}

TEST_CASE("remembered view and background names parse back and refuse anything else") {
	for (const PreviewViewKind view : all_views) {
		CHECK(parse_preview_view(preview_view_key(view)) == view);
	}
	for (const PreviewBackground background : { PreviewBackground::grey_green, PreviewBackground::dark_grey, PreviewBackground::grey }) {
		CHECK(parse_preview_background(preview_background_key(background)) == background);
	}
	CHECK_FALSE(parse_preview_view("").has_value());
	CHECK_FALSE(parse_preview_view("orbit").has_value());
	CHECK_FALSE(parse_preview_background("4").has_value());
	CHECK(preview_background_color(PreviewBackground::grey) == glm::vec3(0.3f));
}
