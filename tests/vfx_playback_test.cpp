// doctest forward-declares std::char_traits<char>; std::string needs the real one before doctest.h when only `import std` follows.
#include <string>
#include <doctest/doctest.h>

import std;
import VfxComposition;
import VfxPlayback;

using namespace vfx;

namespace {
	constexpr double nan_d = std::numeric_limits<double>::quiet_NaN();
	constexpr double inf_d = std::numeric_limits<double>::infinity();
	constexpr double epsilon = 1e-6;

	Sequence once(const char* name, const double length) {
		return { name, length, false, 0.f };
	}

	Sequence loop(const char* name, const double length) {
		return { name, length, true, 0.f };
	}

	Effect effect_at(const double delay) {
		Effect effect;
		effect.delay = delay;
		effect.remove_at = delay + 1.0;
		return effect;
	}

	Effect removed_at(const double delay, const double remove_at) {
		Effect effect = effect_at(delay);
		effect.end = EndMode::remove_at;
		effect.remove_at = remove_at;
		return effect;
	}

	/// An effect and its model with the timing worked out once
	struct Run {
		Effect effect;
		ModelTiming model;
		Timing plan;

		Run(Effect e, std::vector<Sequence> sequences, const double life = 0.0)
			: effect(std::move(e)), model { std::move(sequences), life }, plan(timing(effect, model)) {}

		Pose at(const double time) const {
			return pose(effect, model, plan, time);
		}
	};

	std::vector<Sequence> birth_stand_death() {
		return { once("Birth", 1.0), loop("Stand", 2.0), once("Death", 0.5) };
	}

	constexpr int birth = 0;
	constexpr int stand = 1;
	constexpr int death = 2;
} // namespace

TEST_CASE("vfx playback: the particle switches stay off") {
	CHECK_FALSE(speed_scales_particles);
	CHECK_FALSE(tint_reaches_particles);
}

TEST_CASE("vfx playback: pick_sequence") {
	const std::vector<Sequence> sequences {
		{ "Stand Ready", 1.0, true, 0.f }, { "Stand - 2", 1.0, true, 5.f }, { "STAND", 1.0, true, 0.f },
		{ "Stand -3", 1.0, true, 0.f },    { "Standing", 1.0, true, 0.f },  { "Attack Slam", 1.0, false, 0.f },
	};
	// Fewest other words, then no rarity, then the first
	CHECK(pick_sequence(sequences, "stand") == 2);
	CHECK(pick_sequence(std::span(sequences).subspan(0, 2), "stand") == 1);
	CHECK(pick_sequence(std::span(sequences).subspan(3), "stand") == 0);
	CHECK(pick_sequence(sequences, "attack") == 5);
	CHECK(pick_sequence(sequences, "death") == -1);
	CHECK(pick_sequence({}, "stand") == -1);

	const std::vector<Sequence> rarities {
		{ "Stand 1", 1.0, true, std::numeric_limits<float>::quiet_NaN() }, { "Stand 2", 1.0, true, 0.f }, { "Stand 3", 1.0, true, 0.f }
	};
	CHECK(pick_sequence(rarities, "stand") == 1);

	const std::vector<Sequence> odd { once("", 1.0), once("   ", 1.0), once("Stand-2", 1.0), once("\tbirth\t", 1.0) };
	CHECK(pick_sequence(odd, "stand") == -1);
	CHECK(pick_sequence(odd, "birth") == 3);
	CHECK(pick_sequence(odd, "") == -1);
}

TEST_CASE("vfx playback: names") {
	const std::vector<Sequence> sequences { once("Birth", 1.0), loop("Stand Ready", 1.0), loop("stand ready", 1.0) };
	CHECK(find_sequence(sequences, "STAND READY") == 1);
	CHECK(find_sequence(sequences, "birth") == 0);
	CHECK(find_sequence(sequences, "Stand") == -1);
	CHECK(find_sequence(sequences, "Birth ") == -1);
	CHECK(find_sequence({}, "Birth") == -1);

	Effect effect;
	effect.animation = "stand ready";
	Run found(effect, sequences);
	CHECK(found.plan.initial == 1);
	CHECK_FALSE(found.plan.missing_animation);

	effect.animation = "Morph";
	Run missing(effect, sequences);
	CHECK(missing.plan.initial == 0);
	CHECK(missing.plan.missing_animation);

	CHECK_FALSE(Run(Effect {}, sequences).plan.missing_animation);
	Run empty(effect, {});
	CHECK(empty.plan.initial == -1);
	CHECK(empty.plan.missing_animation);
}

