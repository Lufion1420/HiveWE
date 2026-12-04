#define DOCTEST_CONFIG_USE_STD_HEADERS
#include <doctest/doctest.h>

import std;
import MDX;
import ParticleEmitter2Simulation;
import SkeletalModelInstance;
import <glm/glm.hpp>;
import <glm/gtc/quaternion.hpp>;

// Particle emitters of models placed on the map (update_map_location) and the bounds of effect-only models.

namespace {
	/// No geosets, one emitter 10 units above the origin that shoots straight up, 400 x 400 wide. One sequence.
	std::shared_ptr<mdx::MDX> make_effect_model(const std::uint32_t emitter_flags = 0) {
		auto model = std::make_shared<mdx::MDX>();
		model->sequences.push_back({ "Stand", 0, 1000, 0.f, 0, 0.f, 0, {} });

		auto& emitter = model->emitters2.emplace_back();
		emitter.node.name = "emitter";
		emitter.node.id = 0;
		emitter.node.parent_id = -1;
		emitter.node.flags = mdx::Node::emitter | emitter_flags;
		emitter.speed = 100.f;
		emitter.variation = 0.f;
		emitter.latitude = 0.f;
		emitter.gravity = 50.f;
		emitter.life_span = 2.f;
		emitter.emission_rate = 20.f;
		emitter.width = 400.f;
		emitter.length = 400.f;
		emitter.rows = 1;
		emitter.columns = 1;
		emitter.time_middle = 0.5f;
		emitter.segment_scaling = glm::vec3(30.f);
		emitter.squirt = 0;

		model->pivots = { glm::vec3(0.f, 0.f, 10.f) };
		return model;
	}

	constexpr float unit = SkeletalModelInstance::map_units_per_model_unit;
}

TEST_CASE("map particles: emitters follow the placed object's position, rotation and scale") {
	SkeletalModelInstance skeleton(make_effect_model());
	const glm::vec3 position(50.f, 80.f, 3.f);
	skeleton.update_map_location(position, glm::half_pi<float>(), glm::vec3(2.f * unit));
	skeleton.update(0.0);

	CHECK(skeleton.emitters_follow_matrix);
	// The pivot, 10 model units up, at twice the size.
	const glm::vec3 emitter = glm::vec3(skeleton.emitter_world_matrix(0)[3]);
	CHECK(glm::length(emitter - (position + glm::vec3(0.f, 0.f, 20.f * unit))) < 1e-4f);

	for (int i = 0; i < 30; ++i) {
		skeleton.update(1.0 / 60.0);
	}
	const EmitterPool& pool = skeleton.particles.pools.front();
	REQUIRE(pool.alive_count > 0);
	for (std::size_t i = 0; i < pool.alive_count; ++i) {
		// Within the emitter's rectangle (200 units to each side, doubled) around the object.
		CHECK(std::abs(pool.positions[i].x - position.x) <= 400.f * unit + 1e-3f);
		CHECK(std::abs(pool.positions[i].y - position.y) <= 400.f * unit + 1e-3f);
		CHECK(pool.positions[i].z >= position.z);
	}
}

TEST_CASE("map particles: size and gravity are in map units") {
	SkeletalModelInstance world(make_effect_model());
	SkeletalModelInstance local(make_effect_model(mdx::Node::model_space));
	for (SkeletalModelInstance* skeleton : { &world, &local }) {
		skeleton->update_map_location(glm::vec3(0.f), 0.f, glm::vec3(2.f * unit));
		CHECK(skeleton->particle_scale == doctest::Approx(2.f));
		CHECK(skeleton->particle_draw_scale() == doctest::Approx(2.f * unit));
		// One step emits exactly two particles.
		skeleton->update(0.1);
	}

	// Velocity lost to gravity in the one step: 50 * object scale, in map units for a world emitter. A model-space emitter keeps model
	// units here, and the matrix brings them to the map.
	const EmitterPool& world_pool = world.particles.pools.front();
	const EmitterPool& local_pool = local.particles.pools.front();
	REQUIRE(world_pool.alive_count == 2);
	REQUIRE(local_pool.alive_count == 2);
	CHECK(world_pool.velocities[0].z == doctest::Approx((100.f * 2.f - 50.f * 2.f * 0.1f) * unit));
	CHECK(local_pool.velocities[0].z == doctest::Approx(100.f - 50.f * 2.f * 0.1f));
}

TEST_CASE("map particles: the model views keep unit particle scale") {
	SkeletalModelInstance skeleton(make_effect_model());
	skeleton.update_location(glm::vec3(0.f), glm::quat(1.f, 0.f, 0.f, 0.f), glm::vec3(3.f));
	CHECK_FALSE(skeleton.emitters_follow_matrix);
	CHECK(skeleton.particle_draw_scale() == 1.f);
}

TEST_CASE("map particles: the bounds of an effect-only model grow to hold its particles") {
	const auto model = make_effect_model();
	model->extent.bounds_radius = 1.f;
	model->extent.minimum = glm::vec3(-1.f);
	model->extent.maximum = glm::vec3(1.f);
	model->sequences.front().extent = model->extent;

	model->calculate_extents();

	// Pivot z 10, travel 100 * 2, size 30, gravity 0.5 * 50 * 4, half width 200.
	const mdx::Extent& extent = model->sequences.front().extent;
	CHECK(extent.maximum.z >= 10.f + 230.f);
	CHECK(extent.maximum.x >= 200.f + 230.f);
	CHECK(extent.minimum.x <= -(200.f + 230.f));
	CHECK(extent.bounds_radius >= 430.f);
}

TEST_CASE("map particles: an emitter with a damaged node id does not add to the bounds") {
	for (const int id : { -1, -2, -100'000'000, 1, 100'000'000 }) {
		CAPTURE(id);
		const auto model = make_effect_model();
		model->emitters2.front().node.id = id;
		model->extent.bounds_radius = 1.f;
		model->extent.minimum = glm::vec3(-1.f);
		model->extent.maximum = glm::vec3(1.f);

		model->calculate_extents();

		CHECK(model->extent.minimum == glm::vec3(-1.f));
		CHECK(model->extent.maximum == glm::vec3(1.f));
		CHECK(model->extent.bounds_radius == 1.f);
	}
}
