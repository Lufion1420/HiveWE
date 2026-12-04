#define DOCTEST_CONFIG_USE_STD_HEADERS
#include <doctest/doctest.h>

import std;
import LayerAnimation;
import MDX;
import ParticleEmitter2Simulation;
import SkeletalModelInstance;
import <glm/glm.hpp>;
import <glm/gtc/matrix_transform.hpp>;
import <glm/gtc/quaternion.hpp>;

// Asana "VFX Sandbox stage 1", step 1: the seams the sandbox needs in the shared renderer. Every default must keep the behaviour
// HiveWE had before them; the golden case's numbers were recorded from that earlier code, then again when the squirt, emitter axis and
// line emitter faults were fixed (emitter 0's counts and random state did not change).

namespace {
	constexpr double step = 1.0 / 60.0;

	template <typename T>
	void add_track(
		mdx::MDX& model,
		mdx::TrackHeader<T>& header,
		const std::vector<std::pair<int, T>>& keys,
		const mdx::InterpolationType type = mdx::InterpolationType::linear
	) {
		header.id = model.unique_tracks++;
		header.interpolation_type = type;
		for (const auto& [frame, value] : keys) {
			header.tracks.push_back({ frame, value, value, value });
		}
	}

	/// A rotating, moving bone (node 0) with two emitters on it: node 1 a line emitter, node 2 a squirt emitter. One 500 ms sequence.
	std::shared_ptr<mdx::MDX> make_model() {
		auto model = std::make_shared<mdx::MDX>();
		model->sequences.push_back({ "Stand", 0, 500, 0.f, 0, 0.f, 0, {} });

		auto& bone = model->bones.emplace_back();
		bone.node.name = "bone";
		bone.node.id = 0;
		bone.node.parent_id = -1;
		bone.node.flags = mdx::Node::bone;
		add_track<glm::vec3>(*model, bone.node.KGTR, { { 0, glm::vec3(0.f) }, { 500, glm::vec3(30.f, -10.f, 5.f) } });
		add_track<glm::quat>(
			*model,
			bone.node.KGRT,
			{ { 0, glm::quat(1.f, 0.f, 0.f, 0.f) }, { 500, glm::angleAxis(1.2f, glm::vec3(1.f, 0.f, 0.f)) } }
		);

		for (int i = 0; i < 2; ++i) {
			auto& e = model->emitters2.emplace_back();
			e.node.name = std::format("emitter{}", i);
			e.node.id = i + 1;
			e.node.parent_id = 0;
			e.node.flags = mdx::Node::emitter | (i == 0 ? mdx::Node::line_emitter : 0);
			e.speed = 100.f;
			e.variation = 0.25f;
			e.latitude = 30.f;
			e.gravity = 50.f;
			e.life_span = 0.8f;
			e.emission_rate = 20.f;
			e.length = 4.f;
			e.width = 6.f;
			e.rows = 1;
			e.columns = 1;
			e.time_middle = 0.5f;
			e.segment_scaling = glm::vec3(1.f);
			e.squirt = i == 1 ? 1u : 0u;
			add_track<float>(*model, e.KP2E, { { 0, 20.f }, { 250, 60.f }, { 500, 10.f } });
			// 401, not 400: the golden numbers were recorded when a stepped key hit exactly (16 ms steps reach 400) still read the key
			// before it. Exact keys are covered in mdx_viewer_leftovers_test.cpp.
			add_track<float>(*model, e.KP2V, { { 0, 1.f }, { 300, 0.5f }, { 401, 1.f } }, mdx::InterpolationType::none);
		}

		model->pivots = { glm::vec3(0.f), glm::vec3(10.f, 0.f, 20.f), glm::vec3(-5.f, 3.f, 0.f) };
		return model;
	}

	void check_near(const glm::vec3& got, const glm::vec3& wanted, const float tolerance = 1e-3f) {
		CAPTURE(got.x);
		CAPTURE(got.y);
		CAPTURE(got.z);
		CAPTURE(wanted.x);
		CAPTURE(wanted.y);
		CAPTURE(wanted.z);
		CHECK(glm::length(got - wanted) < tolerance);
	}
}

