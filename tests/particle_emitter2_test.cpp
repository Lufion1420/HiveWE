#define DOCTEST_CONFIG_USE_STD_HEADERS
#include <doctest/doctest.h>

import std;
import MDX;
import ParticleEmitter2Simulation;
import SkeletalModelInstance;
import <glm/glm.hpp>;

// ParticleEmitter2: squirt bursts on KP2E key changes, the emitter area's axes and the line emitter's plane.

namespace {
	using Keys = std::vector<std::pair<int, float>>;

	void set_track(
		mdx::MDX& model,
		mdx::TrackHeader<float>& header,
		const Keys& keys,
		const mdx::InterpolationType type = mdx::InterpolationType::none
	) {
		header.id = model.unique_tracks++;
		header.interpolation_type = type;
		header.tracks.clear();
		for (const auto& [frame, value] : keys) {
			header.tracks.push_back({ frame, value, 0.f, 0.f });
		}
	}

	/// One still emitter at the origin without nodes above it. One sequence.
	std::shared_ptr<mdx::MDX> make_model(const bool squirt, const float life, const Keys& emission, const int sequence_end = 1500) {
		auto model = std::make_shared<mdx::MDX>();
		model->sequences.push_back({ "Stand", 0, static_cast<std::uint32_t>(sequence_end), 0.f, 0, 0.f, 0, {} });
		auto& e = model->emitters2.emplace_back();
		e.node.name = "emitter";
		e.node.id = 0;
		e.node.parent_id = -1;
		e.node.flags = mdx::Node::emitter;
		e.speed = 0.f;
		e.variation = 0.f;
		e.latitude = 0.f;
		e.gravity = 0.f;
		e.life_span = life;
		// The static rate a squirt emitter with a track must never use.
		e.emission_rate = 0.f;
		e.length = 0.f;
		e.width = 0.f;
		e.rows = 1;
		e.columns = 1;
		e.time_middle = 0.5f;
		e.segment_scaling = glm::vec3(1.f);
		e.squirt = squirt ? 1u : 0u;
		if (!emission.empty()) {
			set_track(*model, e.KP2E, emission);
		}
		model->pivots = { glm::vec3(0.f) };
		return model;
	}

	/// Steps the sequence at 10 ms from frame `from` to `to`, both included.
	void play(SkeletalModelInstance& skeleton, const int from, const int to, const bool wrapped = false) {
		for (int frame = from; frame <= to; frame += 10) {
			skeleton.current_frame = frame;
			skeleton.update(frame == 0 ? 0.0 : 0.01, false, wrapped && frame == from);
		}
	}

	const EmitterPool& pool_of(const SkeletalModelInstance& skeleton) {
		return skeleton.particles.pools.front();
	}
}

TEST_CASE("pe2: a squirt emitter bursts the key value once per key change") {
	// FrostNovaTarget's track: one burst of 50 per loop. The life keeps every particle of three loops alive.
	SkeletalModelInstance skeleton(make_model(true, 10.f, { { 0, 0.f }, { 33, 50.f }, { 167, 0.f } }));
	for (int loop = 0; loop < 3; ++loop) {
		CAPTURE(loop);
		play(skeleton, 0, 1500, loop > 0);
		CHECK(pool_of(skeleton).alive_count == static_cast<std::size_t>(50 * (loop + 1)));
	}
}

TEST_CASE("pe2: a first key at the sequence start bursts on the first update") {
	SkeletalModelInstance skeleton(make_model(true, 1.f, { { 0, 30.f }, { 500, 0.f } }));
	skeleton.update(0.0);
	CHECK(pool_of(skeleton).alive_count == 30);
	skeleton.update(0.01);
	CHECK(pool_of(skeleton).alive_count == 30);
}

TEST_CASE("pe2: a short life does not cut a squirt burst") {
	SkeletalModelInstance skeleton(make_model(true, 0.2f, { { 0, 100.f }, { 500, 0.f } }));
	skeleton.update(0.0);
	CHECK(pool_of(skeleton).alive_count == 100);
}