TEST_CASE("vfx playback: automatic sequence order") {
	CHECK(Run({}, { once("Death", 1.0), loop("Stand", 1.0), once("Birth", 1.0) }).plan.initial == 2);
	CHECK(Run({}, { once("Death", 1.0), once("Attack", 1.0), loop("Stand", 1.0) }).plan.initial == 2);
	CHECK(Run({}, { once("Death", 1.0), once("Attack", 1.0), once("Spell", 1.0) }).plan.initial == 1);
	CHECK(Run({}, { once("Death 1", 1.0), once("Death 2", 1.0) }).plan.initial == 0);
}

TEST_CASE("vfx playback: birth, stand and death phases") {
	const Run run(effect_at(2.0), birth_stand_death(), 1.0);
	CHECK(run.plan.start == 2.0);
	CHECK(run.plan.destroy == 3.0);
	CHECK(run.plan.animation_end == 3.5);
	CHECK(run.plan.gone == doctest::Approx(4.6));
	CHECK(run.plan.initial == birth);
	CHECK(run.plan.death == death);
	CHECK(run.plan.follow == stand);
	CHECK_FALSE(run.plan.initial_loops);

	const Pose waiting = run.at(2.0 - epsilon);
	CHECK(waiting.phase == Phase::waiting);
	CHECK(waiting.sequence == birth);
	CHECK(waiting.offset == 0.0);
	CHECK(waiting.play == 0);
	CHECK(waiting.global_ms == 0.0);
	CHECK_FALSE(waiting.emitting);
	CHECK_FALSE(waiting.meshes_visible);

	const Pose started = run.at(2.0);
	CHECK(started.phase == Phase::alive);
	CHECK(started.offset == 0.0);
	CHECK(started.play != waiting.play);
	CHECK(started.emitting);
	CHECK(started.meshes_visible);
	CHECK(run.at(2.0 + epsilon).offset == doctest::Approx(epsilon));

	const Pose last_birth = run.at(3.0 - epsilon);
	CHECK(last_birth.phase == Phase::alive);
	CHECK(last_birth.sequence == birth);
	CHECK(last_birth.play == started.play);

	const Pose dying = run.at(3.0);
	CHECK(dying.phase == Phase::dying);
	CHECK(dying.sequence == death);
	CHECK(dying.offset == 0.0);
	CHECK(dying.play != started.play);
	CHECK(dying.emitting);
	CHECK(dying.meshes_visible);
	CHECK(run.at(3.0 + epsilon).phase == Phase::dying);
	CHECK(run.at(3.5 - epsilon).phase == Phase::dying);
	CHECK(run.at(3.5 - epsilon).offset == doctest::Approx(0.5 - epsilon));

	const Pose lingering = run.at(3.5);
	CHECK(lingering.phase == Phase::lingering);
	CHECK(lingering.sequence == death);
	CHECK(lingering.offset == 0.5);
	CHECK(lingering.play == dying.play);
	CHECK_FALSE(lingering.emitting);
	CHECK_FALSE(lingering.meshes_visible);
	CHECK(run.at(3.5 + epsilon).phase == Phase::lingering);
	CHECK(run.at(run.plan.gone - epsilon).phase == Phase::lingering);

	const Pose gone = run.at(run.plan.gone);
	CHECK(gone.phase == Phase::gone);
	CHECK(gone.play == dying.play);
	CHECK_FALSE(gone.emitting);
	CHECK_FALSE(gone.meshes_visible);
	CHECK(run.at(run.plan.gone + epsilon).phase == Phase::gone);
	CHECK(gone.global_ms == doctest::Approx((run.plan.gone - 2.0) * 1000.0));
}

