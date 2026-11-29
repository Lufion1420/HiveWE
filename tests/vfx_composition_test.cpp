// doctest forward-declares std::char_traits<char>; std::string needs the real one before doctest.h when only `import std` follows.
#include <string>
#include <doctest/doctest.h>

import std;
import VfxComposition;

using namespace vfx;

namespace {
	constexpr float nan_f = std::numeric_limits<float>::quiet_NaN();
	constexpr float inf_f = std::numeric_limits<float>::infinity();
	constexpr double nan_d = std::numeric_limits<double>::quiet_NaN();
	constexpr double inf_d = std::numeric_limits<double>::infinity();

	Effect sanitized(Effect effect) {
		sanitize(effect);
		return effect;
	}

	void check_range(float Effect::* field, const float low, const float high, const float fallback) {
		const auto run = [field](const float value) {
			Effect effect;
			effect.*field = value;
			return sanitized(effect).*field;
		};
		CHECK(run(low) == low);
		CHECK(run(high) == high);
		CHECK(run(std::nextafter(low, -inf_f)) == low);
		CHECK(run(std::nextafter(high, inf_f)) == high);
		CHECK(run(-std::numeric_limits<float>::max()) == low);
		CHECK(run(std::numeric_limits<float>::max()) == high);
		CHECK(run(nan_f) == fallback);
		CHECK(run(inf_f) == fallback);
		CHECK(run(-inf_f) == fallback);
	}

	std::vector<std::uint32_t> ids(const Composition& composition) {
		std::vector<std::uint32_t> result;
		for (const Effect& effect : composition.effects()) {
			result.push_back(effect.id);
		}
		return result;
	}

	Effect timed(const double delay, const double remove_at) {
		Effect effect;
		effect.delay = delay;
		effect.remove_at = remove_at;
		return effect;
	}
} // namespace

TEST_CASE("vfx composition: sanitize keeps valid values") {
	Effect effect;
	effect.id = 7;
	effect.model = { Source::pack, "C:\\a.wmpack\\b.mdx" };
	effect.delay = 2.5;
	effect.offset_x = 3.f;
	effect.offset_y = -4.f;
	effect.height = 5.f;
	effect.scale = 2.f;
	effect.facing = 90.f;
	effect.pitch = -30.f;
	effect.roll = 45.f;
	effect.tint = { 1, 2, 3 };
	effect.opacity = 0.5f;
	effect.animation = "Stand";
	effect.speed = 2.f;
	effect.end = EndMode::remove_at;
	effect.remove_at = 9.0;
	effect.hidden = true;

	const Effect out = sanitized(effect);
	CHECK(out.id == 7);
	CHECK(out.model.source == Source::pack);
	CHECK(out.model.path == effect.model.path);
	CHECK(out.delay == 2.5);
	CHECK(out.offset_x == 3.f);
	CHECK(out.offset_y == -4.f);
	CHECK(out.height == 5.f);
	CHECK(out.scale == 2.f);
	CHECK(out.facing == 90.f);
	CHECK(out.pitch == -30.f);
	CHECK(out.roll == 45.f);
	CHECK(out.tint == effect.tint);
	CHECK(out.opacity == 0.5f);
	CHECK(out.animation == "Stand");
	CHECK(out.speed == 2.f);
	CHECK(out.end == EndMode::remove_at);
	CHECK(out.remove_at == 9.0);
	CHECK(out.hidden);
}

TEST_CASE("vfx composition: sanitize limits every float field") {
	check_range(&Effect::offset_x, -10000.f, 10000.f, 0.f);
	check_range(&Effect::offset_y, -10000.f, 10000.f, 0.f);
	check_range(&Effect::height, -10000.f, 10000.f, 0.f);
	check_range(&Effect::scale, 0.01f, 100.f, 1.f);
	check_range(&Effect::pitch, -180.f, 180.f, 0.f);
	check_range(&Effect::roll, -180.f, 180.f, 0.f);
	check_range(&Effect::opacity, 0.f, 1.f, 1.f);
	check_range(&Effect::speed, min_speed, max_speed, 1.f);
	CHECK(min_speed == 0.05f);
	CHECK(max_speed == 10.f);
}