TEST_CASE("vfx seams: default particle simulation matches the earlier code") {
	SkeletalModelInstance skeleton(make_model());
	// The instance matrix must stay without effect on the emitters by default.
	skeleton.update_location(glm::vec3(100.f, -200.f, 300.f), glm::angleAxis(0.7f, glm::vec3(0.f, 0.f, 1.f)), glm::vec3(2.f));
	for (int i = 0; i < 120; ++i) {
		skeleton.update(step);
	}

	REQUIRE(skeleton.particles.pools.size() == 2);
	struct Particle {
		glm::vec3 position;
		glm::vec3 velocity;
		float age;
	};
	struct Pinned {
		std::size_t alive;
		std::uint32_t rng;
		float accumulator;
		Particle first;
		Particle last;
	};
	const std::array<Pinned, 2> pinned { {
		{ 28, 3831596452u, 0.230003119f,
			{ { 25.20637f, -28.177431f, 30.242105f }, { 0.f, -79.38702f, 83.9488f }, 0.14305267f },
			{ { 34.900757f, -24.944126f, 17.399014f }, { 0.f, -78.929474f, 89.03129f }, 0.019625392f } },
		{ 137, 2146571142u, -0.23999023f,
			{ { -7.84378f, -5.411386f, 35.798885f }, { -3.4931064f, -19.43895f, 75.50062f }, 0.4166668f },
			{ { 9.519706f, -10.196146f, 13.809943f }, { -1.6051997f, -40.534462f, 66.52742f }, 0.15f } },
	} };
	for (std::size_t emitter = 0; emitter < 2; ++emitter) {
		CAPTURE(emitter);
		const EmitterPool& pool = skeleton.particles.pools[emitter];
		const Pinned& wanted = pinned[emitter];
		// The squirt emitter holds its three keys (90) for the two loops that start within a life span.
		CHECK(pool.positions.size() == (emitter == 0 ? 56 : 180));
		REQUIRE(pool.alive_count == wanted.alive);
		CHECK(pool.rng_state == wanted.rng);
		CHECK(pool.emission_accumulator == doctest::Approx(wanted.accumulator).epsilon(1e-5));
		for (const auto& [index, particle] : { std::pair { std::size_t { 0 }, wanted.first }, std::pair { wanted.alive - 1, wanted.last } }) {
			check_near(pool.positions[index], particle.position);
			check_near(pool.velocities[index], particle.velocity);
			CHECK(pool.ages[index] == doctest::Approx(particle.age).epsilon(1e-5));
		}
	}

}

TEST_CASE("vfx seams: particle seed 0 is the plain state and other seeds differ") {
	const auto model = make_model();
	ParticleEmitter2Simulation plain;
	plain.init(*model);
	ParticleEmitter2Simulation zero;
	zero.init(*model, 0);
	REQUIRE(plain.pools.size() == 2);
	for (std::size_t i = 0; i < 2; ++i) {
		CHECK(plain.pools[i].rng_state == static_cast<std::uint32_t>(i) * 0x9E3779B9u + 1u);
		CHECK(zero.pools[i].rng_state == plain.pools[i].rng_state);
		CHECK(zero.pools[i].positions.size() == plain.pools[i].positions.size());
	}

	std::set<std::uint32_t> states;
	// The last two cancel a pool's plain state, which the generator could never leave.
	const std::array<std::uint32_t, 6> seeds { 0u, 1u, 0x9E3779B9u, ~0u, 0x0D61F40Cu, 0x52A4546Fu };
	for (const std::uint32_t seed : seeds) {
		CAPTURE(seed);
		ParticleEmitter2Simulation first;
		first.init(*model, seed);
		ParticleEmitter2Simulation second;
		second.init(*model, seed);
		for (std::size_t i = 0; i < 2; ++i) {
			CHECK(first.pools[i].rng_state != 0);
			CHECK(first.pools[i].rng_state == second.pools[i].rng_state);
		}
		states.insert(first.pools[0].rng_state);
	}
	CHECK(states.size() == seeds.size());

	// reset_particles empties the pools and seeds them the same way.
	SkeletalModelInstance skeleton(model);
	for (int i = 0; i < 30; ++i) {
		skeleton.update(step);
	}
	REQUIRE(skeleton.particles.pools[0].alive_count > 0);
	skeleton.reset_particles(7);
	ParticleEmitter2Simulation seven;
	seven.init(*model, 7);
	for (std::size_t i = 0; i < 2; ++i) {
		CHECK(skeleton.particles.pools[i].alive_count == 0);
		CHECK(skeleton.particles.pools[i].rng_state == seven.pools[i].rng_state);
	}
}