TEST_CASE("vfx playback: remove_at before, during and after the birth") {
	// A remove_at before the start is moved just after it
	const Run before(removed_at(2.0, 0.5), birth_stand_death());
	CHECK(before.plan.destroy == doctest::Approx(2.01));
	CHECK(before.at(2.005).sequence == birth);
	CHECK(before.at(2.02).sequence == death);

	const Run during(removed_at(2.0, 2.5), birth_stand_death());
	CHECK(during.plan.destroy == 2.5);
	CHECK(during.plan.animation_end == 3.0);
	CHECK(during.at(2.5 - epsilon).sequence == birth);
	CHECK(during.at(2.5).sequence == death);
	CHECK(during.at(2.75).offset == doctest::Approx(0.25));
	CHECK(during.at(3.0).phase == Phase::gone);

	const Run after(removed_at(2.0, 8.0), birth_stand_death());
	CHECK(after.plan.destroy == 8.0);
	CHECK(after.plan.animation_end == 8.5);
	const Pose first = after.at(3.0);
	CHECK(first.phase == Phase::alive);
	CHECK(first.sequence == stand);
	CHECK(first.offset == 0.0);
	CHECK(first.play != after.at(3.0 - epsilon).play);
	CHECK(after.at(4.5).play == first.play);
	CHECK(after.at(4.5).offset == doctest::Approx(1.5));
	const Pose second = after.at(5.0);
	CHECK(second.play != first.play);
	CHECK(second.offset == 0.0);
	CHECK(second.sequence == stand);
	CHECK(after.at(5.0 - epsilon).play == first.play);
	CHECK(after.at(7.5).play != second.play);
	CHECK(after.at(8.0).sequence == death);

	// The same remove_at is ignored when the effect ends after its animation
	Effect ignored = removed_at(2.0, 8.0);
	ignored.end = EndMode::after_animation;
	CHECK(Run(ignored, birth_stand_death()).plan.destroy == 3.0);
}

TEST_CASE("vfx playback: birth and death only holds and stops emitting") {
	const Run run(removed_at(0.0, 3.0), { once("Birth", 1.0), once("Death", 0.5) }, 1.0);
	CHECK(run.plan.follow == -1);
	const Pose playing = run.at(0.5);
	CHECK(playing.emitting);
	const Pose held = run.at(1.0);
	CHECK(held.phase == Phase::alive);
	CHECK(held.sequence == 0);
	CHECK(held.offset == 1.0);
	CHECK(held.play == playing.play);
	CHECK_FALSE(held.emitting);
	CHECK(held.meshes_visible);
	CHECK(run.at(2.5).play == playing.play);
	CHECK(run.at(2.5).global_ms == doctest::Approx(2500.0));
	const Pose dying = run.at(3.0);
	CHECK(dying.sequence == 1);
	CHECK(dying.emitting);
	CHECK(dying.play != held.play);
}

TEST_CASE("vfx playback: looping birth") {
	const std::vector<Sequence> sequences { loop("Birth", 1.0), loop("Stand", 2.0) };
	const Run run(removed_at(0.0, 3.5), sequences);
	CHECK(run.plan.initial_loops);
	CHECK(run.plan.follow == -1);
	CHECK(run.at(2.25).sequence == 0);
	CHECK(run.at(2.25).offset == doctest::Approx(0.25));
	CHECK(run.at(2.25).play != run.at(1.25).play);
	CHECK(run.plan.animation_end == 4.0);

	// Naming the automatic sequence is the same as leaving it automatic
	Effect named = removed_at(0.0, 3.5);
	named.animation = "birth";
	CHECK(Run(named, sequences).plan.initial_loops);

	// After the animation is one pass even for a looping birth
	const Run single(effect_at(0.0), sequences);
	CHECK(single.plan.destroy == 1.0);
	CHECK(single.plan.animation_end == 1.0);
	const Pose end = single.at(1.0);
	CHECK(end.phase == Phase::gone);
	CHECK(end.offset == 1.0);
	CHECK(end.play == single.at(0.5).play);
}

TEST_CASE("vfx playback: stand only loops and finishes its pass") {
	const std::vector<Sequence> sequences { once("Stand", 2.0) };
	const Run run(removed_at(1.0, 4.0), sequences, 0.5);
	CHECK(run.plan.initial_loops);
	CHECK(run.plan.death == -1);
	CHECK(run.plan.destroy == 4.0);
	CHECK(run.plan.animation_end == 5.0);
	CHECK(run.plan.gone == doctest::Approx(5.6));

	const Pose dying = run.at(4.5);
	CHECK(dying.phase == Phase::dying);
	CHECK(dying.offset == doctest::Approx(1.5));
	CHECK(dying.emitting);
	CHECK(dying.meshes_visible);
	CHECK(dying.play == run.at(3.5).play);

	const Pose lingering = run.at(5.0);
	CHECK(lingering.phase == Phase::lingering);
	CHECK(lingering.offset == 2.0);
	CHECK(lingering.play == dying.play);
	CHECK_FALSE(lingering.emitting);
}