TEST_CASE("vfx composition: sanitize wraps the facing") {
	const auto run = [](const float value) {
		Effect effect;
		effect.facing = value;
		return sanitized(effect).facing;
	};
	CHECK(run(0.f) == 0.f);
	CHECK(run(359.f) == 359.f);
	CHECK(run(360.f) == 0.f);
	CHECK(run(725.f) == 5.f);
	CHECK(run(-90.f) == 270.f);
	CHECK(run(-360.f) == 0.f);
	// Adding 360 to a tiny negative angle rounds to 360
	CHECK(run(-1e-8f) == 0.f);
	for (const float huge : { 1e30f, -1e30f, std::numeric_limits<float>::max() }) {
		const float wrapped = run(huge);
		CHECK(wrapped >= 0.f);
		CHECK(wrapped < 360.f);
	}
	CHECK(run(nan_f) == 0.f);
	CHECK(run(inf_f) == 0.f);
	CHECK(run(-inf_f) == 0.f);
}

TEST_CASE("vfx composition: sanitize limits delay and remove_at") {
	CHECK(max_time == 600.0);
	const auto delay_of = [](const double value) { return sanitized(timed(value, 600.0)).delay; };
	CHECK(delay_of(0.0) == 0.0);
	CHECK(delay_of(-1.0) == 0.0);
	CHECK(delay_of(599.99) == 599.99);
	CHECK(delay_of(599.991) == 599.99);
	CHECK(delay_of(1e300) == 599.99);
	CHECK(delay_of(nan_d) == 0.0);
	CHECK(delay_of(inf_d) == 0.0);
	CHECK(delay_of(-inf_d) == 0.0);

	const auto remove_of = [](const double delay, const double value) { return sanitized(timed(delay, value)).remove_at; };
	CHECK(remove_of(2.0, 2.01) == doctest::Approx(2.01));
	CHECK(remove_of(2.0, 2.0) == doctest::Approx(2.01));
	CHECK(remove_of(2.0, 0.0) == doctest::Approx(2.01));
	CHECK(remove_of(2.0, -1e300) == doctest::Approx(2.01));
	CHECK(remove_of(2.0, 600.0) == 600.0);
	CHECK(remove_of(2.0, 600.5) == 600.0);
	CHECK(remove_of(2.0, 1e300) == 600.0);
	CHECK(remove_of(2.0, nan_d) == 3.0);
	CHECK(remove_of(2.0, inf_d) == 3.0);
	CHECK(remove_of(2.0, -inf_d) == 3.0);
	CHECK(remove_of(599.5, nan_d) == 600.0);

	const Effect last = sanitized(timed(700.0, 0.0));
	CHECK(last.delay == 599.99);
	CHECK(last.remove_at <= 600.0);
	CHECK(last.remove_at > last.delay);

	const Effect all_bad = sanitized(timed(nan_d, nan_d));
	CHECK(all_bad.delay == 0.0);
	CHECK(all_bad.remove_at == 1.0);
}

TEST_CASE("vfx composition: add gives new ids, sanitises and picks remove_at") {
	Composition composition;
	CHECK(composition.effects().empty());
	CHECK(composition.ground.empty());
	CHECK(composition.caster.shown);
	CHECK(composition.target.model.path.empty());
	CHECK(target_x == 0.f);
	CHECK(caster_x == -500.f);

	Effect first;
	first.id = 99;
	first.delay = 3.0;
	first.scale = 1000.f;
	const std::uint32_t a = composition.add(first);
	CHECK(a != 0);
	const Effect* stored = composition.find(a);
	REQUIRE(stored != nullptr);
	CHECK(stored->id == a);
	CHECK(stored->scale == 100.f);
	CHECK(stored->remove_at == 4.0);

	const std::uint32_t late = composition.add(timed(599.5, 0.0));
	CHECK(composition.find(late)->remove_at == 600.0);
	const std::uint32_t chosen = composition.add(timed(1.0, 8.0));
	CHECK(composition.find(chosen)->remove_at == 8.0);
	const std::uint32_t bad = composition.add(timed(1.0, nan_d));
	CHECK(composition.find(bad)->remove_at == 2.0);
	CHECK(ids(composition) == std::vector { a, late, chosen, bad });
}