TEST_CASE("pe2: a squirt emitter never emits continuously") {
	constexpr float infinity = std::numeric_limits<float>::infinity();
	for (const Keys& keys :
		 { Keys {}, Keys { { 0, 0.f } }, Keys { { 0, -4.f } }, Keys { { 0, infinity } },
		   Keys { { 0, std::numeric_limits<float>::quiet_NaN() } }, Keys { { 0, 40.f }, { 500, 40.f } } }) {
		CAPTURE(keys.size());
		const auto model = make_model(true, 2.f, keys);
		model->emitters2.front().emission_rate = 40.f;
		SkeletalModelInstance skeleton(model);
		play(skeleton, 0, 1500);
		CHECK(pool_of(skeleton).alive_count == 0);
	}
}

TEST_CASE("pe2: a lone squirt key bursts once, at its time, not again on later loops") {
	// As NCOW_SFX_SlashAreaYellow in the World Editor: one flash, none on later loops.
	for (const int key : { 0, 500 }) {
		CAPTURE(key);
		SkeletalModelInstance skeleton(make_model(true, 10.f, { { key, 13.f } }));
		if (key > 0) {
			play(skeleton, 0, key - 10);
			CHECK(pool_of(skeleton).alive_count == 0);
		}
		play(skeleton, key, 1500);
		CHECK(pool_of(skeleton).alive_count == 13);
		for (int loop = 1; loop < 4; ++loop) {
			CAPTURE(loop);
			play(skeleton, 0, 1500, true);
			CHECK(pool_of(skeleton).alive_count == 13);
		}
		// Selecting the sequence anew fires it again.
		skeleton.set_sequence(0);
		play(skeleton, 0, 1500);
		CHECK(pool_of(skeleton).alive_count == 26);
	}
}

TEST_CASE("pe2: non-squirt emission counts are unchanged") {
	SkeletalModelInstance skeleton(make_model(false, 10.f, { { 0, 20.f }, { 1500, 20.f } }));
	skeleton.update(0.0);
	CHECK(pool_of(skeleton).alive_count == 0);
	skeleton.update(0.1);
	CHECK(pool_of(skeleton).alive_count == 2);
	skeleton.update(0.5);
	CHECK(pool_of(skeleton).alive_count == 12);
}

TEST_CASE("pe2: the emitter length spans local X and the width local Y") {
	for (const bool length_set : { true, false }) {
		CAPTURE(length_set);
		const auto model = make_model(false, 10.f, { { 0, 200.f }, { 1500, 200.f } });
		auto& e = model->emitters2.front();
		(length_set ? e.length : e.width) = 100.f;
		SkeletalModelInstance skeleton(model);
		skeleton.update(0.5);
		const EmitterPool& pool = pool_of(skeleton);
		REQUIRE(pool.alive_count == 100);
		glm::vec3 low(0.f);
		glm::vec3 high(0.f);
		for (std::size_t i = 0; i < pool.alive_count; ++i) {
			low = glm::min(low, pool.positions[i]);
			high = glm::max(high, pool.positions[i]);
		}
		const int along = length_set ? 0 : 1;
		const int across = 1 - along;
		CHECK(low[along] < -40.f);
		CHECK(high[along] > 40.f);
		CHECK(low[along] >= -50.f);
		CHECK(high[along] <= 50.f);
		CHECK(low[across] == 0.f);
		CHECK(high[across] == 0.f);
	}
}

TEST_CASE("pe2: a line emitter fans out in the local YZ plane") {
	const auto model = make_model(false, 10.f, { { 0, 200.f }, { 1500, 200.f } });
	auto& e = model->emitters2.front();
	e.node.flags |= mdx::Node::line_emitter;
	e.speed = 100.f;
	e.latitude = 60.f;
	SkeletalModelInstance skeleton(model);
	skeleton.update(0.5);
	const EmitterPool& pool = pool_of(skeleton);
	REQUIRE(pool.alive_count == 100);
	float low = 0.f;
	float high = 0.f;
	for (std::size_t i = 0; i < pool.alive_count; ++i) {
		const glm::vec3 velocity = pool.velocities[i];
		CHECK(velocity.x == 0.f);
		CHECK(velocity.z > 0.f);
		CHECK(glm::length(velocity) == doctest::Approx(100.f));
		low = std::min(low, velocity.y);
		high = std::max(high, velocity.y);
	}
	CHECK(low < -50.f);
	CHECK(high > 50.f);
}

TEST_CASE("pe2: the bounds follow the emitter axes") {
	const auto model = make_model(false, 1.f, {});
	model->emitters2.front().length = 400.f;
	model->extent.bounds_radius = 1.f;
	model->extent.minimum = glm::vec3(-1.f);
	model->extent.maximum = glm::vec3(1.f);
	model->calculate_extents();
	CHECK(model->extent.maximum.x >= 200.f);
	CHECK(model->extent.maximum.y < 10.f);
}