TEST_CASE("vfx playback: destroy on and around a pass boundary") {
	const std::vector<Sequence> sequences { loop("Stand", 2.0) };

	const Run exact(removed_at(1.0, 5.0), sequences);
	CHECK(exact.plan.animation_end == 5.0);
	CHECK(exact.at(5.0 - epsilon).phase == Phase::alive);
	CHECK(exact.at(5.0).phase == Phase::gone);
	CHECK(exact.at(5.0).offset == 2.0);
	CHECK(exact.at(5.0).play == exact.at(5.0 - epsilon).play);

	const Run early(removed_at(1.0, 5.0 - epsilon), sequences);
	CHECK(early.plan.animation_end == 5.0);
	CHECK(early.at(5.0 - epsilon / 2).phase == Phase::dying);

	const Run late(removed_at(1.0, 5.0 + epsilon), sequences);
	CHECK(late.plan.animation_end == 7.0);
	CHECK(late.at(6.0).phase == Phase::dying);
	CHECK(late.at(6.0).play != late.at(4.0).play);

	// Rounding noise next to a boundary stays on it, at any speed
	for (const float speed : { 0.05f, 1.f, 3.f, 10.f }) {
		for (const double noise : { -5e-10, 0.0, 5e-10 }) {
			Effect effect = removed_at(0.3, 0.0);
			effect.speed = speed;
			const double boundary = 0.3 + 3.0 * (2.0 / speed);
			effect.remove_at = boundary + noise;
			const Run run(effect, sequences);
			CHECK(run.plan.animation_end == doctest::Approx(boundary));
			CHECK(run.plan.animation_end >= run.plan.destroy);
			const Pose end = run.at(run.plan.animation_end);
			CHECK(end.offset == doctest::Approx(2.0));
			CHECK(end.play == run.at(boundary - 0.01).play);
		}
	}
}

TEST_CASE("vfx playback: no death finishes the follow-up stand pass") {
	const std::vector<Sequence> sequences { once("Birth", 1.0), loop("Stand", 2.0) };

	const Run mid(removed_at(0.0, 4.0), sequences);
	CHECK(mid.plan.animation_end == 5.0);
	CHECK(mid.at(4.5).sequence == 1);
	CHECK(mid.at(4.5).offset == doctest::Approx(1.5));
	CHECK(mid.at(5.0).offset == 2.0);
	CHECK(mid.at(5.0).play == mid.at(4.5).play);

	CHECK(Run(removed_at(0.0, 3.0), sequences).plan.animation_end == 3.0);
	CHECK(Run(removed_at(0.0, 0.5), sequences).plan.animation_end == 1.0);

	const Run at_birth_end(removed_at(0.0, 1.0), sequences);
	CHECK(at_birth_end.plan.animation_end == 1.0);
	CHECK(at_birth_end.at(1.0).sequence == 0);
	CHECK(at_birth_end.at(1.0).offset == 1.0);

	// During the birth the pass that finishes is the birth, not the stand
	const Run during(removed_at(0.0, 0.5), sequences);
	CHECK(during.at(0.75).phase == Phase::dying);
	CHECK(during.at(0.75).sequence == 0);
	CHECK(during.at(1.0).sequence == 0);
}

TEST_CASE("vfx playback: holding without death ends at destroy") {
	const Run run(removed_at(0.0, 3.0), { once("Birth", 1.0) }, 2.0);
	CHECK(run.plan.animation_end == 3.0);
	CHECK(run.plan.gone == doctest::Approx(5.1));
	CHECK_FALSE(run.at(2.0).emitting);
	const Pose lingering = run.at(3.0);
	CHECK(lingering.phase == Phase::lingering);
	CHECK(lingering.offset == 1.0);
	CHECK(lingering.play == run.at(0.5).play);
}