TEST_CASE("vfx seams: particle capacity is bounded for hostile values") {
	mdx::ParticleEmitter2 e {};
	e.emission_rate = 10.f;
	e.life_span = 2.f;
	const mdx::MDX model {};
	CHECK(ParticleEmitter2Simulation::capacity(e, model) == 23);
	e.KP2E.tracks.push_back({ 0, 40.f, 0.f, 0.f });
	CHECK(ParticleEmitter2Simulation::capacity(e, model) == 92);
	e.KP2E.tracks.clear();

	constexpr float infinity = std::numeric_limits<float>::infinity();
	constexpr float nan = std::numeric_limits<float>::quiet_NaN();
	for (const float bad : { nan, infinity, -infinity, -1.f, 0.f }) {
		CAPTURE(bad);
		e.emission_rate = 10.f;
		e.life_span = bad;
		CHECK(ParticleEmitter2Simulation::capacity(e, model) == 0);
		e.emission_rate = bad;
		e.life_span = 2.f;
		CHECK(ParticleEmitter2Simulation::capacity(e, model) == 0);
	}
	e.emission_rate = 1e30f;
	e.life_span = 1.f;
	CHECK(ParticleEmitter2Simulation::capacity(e, model) == std::numeric_limits<std::size_t>::max());
	e.emission_rate = 1e12f;
	CHECK(ParticleEmitter2Simulation::capacity(e, model) > 1'000'000'000'000ull);
	CHECK(ParticleEmitter2Simulation::capacity(e, model) < 1'200'000'000'000ull);
}

TEST_CASE("vfx seams: emitters follow the instance matrix only when asked") {
	const auto model = make_model();
	for (auto& e : model->emitters2) {
		e.gravity = 0.f;
	}
	const glm::vec3 offset(100.f, -200.f, 300.f);
	const glm::quat pitch = glm::angleAxis(glm::half_pi<float>(), glm::vec3(0.f, 1.f, 0.f));

	SkeletalModelInstance reference(model);
	SkeletalModelInstance ignored(model);
	SkeletalModelInstance moved(model);
	SkeletalModelInstance pitched(model);
	CHECK_FALSE(reference.emitters_follow_matrix);
	CHECK(reference.particle_emission);
	CHECK(reference.particle_scale == 1.f);
	CHECK(reference.particle_tint == glm::vec4(1.f));
	moved.emitters_follow_matrix = true;
	pitched.emitters_follow_matrix = true;
	ignored.update_location(offset, pitch, glm::vec3(1.f));
	moved.update_location(offset, glm::quat(1.f, 0.f, 0.f, 0.f), glm::vec3(1.f));
	pitched.update_location(glm::vec3(0.f), pitch, glm::vec3(1.f));
	for (int i = 0; i < 40; ++i) {
		reference.update(step);
		ignored.update(step);
		moved.update(step);
		pitched.update(step);
	}

	for (std::size_t emitter = 0; emitter < 2; ++emitter) {
		const EmitterPool& base = reference.particles.pools[emitter];
		REQUIRE(base.alive_count > 0);
		REQUIRE(ignored.particles.pools[emitter].alive_count == base.alive_count);
		REQUIRE(moved.particles.pools[emitter].alive_count == base.alive_count);
		REQUIRE(pitched.particles.pools[emitter].alive_count == base.alive_count);
		for (std::size_t i = 0; i < base.alive_count; ++i) {
			CHECK(ignored.particles.pools[emitter].positions[i] == base.positions[i]);
			CHECK(ignored.particles.pools[emitter].velocities[i] == base.velocities[i]);
			check_near(moved.particles.pools[emitter].positions[i], base.positions[i] + offset);
			check_near(moved.particles.pools[emitter].velocities[i], base.velocities[i]);
			check_near(pitched.particles.pools[emitter].positions[i], pitch * base.positions[i]);
			check_near(pitched.particles.pools[emitter].velocities[i], pitch * base.velocities[i]);
		}

		const int node = model->emitters2[emitter].node.id;
		const glm::mat4 at_pivot = reference.world_matrices[node] * glm::translate(glm::mat4(1.f), model->pivots[node]);
		CHECK(reference.emitter_world_matrix(emitter) == at_pivot);
		CHECK(ignored.emitter_world_matrix(emitter) == at_pivot);
		check_near(glm::vec3(moved.emitter_world_matrix(emitter)[3]), glm::vec3(at_pivot[3]) + offset);
		check_near(glm::vec3(pitched.emitter_world_matrix(emitter)[3]), pitch * glm::vec3(at_pivot[3]));
	}
	CHECK(reference.emitter_world_matrix(2) == glm::mat4(1.f));
	model->emitters2[1].node.id = 99;
	CHECK(reference.emitter_world_matrix(1) == glm::mat4(1.f));
	model->emitters2[1].node.id = -1;
	CHECK(reference.emitter_world_matrix(1) == glm::mat4(1.f));
}