TEST_CASE("pe2: the squirt key comes from the track and the frame alone") {
	mdx::TrackHeader<float> track;
	const auto key = [&](const int frame, const int start = 1000, const int end = 2000) {
		return ParticleEmitter2Simulation::squirt_key(track, frame, start, end);
	};
	CHECK(key(1000).index == -1);

	// A lone key in the window: nothing before it, itself from its frame on. All values equal: nothing.
	track.tracks = { { 0, 5.f, 0.f, 0.f }, { 1500, 9.f, 0.f, 0.f }, { 3000, 7.f, 0.f, 0.f } };
	CHECK(key(1499).index == -1);
	CHECK(key(1499).once);
	CHECK(key(1500).index == 1);
	CHECK(key(2000).value == 9.f);
	track.tracks = { { 1000, 4.f, 0.f, 0.f }, { 1500, 4.f, 0.f, 0.f } };
	CHECK(key(1500).index == -1);

	// Keys outside the window do not count; before the first key inside it, the last one inside it.
	track.tracks = { { 0, 5.f, 0.f, 0.f }, { 1200, 10.f, 0.f, 0.f }, { 1600, 20.f, 0.f, 0.f }, { 3000, 7.f, 0.f, 0.f } };
	for (const auto& [frame, index, value] :
		 { std::tuple { 1000, 2, 20.f }, std::tuple { 1199, 2, 20.f }, std::tuple { 1200, 1, 10.f }, std::tuple { 1599, 1, 10.f },
		   std::tuple { 1600, 2, 20.f }, std::tuple { 2000, 2, 20.f } }) {
		CAPTURE(frame);
		CHECK(key(frame).index == index);
		CHECK(key(frame).value == value);
	}

	// An interpolated track gives the value at the frame, as WarMash does.
	track.interpolation_type = mdx::InterpolationType::linear;
	CHECK(key(1400).index == 1);
	CHECK(key(1400).value == doctest::Approx(15.f));
}

TEST_CASE("pe2: a squirt burst is rounded up and the remainder carried") {
	SkeletalModelInstance skeleton(make_model(true, 10.f, { { 0, 2.5f }, { 500, 0.f }, { 1000, 2.5f } }));
	play(skeleton, 0, 990);
	CHECK(pool_of(skeleton).alive_count == 3);
	CHECK(pool_of(skeleton).emission_accumulator == -0.5f);
	play(skeleton, 1000, 1500);
	CHECK(pool_of(skeleton).alive_count == 5);
	CHECK(pool_of(skeleton).emission_accumulator == 0.f);
}

TEST_CASE("pe2: visibility, emission off and a sequence change") {
	const auto model = make_model(true, 10.f, { { 0, 0.f }, { 500, 10.f }, { 1000, 0.f } });
	set_track(*model, model->emitters2.front().KP2V, { { 0, 0.f }, { 700, 0.25f } });
	SkeletalModelInstance skeleton(model);

	// Invisible: the key is kept for later; visibility does not scale the burst.
	play(skeleton, 0, 690);
	CHECK(pool_of(skeleton).alive_count == 0);
	play(skeleton, 700, 990);
	CHECK(pool_of(skeleton).alive_count == 10);

	// Choosing the sequence again forgets the key.
	skeleton.set_sequence(0);
	CHECK(pool_of(skeleton).last_key == -1);
	skeleton.current_frame = 710;
	skeleton.update(0.01, false);
	CHECK(pool_of(skeleton).alive_count == 20);

	// Off: the key passed is used up and nothing is stored.
	skeleton.set_sequence(0);
	skeleton.particle_emission = false;
	skeleton.current_frame = 710;
	skeleton.update(0.01, false);
	CHECK(pool_of(skeleton).last_key == 1);
	CHECK(pool_of(skeleton).emission_accumulator == 0.f);
	skeleton.particle_emission = true;
	skeleton.update(0.01, false);
	CHECK(pool_of(skeleton).alive_count == 20);

	skeleton.reset_particles();
	CHECK(pool_of(skeleton).last_key == -1);
}