TEST_CASE("vfx playback: death only") {
	const Run held(removed_at(0.0, 3.0), { once("Death", 1.0) }, 1.0);
	CHECK(held.plan.initial == 0);
	CHECK(held.plan.death == -1);
	CHECK(held.plan.follow == -1);
	CHECK(held.plan.animation_end == 3.0);
	CHECK(held.at(0.5).emitting);
	CHECK_FALSE(held.at(2.0).emitting);
	CHECK(held.at(2.0).offset == 1.0);
	CHECK(held.at(3.0).phase == Phase::lingering);

	// Destroyed during it: the one pass goes on, no second death
	const Run cut(removed_at(0.0, 0.25), { once("Death", 1.0) });
	CHECK(cut.plan.animation_end == 1.0);
	CHECK(cut.at(0.5).phase == Phase::dying);
	CHECK(cut.at(0.5).offset == doctest::Approx(0.5));
	CHECK(cut.at(0.5).play == cut.at(0.1).play);
	CHECK(cut.at(0.5).emitting);

	// Flagged looping it loops, and stops where destroy finds it
	const Run looping(removed_at(0.0, 2.5), { loop("Death", 1.0) });
	CHECK(looping.plan.initial_loops);
	CHECK(looping.at(1.5).offset == doctest::Approx(0.5));
	CHECK(looping.plan.animation_end == 2.5);
	CHECK(looping.at(2.5).offset == doctest::Approx(0.5));
	CHECK(looping.at(2.5).play == looping.at(2.25).play);
}

TEST_CASE("vfx playback: a model with neither birth nor stand follows its flag") {
	const Run looping(removed_at(0.0, 3.5), { loop("Spell", 1.0) });
	CHECK(looping.plan.initial_loops);
	CHECK(looping.at(2.5).offset == doctest::Approx(0.5));
	CHECK(looping.plan.animation_end == 4.0);

	const Run held(removed_at(0.0, 3.5), { once("Spell", 1.0) });
	CHECK_FALSE(held.plan.initial_loops);
	CHECK(held.at(2.5).offset == 1.0);
	CHECK_FALSE(held.at(2.5).emitting);
}

TEST_CASE("vfx playback: chosen death plays once and holds") {
	Effect effect = removed_at(0.0, 3.0);
	effect.animation = "Death";
	const Run run(effect, birth_stand_death());
	CHECK(run.plan.initial == death);
	CHECK(run.plan.death == -1);
	CHECK(run.plan.follow == -1);
	CHECK(run.at(2.0).sequence == death);
	CHECK(run.at(2.0).offset == 0.5);
	CHECK(run.at(3.0).play == run.at(0.25).play);
	CHECK(run.plan.animation_end == 3.0);

	effect.end = EndMode::after_animation;
	const Run single(effect, birth_stand_death());
	CHECK(single.plan.destroy == 0.5);
	CHECK(single.plan.animation_end == 0.5);

	for (const char* name : { "Decay Flesh", "Dissipate" }) {
		Effect other = removed_at(0.0, 3.0);
		other.animation = name;
		const Run decay(other, { loop("Stand", 1.0), loop(name, 1.0) });
		CHECK(decay.plan.initial == 1);
		CHECK_FALSE(decay.plan.initial_loops);
		CHECK(decay.plan.follow == -1);
	}
}

TEST_CASE("vfx playback: chosen attack plays once and returns to stand") {
	// The model's loop flag does not make a chosen attack repeat
	std::vector<Sequence> sequences = birth_stand_death();
	sequences.push_back(loop("Attack", 1.5));
	Effect effect = removed_at(0.0, 3.0);
	effect.animation = "attack";
	const Run run(effect, sequences);
	CHECK(run.plan.initial == 3);
	CHECK_FALSE(run.plan.initial_loops);
	CHECK(run.plan.follow == stand);
	CHECK(run.at(1.0).sequence == 3);
	CHECK(run.at(1.5).sequence == stand);
	CHECK(run.at(1.5).offset == 0.0);
	CHECK(run.at(1.5).emitting);
	CHECK(run.at(1.5).play != run.at(1.0).play);
	CHECK(run.at(3.0).sequence == death);

	effect.end = EndMode::after_animation;
	const Run single(effect, sequences);
	CHECK(single.plan.destroy == 1.5);
	CHECK(single.at(1.5).sequence == death);

	// A chosen stand or walk loops whatever its flag says
	Effect walk = removed_at(0.0, 3.0);
	walk.animation = "Walk";
	CHECK(Run(walk, { once("Birth", 1.0), once("Walk", 1.0) }).plan.initial_loops);
}