TEST_CASE("vfx seams: particle scale multiplies gravity") {
	const auto model = make_model();
	SkeletalModelInstance plain(model);
	SkeletalModelInstance doubled(model);
	doubled.particle_scale = 2.f;
	for (int i = 0; i < 10; ++i) {
		plain.update(step);
		doubled.update(step);
	}
	for (std::size_t emitter = 0; emitter < 2; ++emitter) {
		REQUIRE(plain.particles.pools[emitter].alive_count > 0);
		const float plain_before = plain.particles.pools[emitter].velocities[0].z;
		const float doubled_before = doubled.particles.pools[emitter].velocities[0].z;
		plain.update(step);
		doubled.update(step);
		const float plain_change = plain.particles.pools[emitter].velocities[0].z - plain_before;
		const float doubled_change = doubled.particles.pools[emitter].velocities[0].z - doubled_before;
		CHECK(plain_change == doctest::Approx(-50.f * static_cast<float>(step)).epsilon(1e-3));
		CHECK(doubled_change == doctest::Approx(-100.f * static_cast<float>(step)).epsilon(1e-3));
	}
}

TEST_CASE("vfx seams: particle emission off spawns and stores nothing") {
	const auto model = make_model();
	SkeletalModelInstance skeleton(model);
	for (int i = 0; i < 10; ++i) {
		skeleton.update(step);
	}
	// Emission waiting for a free slot, as in a full pool.
	for (EmitterPool& pool : skeleton.particles.pools) {
		pool.emission_accumulator = 30.f;
	}
	std::array<std::size_t, 2> alive {};
	std::array<std::uint32_t, 2> rng {};
	std::array<float, 2> age {};
	for (std::size_t i = 0; i < 2; ++i) {
		const EmitterPool& pool = skeleton.particles.pools[i];
		REQUIRE(pool.alive_count > 0);
		alive[i] = pool.alive_count;
		rng[i] = pool.rng_state;
		age[i] = pool.ages[0];
	}

	skeleton.particle_emission = false;
	// The squirt emitter's next KP2E key passes while off: no burst.
	skeleton.current_frame = 260;
	skeleton.update(step, false, false);
	for (std::size_t i = 0; i < 2; ++i) {
		const EmitterPool& pool = skeleton.particles.pools[i];
		CHECK(pool.alive_count == alive[i]);
		CHECK(pool.rng_state == rng[i]);
		CHECK(pool.emission_accumulator == 0.f);
		CHECK(pool.ages[0] == doctest::Approx(age[i] + static_cast<float>(step)));
	}

	skeleton.particle_emission = true;
	skeleton.update(step, false, false);
	for (std::size_t i = 0; i < 2; ++i) {
		// One step's worth at the most (60 per second at the peak), not the 30 that were waiting and no late burst.
		CHECK(skeleton.particles.pools[i].alive_count <= alive[i] + 1);
	}
	// The pool does burst on a key change while on.
	const std::size_t before = skeleton.particles.pools[1].alive_count;
	skeleton.current_frame = 500;
	skeleton.update(step, false, false);
	CHECK(skeleton.particles.pools[1].alive_count > before + 5);

	// Off from the start: nothing at all, also past the particles' life.
	SkeletalModelInstance silent(model);
	silent.particle_emission = false;
	for (int i = 0; i < 120; ++i) {
		silent.update(step);
	}
	CHECK(silent.particles.pools[0].alive_count == 0);
	CHECK(silent.particles.pools[1].alive_count == 0);
}