TEST_CASE("vfx composition: ids stay unique after remove and duplicate keeps order") {
	Composition composition;
	Effect named;
	named.animation = "first";
	const std::uint32_t a = composition.add(named);
	const std::uint32_t b = composition.add(Effect {});
	const std::optional<std::uint32_t> copy = composition.duplicate(a);
	REQUIRE(copy.has_value());
	CHECK(*copy != a);
	CHECK(*copy != b);
	CHECK(ids(composition) == std::vector { a, *copy, b });
	CHECK(composition.find(*copy)->animation == "first");

	const std::optional<std::uint32_t> last = composition.duplicate(b);
	REQUIRE(last.has_value());
	CHECK(ids(composition) == std::vector { a, *copy, b, *last });

	CHECK(composition.remove(*last));
	CHECK_FALSE(composition.remove(*last));
	CHECK(composition.find(*last) == nullptr);
	const std::uint32_t after = composition.add(Effect {});
	CHECK(after > *last);

	CHECK_FALSE(composition.duplicate(12345).has_value());
	CHECK_FALSE(composition.duplicate(0).has_value());
	CHECK_FALSE(composition.remove(0));
	CHECK(composition.effects().size() == 4);

	// Enough duplicates to reallocate while the source is being copied
	for (int i = 0; i < 40; i++) {
		REQUIRE(composition.duplicate(a).has_value());
	}
	std::vector<std::uint32_t> all = ids(composition);
	std::ranges::sort(all);
	CHECK(std::ranges::adjacent_find(all) == all.end());
	CHECK(composition.find(composition.effects()[1].id)->animation == "first");
}

TEST_CASE("vfx composition: insert_loaded keeps ids and refuses bad ones") {
	Composition composition;
	Effect loaded;
	CHECK_FALSE(composition.insert_loaded(loaded));
	loaded.id = 10;
	loaded.delay = 1.0;
	loaded.speed = 99.f;
	CHECK(composition.insert_loaded(loaded));
	CHECK_FALSE(composition.insert_loaded(loaded));
	CHECK(composition.find(10)->speed == max_speed);
	// A loaded effect never gets the "not set" remove_at of a new one
	CHECK(composition.find(10)->remove_at == doctest::Approx(1.01));

	loaded.id = 3;
	CHECK(composition.insert_loaded(loaded));
	CHECK(composition.add(Effect {}) == 11);
	CHECK(ids(composition) == std::vector<std::uint32_t> { 10, 3, 11 });

	constexpr std::uint32_t last_id = std::numeric_limits<std::uint32_t>::max();
	loaded.id = last_id;
	CHECK(composition.insert_loaded(loaded));
	CHECK(composition.add(Effect {}) == 0);
	CHECK_FALSE(composition.duplicate(10).has_value());
	CHECK(composition.effects().size() == 4);
}

TEST_CASE("vfx composition: set_delay moves remove_at") {
	Composition composition;
	const std::uint32_t id = composition.add(timed(2.0, 5.0));
	CHECK(composition.set_delay(id, 4.0));
	CHECK(composition.find(id)->delay == 4.0);
	CHECK(composition.find(id)->remove_at == 7.0);
	CHECK(composition.set_delay(id, 1.0));
	CHECK(composition.find(id)->remove_at == 4.0);

	// Below zero: the delay stops at 0 and remove_at moves only as far
	CHECK(composition.set_delay(id, -50.0));
	CHECK(composition.find(id)->delay == 0.0);
	CHECK(composition.find(id)->remove_at == 3.0);

	CHECK(composition.set_delay(id, 598.0));
	CHECK(composition.find(id)->remove_at == 600.0);
	CHECK(composition.set_delay(id, 1000.0));
	CHECK(composition.find(id)->delay == 599.99);
	CHECK(composition.find(id)->remove_at == 600.0);

	CHECK_FALSE(composition.set_delay(id, nan_d));
	CHECK_FALSE(composition.set_delay(id, inf_d));
	CHECK(composition.find(id)->delay == 599.99);
	CHECK_FALSE(composition.set_delay(id + 1, 1.0));

	// A short effect moved far keeps its length
	const std::uint32_t other = composition.add(timed(599.0, 599.5));
	CHECK(composition.set_delay(other, 10.0));
	CHECK(composition.find(other)->remove_at == doctest::Approx(10.5));
}

TEST_CASE("vfx composition: replace") {
	Composition composition;
	const std::uint32_t a = composition.add(Effect {});
	const std::uint32_t b = composition.add(Effect {});

	Effect changed = *composition.find(a);
	changed.opacity = -4.f;
	changed.animation = "Death";
	CHECK(composition.replace(changed));
	CHECK(composition.find(a)->opacity == 0.f);
	CHECK(composition.find(a)->animation == "Death");
	CHECK(ids(composition) == std::vector { a, b });

	// Passing the stored effect itself is allowed
	CHECK(composition.replace(*composition.find(a)));
	CHECK(composition.find(a)->animation == "Death");

	changed.id = 500;
	CHECK_FALSE(composition.replace(changed));
	changed.id = 0;
	CHECK_FALSE(composition.replace(changed));
	CHECK(composition.effects().size() == 2);
}