TEST_CASE("vfx playback: on the 60 Hz grid destroy starts nothing extra") {
	for (const double delay : { 0.0, 0.1, 0.7, 123.45 }) {
		const Run run(effect_at(delay), birth_stand_death());
		std::set<std::uint64_t> plays;
		for (int step = 0; step <= 120; step++) {
			const Pose p = run.at(delay + step * (1.0 / 60.0));
			CHECK(p.sequence != stand);
			plays.insert(p.play);
		}
		CHECK(plays.size() == 2);
		CHECK(run.at(delay + 60 * (1.0 / 60.0)).sequence == death);
	}
}

TEST_CASE("vfx playback: speed stretches times and the global clock") {
	for (const float speed : { 2.f, 0.05f }) {
		Effect effect = effect_at(1.0);
		effect.speed = speed;
		const Run run(effect, birth_stand_death(), 1.0);
		const double s = speed;
		CHECK(run.plan.destroy == doctest::Approx(1.0 + 1.0 / s));
		CHECK(run.plan.animation_end == doctest::Approx(1.0 + 1.5 / s));
		// Particles drain in real time
		CHECK(run.plan.gone == doctest::Approx(run.plan.animation_end + 1.1));
		const Pose half = run.at(1.0 + 0.5 / s);
		CHECK(half.offset == doctest::Approx(0.5));
		CHECK(half.global_ms == doctest::Approx(500.0));
		CHECK(run.at(1.0 + 1.25 / s).offset == doctest::Approx(0.25));

		Effect looped = removed_at(1.0, 600.0);
		looped.speed = speed;
		const Run stands(looped, { loop("Stand", 2.0) });
		CHECK(stands.at(1.0 + 5.0 / s).offset == doctest::Approx(1.0));
		CHECK(stands.at(1.0 + 5.0 / s).global_ms == doctest::Approx(5000.0));
	}
}

TEST_CASE("vfx playback: particle drain") {
	const auto drain = [](const double life) {
		const Run run(effect_at(0.0), { once("Birth", 1.0) }, life);
		return run.plan.gone - run.plan.animation_end;
	};
	CHECK(drain(1.0) == doctest::Approx(1.1));
	CHECK(drain(4.9) == doctest::Approx(5.0));
	CHECK(drain(100.0) == 5.0);
	CHECK(drain(std::numeric_limits<double>::max()) == 5.0);
	CHECK(drain(0.0) == 0.0);
	CHECK(drain(-2.0) == 0.0);
	CHECK(drain(nan_d) == 0.0);
	CHECK(drain(inf_d) == 0.0);
}

TEST_CASE("vfx playback: no sequences") {
	const Run after(effect_at(2.0), {}, 1.0);
	CHECK(after.plan.initial == -1);
	CHECK(after.plan.death == -1);
	CHECK(after.plan.destroy == 2.0);
	CHECK(after.plan.animation_end == 2.0);
	CHECK(after.plan.gone == doctest::Approx(3.1));
	CHECK(after.at(1.0).phase == Phase::waiting);
	CHECK(after.at(2.0).phase == Phase::lingering);
	CHECK(after.at(4.0).phase == Phase::gone);

	const Run timed_run(removed_at(2.0, 5.0), {});
	const Pose alive = timed_run.at(3.0);
	CHECK(alive.phase == Phase::alive);
	CHECK(alive.sequence == -1);
	CHECK(alive.offset == 0.0);
	CHECK_FALSE(alive.emitting);
	CHECK(alive.meshes_visible);
	CHECK(timed_run.at(5.0).phase == Phase::gone);
}