TEST_CASE("vfx seams: emitter-only updates count and age particles as full updates do") {
	const auto model = make_model();
	// A global-sequence emitter track as well.
	model->global_sequences.push_back(700);
	add_track<float>(*model, model->emitters2[0].KP2S, { { 0, 50.f }, { 700, 150.f } });
	model->emitters2[0].KP2S.global_sequence_ID = 0;

	SkeletalModelInstance full(model);
	SkeletalModelInstance light(model);
	const std::vector<glm::mat4> untouched = light.world_matrices;
	int wraps = 0;
	int previous = 0;
	for (int k = 0; k < 600; ++k) {
		const int frame = (k * 1000 / 60) % 500;
		const bool wrapped = frame < previous;
		previous = frame;
		wraps += wrapped ? 1 : 0;
		full.current_frame = frame;
		light.current_frame = frame;
		full.global_time_ms = k * 1000 / 60;
		light.global_time_ms = k * 1000 / 60;
		full.update(k == 0 ? 0.0 : step, false, wrapped);
		light.update_emitters_only(k == 0 ? 0.0 : step, wrapped);

		for (std::size_t emitter = 0; emitter < 2; ++emitter) {
			const EmitterPool& a = full.particles.pools[emitter];
			const EmitterPool& b = light.particles.pools[emitter];
			CAPTURE(k);
			CAPTURE(emitter);
			REQUIRE(a.alive_count == b.alive_count);
			REQUIRE(a.rng_state == b.rng_state);
			REQUIRE(a.emission_accumulator == b.emission_accumulator);
			REQUIRE(std::equal(a.ages.begin(), a.ages.begin() + a.alive_count, b.ages.begin()));
			REQUIRE(std::equal(a.key_frames.begin(), a.key_frames.begin() + a.alive_count, b.key_frames.begin()));
		}
	}
	CHECK(wraps > 10);
	CHECK(full.particles.pools[1].alive_count > 0);
	// No node was posed: the matrices are still those of a new instance.
	CHECK(full.world_matrices != untouched);
	CHECK(light.world_matrices == untouched);
	CHECK_FALSE(light.sequence_just_started);

	SkeletalModelInstance empty(std::make_shared<mdx::MDX>());
	empty.update_emitters_only(step, false);
	CHECK(empty.particles.pools.empty());
}

TEST_CASE("vfx seams: layer rule of a see-through instance") {
	using layer_animation::InstanceLayerRule;
	using layer_animation::instance_layer_rule;
	for (const std::uint32_t mode : { 0u, 1u, 2u, 3u, 4u, 5u, 6u, 42u }) {
		CAPTURE(mode);
		for (const bool hd : { false, true }) {
			CAPTURE(hd);
			const InstanceLayerRule opaque_instance { layer_animation::alpha_test_threshold(mode, hd), false };
			CHECK(instance_layer_rule(mode, 1.f, hd) == opaque_instance);
			CHECK(instance_layer_rule(mode, 2.f, hd) == opaque_instance);
			for (const float alpha : { 0.5f, 0.f }) {
				const InstanceLayerRule wanted = mode < 2 ? InstanceLayerRule { 0.f, true } : opaque_instance;
				CHECK(instance_layer_rule(mode, alpha, hd) == wanted);
			}
		}
	}
	CHECK(instance_layer_rule(5, 1.f, false) == InstanceLayerRule { 0.02f, false });
	CHECK(instance_layer_rule(1, 0.5f, false) == InstanceLayerRule { 0.f, true });
}