TEST_CASE("pe2: a squirt track on a global sequence follows its own window") {
	const auto model = make_model(true, 10.f, { { 0, 0.f }, { 100, 7.f }, { 200, 0.f } });
	model->global_sequences.push_back(400);
	model->emitters2.front().KP2E.global_sequence_ID = 0;
	SkeletalModelInstance skeleton(model);
	for (int time = 0; time < 1200; time += 10) {
		skeleton.global_time_ms = time;
		skeleton.update(0.01, false);
	}
	CHECK(pool_of(skeleton).alive_count == 21);
}

TEST_CASE("pe2: a paused view does not burst a global-sequence squirt emitter again") {
	const auto model = make_model(true, 10.f, { { 0, 0.f }, { 100, 7.f }, { 200, 0.f }, { 300, 5.f } });
	model->global_sequences.push_back(400);
	model->emitters2.front().KP2E.global_sequence_ID = 0;
	SkeletalModelInstance skeleton(model);
	skeleton.global_time_ms = 100;
	skeleton.update(0.0);
	CHECK(pool_of(skeleton).alive_count == 7);
	// The wall clock runs on while paused.
	for (int time = 110; time < 1200; time += 10) {
		skeleton.global_time_ms = time;
		skeleton.update(0.0, false);
	}
	CHECK(pool_of(skeleton).alive_count == 7);
	skeleton.global_time_ms = 1500;
	skeleton.update(0.01, false);
	CHECK(pool_of(skeleton).alive_count == 12);
}

// Pins the rule of mdx::squirt_window.
TEST_CASE("pe2: which squirt windows fire, and how often") {
	using enum mdx::SquirtWindow;
	mdx::TrackHeader<float> track;
	CHECK(mdx::squirt_window(track, 0, 1000) == silent);
	track.tracks = { { 0, 200.f, 0.f, 0.f } };
	CHECK(mdx::squirt_window(track, 0, 1000) == once);
	CHECK(mdx::squirt_window(track, 0, 0) == once);
	CHECK(mdx::squirt_window(track, 1, 1000) == silent);
	track.tracks.front().value = 0.f;
	CHECK(mdx::squirt_window(track, 0, 1000) == silent);
	track.tracks = { { 0, 200.f, 0.f, 0.f }, { 500, 200.f, 0.f, 0.f } };
	CHECK(mdx::squirt_window(track, 0, 1000) == silent);
	CHECK(mdx::squirt_window(track, 0, 499) == once);
	track.tracks.back().value = 0.f;
	CHECK(mdx::squirt_window(track, 0, 1000) == every_change);

	// A lone key needs one burst, not one per loop within the life span: only the continuous formula is left here.
	const auto model = make_model(true, 10.f, { { 0, 200.f } }, 0);
	CHECK(ParticleEmitter2Simulation::capacity(model->emitters2.front(), *model) == 2300);
	CHECK_FALSE(model->render_problem().has_value());
	// With a life too short for the continuous formula the burst still fits whole.
	const auto brief = make_model(true, 0.1f, { { 500, 100.f } });
	CHECK(ParticleEmitter2Simulation::capacity(brief->emitters2.front(), *brief) == 100);
}

TEST_CASE("pe2: unsorted squirt keys of a damaged model are read inside the track") {
	// A lone key in the window with an earlier frame after it, then two keys in the window around one outside it.
	for (const auto& [keys, slots] :
		 { std::pair { Keys { { 500, 100.f }, { 100, 5.f } }, 100 }, std::pair { Keys { { 500, 100.f }, { 100, 5.f }, { 600, 40.f } }, 180 } }) {
		CAPTURE(keys.size());
		const auto model = make_model(true, 0.1f, keys, 1000);
		model->sequences.front().start_frame = 200;
		CHECK(ParticleEmitter2Simulation::capacity(model->emitters2.front(), *model) == slots);
		SkeletalModelInstance skeleton(model);
		for (int frame = 200; frame <= 1000; frame += 10) {
			skeleton.current_frame = frame;
			skeleton.update(0.01, false);
		}
		CHECK(pool_of(skeleton).alive_count <= static_cast<std::size_t>(slots));
	}
}

TEST_CASE("pe2: a lone key on a global sequence fires once, also in a paused view") {
	for (const double delta : { 0.0, 0.01 }) {
		CAPTURE(delta);
		const auto model = make_model(true, 10.f, { { 100, 7.f } });
		model->global_sequences.push_back(400);
		model->emitters2.front().KP2E.global_sequence_ID = 0;
		SkeletalModelInstance skeleton(model);
		for (int time = 0; time < 1600; time += 10) {
			skeleton.global_time_ms = time;
			skeleton.update(delta, false);
			CHECK(pool_of(skeleton).alive_count == (time < 100 ? 0 : 7));
		}
	}
}