TEST_CASE("vfx playback: zero length sequences") {
	const Run once_run(removed_at(0.0, 3.0), { once("Birth", 0.0) });
	CHECK(once_run.at(1.0).offset == 0.0);
	CHECK_FALSE(once_run.at(1.0).emitting);
	CHECK(once_run.plan.animation_end == 3.0);

	const Run looped(removed_at(0.0, 3.0), { loop("Stand", 0.0) });
	CHECK(looped.at(1.0).offset == 0.0);
	CHECK(looped.at(1.0).emitting);
	CHECK(looped.at(1.0).play == looped.at(2.0).play);
	CHECK(looped.plan.animation_end == 3.0);

	const Run all(effect_at(1.0), { once("Birth", 0.0), loop("Stand", 0.0), once("Death", 0.0) });
	CHECK(all.plan.destroy == 1.0);
	CHECK(all.plan.animation_end == 1.0);
	CHECK(all.plan.gone == 1.0);
	CHECK(all.at(1.0).phase == Phase::gone);
	CHECK(all.at(1.0).sequence == 2);

	const Run into_stand(removed_at(0.0, 3.0), { once("Birth", 0.0), loop("Stand", 2.0) });
	CHECK(into_stand.at(0.0).sequence == 1);
	CHECK(into_stand.plan.animation_end == 4.0);
}

TEST_CASE("vfx playback: hostile lengths, effects and times stay finite") {
	const std::vector<double> lengths { nan_d, inf_d, -inf_d, -1.0, 0.0, 1e-300, 1e-6, 0.001, 1e12, std::numeric_limits<double>::max() };
	const std::vector<double> times { nan_d, inf_d, -inf_d, -1e300, -1.0, 0.0, 0.5, 1.0, 599.99, 600.0, 1e6, 1e300 };
	for (const double length : lengths) {
		for (const bool looping : { false, true }) {
			for (const float speed : { std::numeric_limits<float>::quiet_NaN(), 0.f, -3.f, 0.05f, 1e30f }) {
				Effect effect = removed_at(nan_d, inf_d);
				effect.speed = speed;
				const Run run(effect, { { "Birth", length, looping, 0.f }, { "Stand", length, looping, 0.f } }, nan_d);
				CHECK(std::isfinite(run.plan.start));
				CHECK(std::isfinite(run.plan.destroy));
				CHECK(std::isfinite(run.plan.animation_end));
				CHECK(std::isfinite(run.plan.gone));
				CHECK(run.plan.destroy >= run.plan.start);
				CHECK(run.plan.animation_end >= run.plan.destroy);
				CHECK(run.plan.gone >= run.plan.animation_end);
				for (const double time : times) {
					const Pose p = run.at(time);
					CHECK(std::isfinite(p.offset));
					CHECK(p.offset >= 0.0);
					CHECK(std::isfinite(p.global_ms));
					CHECK(p.global_ms >= 0.0);
					CHECK(p.sequence >= 0);
					CHECK(p.sequence < 2);
				}
			}
		}
	}

	const Run run(effect_at(0.0), birth_stand_death());
	CHECK(run.at(nan_d).phase == Phase::waiting);
	CHECK(run.at(-inf_d).phase == Phase::waiting);
	CHECK(run.at(inf_d).phase == Phase::gone);

	// A timing used with a model that has fewer sequences reads no memory it should not
	const Pose stale = pose(run.effect, ModelTiming {}, run.plan, 0.5);
	CHECK(stale.offset == 0.0);
}

TEST_CASE("vfx playback: duration") {
	Composition composition;
	const ModelTiming model { birth_stand_death(), 1.0 };
	const auto known = [&model](const Effect&) { return &model; };
	const auto unknown = [](const Effect&) -> const ModelTiming* { return nullptr; };
	CHECK(duration(composition, known) == 0.0);

	composition.add(effect_at(1.0));
	const std::uint32_t late = composition.add(effect_at(10.0));
	CHECK(duration(composition, known) == doctest::Approx(12.6));

	Effect hidden = *composition.find(late);
	hidden.hidden = true;
	composition.replace(hidden);
	CHECK(duration(composition, known) == doctest::Approx(3.6));

	// Without a timing: remove_at if the effect has one, else its delay
	CHECK(duration(composition, unknown) == 1.0);
	CHECK(duration(composition, {}) == 1.0);
	composition.add(removed_at(2.0, 7.0));
	CHECK(duration(composition, unknown) == 7.0);
	CHECK(duration(composition, known) == doctest::Approx(8.6));

	Composition all_hidden;
	all_hidden.add(hidden);
	CHECK(duration(all_hidden, known) == 0.0);
}