TEST_CASE("pe2: the squirt pool holds the burst of the last key on the first update") {
	const auto model = make_model(true, 1.4f, { { 500, 30.f }, { 1000, 20.f } });
	CHECK(ParticleEmitter2Simulation::capacity(model->emitters2.front(), *model) == 70);
	SkeletalModelInstance skeleton(model);
	play(skeleton, 0, 1000);
	CHECK(pool_of(skeleton).alive_count == 70);
}

TEST_CASE("pe2: a global-sequence track whose first key is past its end holds that key") {
	for (const std::uint32_t length : { 0u, 100u }) {
		CAPTURE(length);
		const auto model = make_model(false, 1.f, {});
		model->global_sequences.push_back(length);
		auto& translation = model->emitters2.front().node.KGTR;
		translation.id = model->unique_tracks++;
		translation.global_sequence_ID = 0;
		translation.interpolation_type = mdx::InterpolationType::linear;
		translation.tracks = { { 333, glm::vec3(0.f, 5.f, 0.f), {}, {} }, { 900, glm::vec3(9.f), {}, {} } };
		SkeletalModelInstance skeleton(model);
		for (const long long time : { 0ll, 50ll, 333ll, 1000ll }) {
			skeleton.global_time_ms = time;
			skeleton.update(0.01, false);
			CHECK(skeleton.interpolate_keyframes(translation, glm::vec3(0.f)) == glm::vec3(0.f, 5.f, 0.f));
		}
	}

	// Not on a global sequence: keys past the sequence end still read the default.
	const auto model = make_model(false, 1.f, {});
	auto& translation = model->emitters2.front().node.KGTR;
	translation.id = model->unique_tracks++;
	translation.tracks = { { 5000, glm::vec3(1.f), {}, {} } };
	SkeletalModelInstance skeleton(model);
	skeleton.update(0.01, false);
	CHECK(skeleton.interpolate_keyframes(translation, glm::vec3(0.f)) == glm::vec3(0.f));
}

TEST_CASE("pe2: the squirt pool holds the bursts alive at once") {
	const auto model = make_model(true, 3.2f, { { 0, 0.f }, { 33, 49.5f }, { 167, 8.f } });
	auto& e = model->emitters2.front();
	// 58 per loop of 1.5 s, three loops start within 3.2 s.
	CHECK(ParticleEmitter2Simulation::capacity(e, *model) == 183);
	e.life_span = 1.f;
	CHECK(ParticleEmitter2Simulation::capacity(e, *model) == 58);
	// Never below the continuous formula.
	e.emission_rate = 1000.f;
	CHECK(ParticleEmitter2Simulation::capacity(e, *model) == 1150);
	e.emission_rate = 0.f;
	e.squirt = 0;
	CHECK(ParticleEmitter2Simulation::capacity(e, *model) == 57);

	// Many small bursts add up past the limit although the peak rate does not.
	e.squirt = 1;
	e.life_span = 1000.f;
	e.KP2E.tracks = { { 0, 900.f, 0.f, 0.f }, { 1, 800.f, 0.f, 0.f } };
	REQUIRE(model->render_problem().has_value());
	CHECK(model->render_problem()->contains("particle emitter 0"));
}

TEST_CASE("pe2: huge and non-finite squirt values stay inside the pool") {
	constexpr float infinity = std::numeric_limits<float>::infinity();
	for (const float bad : { std::numeric_limits<float>::quiet_NaN(), infinity, -infinity, -5.f, 1e30f }) {
		CAPTURE(bad);
		// The pool of 10 (1.15 x 8) is sized from the first track; the hostile value comes in afterwards.
		const auto model = make_model(true, 1.f, { { 0, 8.f }, { 500, 0.f } });
		SkeletalModelInstance skeleton(model);
		model->emitters2.front().KP2E.tracks.front().value = bad;
		REQUIRE(pool_of(skeleton).positions.size() == 10);
		skeleton.update(0.0);
		CHECK(pool_of(skeleton).alive_count == (bad == 1e30f ? 10 : 0));
		CHECK(std::isfinite(pool_of(skeleton).emission_accumulator));
		CHECK(pool_of(skeleton).emission_accumulator <= 0.f);
	}
}
