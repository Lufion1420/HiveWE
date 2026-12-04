#define DOCTEST_CONFIG_USE_STD_HEADERS
#include <doctest/doctest.h>
#include <zlib.h>

import std;
import types;
import no_init_allocator;
import BinaryReader;
import MDX;
import ModelFolder;
import ParticleEmitter2Simulation;
import SkeletalModelInstance;
import Utilities;
import VfxComposition;
import VfxPlayback;
import VfxEffectInstance;
import <glm/glm.hpp>;
import <glm/gtc/matrix_transform.hpp>;
import <glm/gtc/quaternion.hpp>;

#include "wmpack_builder.h"

namespace fs = std::filesystem;

// Asana "VFX Sandbox stage 1", step 3: the effect instance. A seek must give exactly the state of plain forward play (the reference
// below steps every 60 Hz step with full updates), at a bounded cost, and effect loading must refuse damaged input with a reason.

namespace {
	constexpr double h = vfx::step_seconds;

	template <typename T>
	void add_track(
		mdx::MDX& model,
		mdx::TrackHeader<T>& header,
		const std::vector<std::pair<int, T>>& keys,
		const mdx::InterpolationType type = mdx::InterpolationType::linear,
		const int global_sequence = -1
	) {
		header.id = model.unique_tracks++;
		header.interpolation_type = type;
		header.global_sequence_ID = global_sequence;
		for (const auto& [frame, value] : keys) {
			header.tracks.push_back({ frame, value, value, value });
		}
	}

	struct Options {
		int bones = 1;
		int emitters = 1;
		bool squirt = false;
		bool model_space = false;
		/// A global-sequence rotation on bone 0 and a global-sequence speed track on every emitter
		bool global_sequences = false;
		/// A scale track without interpolation on bone 0, keyed on frames that steps land on exactly
		bool none_key_on_step = false;
		/// Emission rate and visibility tracks on the emitters
		bool emitter_tracks = true;
		bool death = true;
		float life = 0.8f;
		float rate = 30.f;
		float gravity = 40.f;
	};

	/// Birth 0-500 (once), Stand 1000-2000 (loops), Death 3000-3800 (once). A chain of moving, rotating bones; the emitters hang on the
	/// last one (an animated parent node).
	std::shared_ptr<mdx::MDX> make_model(const Options& o = {}) {
		auto model = std::make_shared<mdx::MDX>();
		model->sequences.push_back({ "Birth", 0, 500, 0.f, 1, 0.f, 0, {} });
		model->sequences.push_back({ "Stand", 1000, 2000, 0.f, 0, 0.f, 0, {} });
		if (o.death) {
			model->sequences.push_back({ "Death", 3000, 3800, 0.f, 1, 0.f, 0, {} });
		}
		if (o.global_sequences) {
			model->global_sequences.push_back(700);
		}
		const glm::quat identity(1.f, 0.f, 0.f, 0.f);
		for (int b = 0; b < o.bones; ++b) {
			auto& bone = model->bones.emplace_back();
			bone.node.name = std::format("bone{}", b);
			bone.node.id = b;
			bone.node.parent_id = b - 1;
			bone.node.flags = mdx::Node::bone;
			const float s = 1.f / static_cast<float>(1 + b);
			add_track<glm::vec3>(
				*model,
				bone.node.KGTR,
				{ { 0, glm::vec3(0.f) }, { 500, glm::vec3(30.f, -10.f, 5.f) * s }, { 1000, glm::vec3(0.f, 0.f, 10.f) * s },
					{ 1500, glm::vec3(20.f, 20.f, 0.f) * s }, { 2000, glm::vec3(0.f, 0.f, 10.f) * s }, { 3000, glm::vec3(5.f) * s },
					{ 3800, glm::vec3(0.f, 0.f, -20.f) * s } }
			);
			if (o.global_sequences && b == 0) {
				add_track<glm::quat>(
					*model,
					bone.node.KGRT,
					{ { 0, identity }, { 350, glm::angleAxis(2.f, glm::vec3(0.f, 0.f, 1.f)) }, { 700, identity } },
					mdx::InterpolationType::linear,
					0
				);
			} else {
				add_track<glm::quat>(
					*model,
					bone.node.KGRT,
					{ { 0, identity }, { 500, glm::angleAxis(1.2f, glm::vec3(1.f, 0.f, 0.f)) }, { 1000, identity },
						{ 1500, glm::angleAxis(1.5f, glm::vec3(0.f, 0.f, 1.f)) }, { 2000, identity }, { 3000, identity },
						{ 3800, glm::angleAxis(0.8f, glm::vec3(0.f, 1.f, 0.f)) } }
				);
			}
			if (o.none_key_on_step && b == 0) {
				add_track<glm::vec3>(
					*model,
					bone.node.KGSC,
					{ { 1000, glm::vec3(1.f) }, { 1500, glm::vec3(1.5f) }, { 1750, glm::vec3(0.7f) }, { 2000, glm::vec3(1.f) } },
					mdx::InterpolationType::none
				);
			}
		}
		for (int i = 0; i < o.emitters; ++i) {
			auto& e = model->emitters2.emplace_back();
			e.node.name = std::format("emitter{}", i);
			e.node.id = o.bones + i;
			e.node.parent_id = o.bones - 1;
			e.node.flags = mdx::Node::emitter | (i % 2 == 1 ? mdx::Node::line_emitter : 0) | (o.model_space ? mdx::Node::model_space : 0);
			e.speed = 100.f;
			e.variation = 0.25f;
			e.latitude = 30.f;
			e.gravity = o.gravity;
			e.life_span = o.life;
			e.emission_rate = o.rate;
			e.length = 4.f;
			e.width = 6.f;
			e.rows = 1;
			e.columns = 1;
			e.time_middle = 0.5f;
			e.segment_scaling = glm::vec3(1.f);
			e.squirt = o.squirt ? 1u : 0u;
			if (o.emitter_tracks) {
				const float r = o.rate;
				add_track<float>(
					*model,
					e.KP2E,
					{ { 0, r }, { 250, 2.f * r }, { 500, r }, { 1000, r }, { 1500, 1.5f * r }, { 2000, r }, { 3000, r }, { 3800, 0.f } }
				);
				add_track<float>(
					*model,
					e.KP2V,
					{ { 0, 1.f }, { 300, 0.5f }, { 400, 1.f }, { 1000, 1.f }, { 1700, 0.5f }, { 1800, 1.f } },
					mdx::InterpolationType::none
				);
			}
			if (o.global_sequences) {
				add_track<float>(*model, e.KP2S, { { 0, 50.f }, { 700, 150.f } }, mdx::InterpolationType::linear, 0);
			}
		}
		for (int n = 0; n < o.bones + o.emitters; ++n) {
			const float x = static_cast<float>(n % 7) * 3.f;
			const float y = static_cast<float>(n % 5) * -2.f;
			const float z = static_cast<float>(n % 3) * 4.f;
			model->pivots.push_back(glm::vec3(x, y, z));
		}
		REQUIRE(!model->render_problem());
		return model;
	}

	vfx::Effect make_effect(const double remove_at = 40.0) {
		vfx::Effect effect;
		effect.id = 7;
		effect.offset_x = 30.f;
		effect.offset_y = -20.f;
		effect.height = 10.f;
		effect.scale = 1.5f;
		effect.facing = 30.f;
		effect.pitch = 10.f;
		effect.end = vfx::EndMode::remove_at;
		effect.remove_at = remove_at;
		return effect;
	}

	int frame_at(const mdx::Sequence& sequence, const double offset) {
		const std::int64_t start = sequence.start_frame;
		const std::int64_t end = std::max<std::int64_t>(start, sequence.end_frame);
		const double ms = std::min(std::floor(offset * 1000.0 + 1e-6), static_cast<double>(end - start));
		return static_cast<int>(start + static_cast<std::int64_t>(ms));
	}

	/// Plain forward play: every step from 0 to the target is a full update, with the instance's setup and step rules.
	SkeletalModelInstance reference_at(const std::shared_ptr<mdx::MDX>& model, const vfx::Effect& raw, const double t) {
		vfx::Effect effect = raw;
		vfx::sanitize(effect);
		const vfx::ModelTiming timing = vfx::model_timing(*model);
		const vfx::Timing plan = vfx::timing(effect, timing);
		SkeletalModelInstance skeleton(model);
		skeleton.emitters_follow_matrix = true;
		skeleton.camera_basis = camera_basis_from_direction(glm::vec3(-1.f, 0.f, -0.5f));
		skeleton.update_location(
			glm::vec3(effect.offset_x, effect.offset_y, effect.height),
			vfx::effect_rotation(effect),
			glm::vec3(effect.scale)
		);
		skeleton.particle_scale = effect.scale;
		skeleton.reset_particles(effect.id);
		skeleton.set_sequence(plan.initial);
		const auto last_step = static_cast<std::int64_t>(std::floor((t - plan.start) / h + 1e-6));
		std::uint64_t last_play = 0;
		for (std::int64_t k = 0; k <= last_step; ++k) {
			const vfx::Pose pose = vfx::pose(effect, timing, plan, plan.start + static_cast<double>(k) * h);
			bool wrapped = false;
			if (pose.sequence != skeleton.sequence_index) {
				skeleton.set_sequence(pose.sequence);
			} else {
				wrapped = pose.play != last_play;
			}
			skeleton.current_frame = frame_at(model->sequences[pose.sequence], pose.offset);
			skeleton.global_time_ms = static_cast<long long>(std::floor(pose.global_ms + 1e-6));
			skeleton.particle_emission = pose.emitting;
			skeleton.update(k == 0 ? 0.0 : h, false, wrapped);
			last_play = pose.play;
		}
		return skeleton;
	}

	/// Pools [0, alive) exactly, node matrices within 1e-5 (relative above 1).
	void check_same(const SkeletalModelInstance& got, const SkeletalModelInstance& wanted) {
		CHECK(got.sequence_index == wanted.sequence_index);
		CHECK(got.current_frame == wanted.current_frame);
		CHECK(got.global_time_ms == wanted.global_time_ms);
		REQUIRE(got.particles.pools.size() == wanted.particles.pools.size());
		for (std::size_t e = 0; e < got.particles.pools.size(); ++e) {
			CAPTURE(e);
			const EmitterPool& a = got.particles.pools[e];
			const EmitterPool& b = wanted.particles.pools[e];
			CHECK(a.rng_state == b.rng_state);
			CHECK(a.emission_accumulator == b.emission_accumulator);
			REQUIRE(a.alive_count == b.alive_count);
			const auto n = static_cast<std::ptrdiff_t>(a.alive_count);
			CHECK(std::equal(a.positions.begin(), a.positions.begin() + n, b.positions.begin()));
			CHECK(std::equal(a.velocities.begin(), a.velocities.begin() + n, b.velocities.begin()));
			CHECK(std::equal(a.ages.begin(), a.ages.begin() + n, b.ages.begin()));
			CHECK(std::equal(a.key_frames.begin(), a.key_frames.begin() + n, b.key_frames.begin()));
		}
		REQUIRE(got.world_matrices.size() == wanted.world_matrices.size());
		float worst = 0.f;
		for (std::size_t i = 0; i < got.world_matrices.size(); ++i) {
			for (int c = 0; c < 4; ++c) {
				for (int r = 0; r < 4; ++r) {
					const float x = got.world_matrices[i][c][r];
					const float y = wanted.world_matrices[i][c][r];
					worst = std::max(worst, std::abs(x - y) / std::max(1.f, std::abs(y)));
				}
			}
		}
		CHECK(worst <= 1e-5f);
	}

	vfx::EffectInstance make_instance(const std::shared_ptr<mdx::MDX>& model, const vfx::Effect& effect) {
		auto created = vfx::EffectInstance::create(model, effect);
		REQUIRE(created.has_value());
		return std::move(*created);
	}

	vfx::EffectInstance sought(const std::shared_ptr<mdx::MDX>& model, const vfx::Effect& effect, const double t) {
		vfx::EffectInstance instance = make_instance(model, effect);
		REQUIRE(instance.seek(t));
		return instance;
	}

	std::size_t alive(const SkeletalModelInstance& skeleton) {
		std::size_t count = 0;
		for (const EmitterPool& pool : skeleton.particles.pools) {
			count += pool.alive_count;
		}
		return count;
	}

	struct Scratch {
		fs::path root = fs::temp_directory_path() / "hivewe_vfx_effect_instance_test";
		Scratch() {
			std::error_code ec;
			fs::remove_all(root, ec);
			fs::create_directories(root);
		}
		~Scratch() {
			std::error_code ec;
			fs::remove_all(root, ec);
		}
		Scratch(const Scratch&) = delete;
		Scratch& operator=(const Scratch&) = delete;
	};

	std::vector<std::uint8_t> fixture_mdx_bytes() {
		auto parsed = mdx::MDX::from_mdl(read_text_file(fs::path(MDL_FIXTURES_DIR) / "minimal_v800.mdl"));
		REQUIRE(parsed.has_value());
		const auto buffer = parsed.value().to_mdx(parsed.value().version).buffer;
		return std::vector<std::uint8_t>(buffer.begin(), buffer.end());
	}

	std::string utf8(const fs::path& path) {
		const std::u8string text = path.u8string();
		return std::string(text.begin(), text.end());
	}
}

TEST_CASE("vfx instance: a seek gives the state of plain forward play") {
	struct Case {
		std::string name;
		Options options;
	};
	const std::vector<Case> cases {
		{ "continuous", {} },
		{ "squirt on a looping sequence", { .squirt = true } },
		{ "global-sequence emitter and node tracks", { .global_sequences = true } },
		{ "model space", { .model_space = true } },
		{ "track without interpolation keyed on a step", { .none_key_on_step = true } },
		{ "two emitters under a chain of animated bones", { .bones = 3, .emitters = 2, .squirt = true } },
	};
	for (const Case& c : cases) {
		CAPTURE(c.name);
		const auto model = make_model(c.options);
		const vfx::Effect effect = make_effect();
		for (const double t : { 0.0, 0.5, 1.0, 2.0, 30.0 }) {
			CAPTURE(t);
			const vfx::EffectInstance instance = sought(model, effect, t);
			check_same(instance.skeleton(), reference_at(model, effect, t));
			if (t >= 2.0) {
				CHECK(instance.stats().emitter_steps > 0);
				CHECK(alive(instance.skeleton()) > 0);
			}
		}
	}

	// A lone squirt key in Stand (1000-2000, looping): a seek into a later loop shows no new burst, as forward play.
	const auto lone = make_model({ .squirt = true });
	lone->emitters2.front().KP2E.tracks = { { 1250, 30.f, 30.f, 30.f } };
	const vfx::Effect looping = make_effect();
	for (const auto& [t, wanted] : { std::pair { 0.6, 0 }, std::pair { 1.0, 30 }, std::pair { 2.0, 0 }, std::pair { 4.0, 0 } }) {
		CAPTURE(t);
		const vfx::EffectInstance instance = sought(lone, looping, t);
		check_same(instance.skeleton(), reference_at(lone, looping, t));
		CHECK(alive(instance.skeleton()) == static_cast<std::size_t>(wanted));
	}

	// A delay, and the death and lingering phases (remove at 1.5 s: Death 1.5-2.3 s, particles until 3.2 s at most).
	const auto model = make_model({ .squirt = true });
	vfx::Effect delayed = make_effect();
	delayed.delay = 0.25;
	delayed.remove_at = 40.0;
	check_same(sought(model, delayed, 2.0).skeleton(), reference_at(model, delayed, 2.0));
	CHECK(sought(model, delayed, 0.2).phase() == vfx::Phase::waiting);

	// Continuous emission: a squirt emitter has no key change late enough in Death to leave particles lingering.
	const auto steady = make_model();
	const vfx::Effect ending = make_effect(1.5);
	for (const auto& [t, phase] : { std::pair { 2.0, vfx::Phase::dying }, std::pair { 2.5, vfx::Phase::lingering } }) {
		CAPTURE(t);
		const vfx::EffectInstance instance = sought(steady, ending, t);
		CHECK(instance.phase() == phase);
		CHECK(instance.alive_particles() > 0);
		CHECK(instance.particles_visible());
		CHECK(instance.meshes_visible() == (phase == vfx::Phase::dying));
		CHECK(instance.stats().emitter_steps > 0);
		check_same(instance.skeleton(), reference_at(steady, ending, t));
	}
	// The squirt model too, whatever it still holds by then.
	for (const double t : { 2.0, 2.5 }) {
		CAPTURE(t);
		check_same(sought(model, ending, t).skeleton(), reference_at(model, ending, t));
	}
	// A seek past the end does not simulate, so there is no forward play to compare it with.
	const vfx::EffectInstance squirt_after = sought(model, ending, 3.3);
	CHECK(squirt_after.phase() == vfx::Phase::gone);
	CHECK_FALSE(squirt_after.particles_visible());
	const vfx::EffectInstance after = sought(steady, ending, 3.3);
	CHECK(after.phase() == vfx::Phase::gone);
	CHECK(after.alive_particles() == 0);
	CHECK_FALSE(after.particles_visible());
}

TEST_CASE("vfx instance: the order and budget of seeks do not change the state") {
	const auto model = make_model({ .squirt = true });
	const vfx::Effect effect = make_effect();

	vfx::EffectInstance back = make_instance(model, effect);
	REQUIRE(back.seek(2.0));
	REQUIRE(back.seek(1.0));
	CHECK(back.stats().resets == 1);
	check_same(back.skeleton(), sought(model, effect, 1.0).skeleton());

	vfx::EffectInstance forward = make_instance(model, effect);
	for (int i = 0; i <= 40; ++i) {
		REQUIRE(forward.seek(1.0 + 0.05 * i));
	}
	CHECK(forward.stats().resets == 0);
	check_same(forward.skeleton(), sought(model, effect, 3.0).skeleton());

	vfx::EffectInstance budgeted = make_instance(model, effect);
	int calls = 1;
	while (!budgeted.seek(30.0, 7)) {
		++calls;
		REQUIRE(calls < 10'000);
	}
	CHECK(calls > 100);
	CHECK(budgeted.stats().full_steps + budgeted.stats().emitter_steps == 1801);
	CHECK(budgeted.stats().resets == 0);
	check_same(budgeted.skeleton(), sought(model, effect, 30.0).skeleton());
	CHECK_FALSE(make_instance(model, effect).seek(30.0, 0));

	// A target inside the first window, where no step is emitter-only: a budgeted seek, the same time again and a later time all
	// go on from where the instance is.
	vfx::EffectInstance early = make_instance(model, effect);
	int early_calls = 1;
	while (!early.seek(0.5, 7)) {
		++early_calls;
		REQUIRE(early_calls < 100);
	}
	REQUIRE(early.seek(0.5));
	REQUIRE(early.seek(0.6));
	CHECK(early.stats().resets == 0);
	CHECK(early.stats().full_steps == 37);
	CHECK(early.stats().emitter_steps == 0);
	check_same(early.skeleton(), reference_at(model, effect, 0.6));

	// Stopped among the full steps before 1800 (window 51: steps 1749 on are full), then a target that is still ahead but needs
	// steps 1729 on full: going on from 1759 would leave 1729-1748 emitter-only, so the instance starts again.
	vfx::EffectInstance moved = make_instance(model, effect);
	CHECK_FALSE(moved.seek(30.0, 1760));
	const double nearer = 1780.0 / 60.0;
	REQUIRE(moved.seek(nearer));
	CHECK(moved.stats().resets == 1);
	check_same(moved.skeleton(), sought(model, effect, nearer).skeleton());
	check_same(moved.skeleton(), reference_at(model, effect, nearer));

	// A target ahead whose window starts after the emitter-only steps already done goes on without a restart.
	vfx::EffectInstance onward = make_instance(model, effect);
	CHECK_FALSE(onward.seek(30.0, 1000));
	REQUIRE(onward.seek(25.0));
	CHECK(onward.stats().resets == 0);
	check_same(onward.skeleton(), reference_at(model, effect, 25.0));
}

TEST_CASE("vfx instance: seed, placement, speed and the global clock") {
	const auto model = make_model({ .gravity = 0.f });
	vfx::Effect plain;
	plain.id = 3;
	plain.end = vfx::EndMode::remove_at;
	plain.remove_at = 40.0;

	const vfx::EffectInstance a = sought(model, plain, 3.0);
	check_same(sought(model, plain, 3.0).skeleton(), a.skeleton());
	vfx::Effect other = plain;
	other.id = 4;
	const vfx::EffectInstance b = sought(model, other, 3.0);
	CHECK(b.skeleton().particles.pools[0].rng_state != a.skeleton().particles.pools[0].rng_state);
	CHECK(b.skeleton().particles.pools[0].positions[0] != a.skeleton().particles.pools[0].positions[0]);

	const glm::vec3 offset(100.f, -200.f, 300.f);
	vfx::Effect moved = plain;
	moved.offset_x = offset.x;
	moved.offset_y = offset.y;
	moved.height = offset.z;
	vfx::Effect pitched = plain;
	pitched.pitch = 90.f;
	const glm::quat pitch = glm::angleAxis(glm::half_pi<float>(), glm::vec3(0.f, 1.f, 0.f));
	const vfx::EffectInstance m = sought(model, moved, 3.0);
	const vfx::EffectInstance p = sought(model, pitched, 3.0);
	const EmitterPool& base = a.skeleton().particles.pools[0];
	REQUIRE(base.alive_count > 0);
	REQUIRE(m.skeleton().particles.pools[0].alive_count == base.alive_count);
	REQUIRE(p.skeleton().particles.pools[0].alive_count == base.alive_count);
	for (std::size_t i = 0; i < base.alive_count; ++i) {
		CHECK(glm::length(m.skeleton().particles.pools[0].positions[i] - (base.positions[i] + offset)) < 1e-2f);
		CHECK(glm::length(p.skeleton().particles.pools[0].positions[i] - pitch * base.positions[i]) < 1e-2f);
	}

	// Speed 2 plays the frames twice as fast; the particles keep real time (vfx::speed_scales_particles is false). The flipped switch
	// cannot be tested: it is a constant.
	const auto steady = make_model({ .emitter_tracks = false });
	vfx::Effect stand = plain;
	stand.animation = "Stand";
	vfx::Effect fast = stand;
	fast.speed = 2.f;
	const vfx::EffectInstance slow_instance = sought(steady, stand, 0.4);
	const vfx::EffectInstance fast_instance = sought(steady, fast, 0.4);
	CHECK(slow_instance.skeleton().current_frame == 1400);
	CHECK(fast_instance.skeleton().current_frame == 1800);
	const EmitterPool& slow_pool = slow_instance.skeleton().particles.pools[0];
	const EmitterPool& fast_pool = fast_instance.skeleton().particles.pools[0];
	REQUIRE(slow_pool.alive_count > 0);
	CHECK(slow_pool.alive_count == fast_pool.alive_count);
	CHECK(slow_pool.rng_state == fast_pool.rng_state);
	CHECK(std::equal(slow_pool.ages.begin(), slow_pool.ages.begin() + slow_pool.alive_count, fast_pool.ages.begin()));
	CHECK(!vfx::speed_scales_particles);

	// The global clock is (t - delay) * speed, on the step grid.
	vfx::Effect clock = plain;
	clock.delay = 0.25;
	clock.speed = 2.f;
	const vfx::EffectInstance timed = sought(model, clock, 2.3);
	const double steps = std::floor((2.3 - 0.25) / h + 1e-6);
	const auto wanted = static_cast<long long>(std::floor(steps * h * 2.0 * 1000.0 + 1e-6));
	REQUIRE(timed.skeleton().global_time_ms.has_value());
	CHECK(std::llabs(*timed.skeleton().global_time_ms - wanted) <= 1);
	CHECK(std::llabs(*timed.skeleton().global_time_ms - 4100) <= 34);
}

TEST_CASE("vfx instance: the cost of a seek is bounded") {
	// Particles live 1 s: a seek to 600 s poses nodes only in the last 64 steps and its own.
	const auto lasting = make_model({ .life = 1.f });
	vfx::EffectInstance far = make_instance(lasting, make_effect(600.0));
	REQUIRE(far.seek(600.0));
	CHECK(far.stats().full_steps <= 65);
	CHECK(far.stats().full_steps + far.stats().emitter_steps == 36001);
	CHECK(far.phase() == vfx::Phase::dying);

	// Without particles: straight to the target, whatever the time.
	const auto meshes_only = make_model({ .emitters = 0 });
	vfx::EffectInstance jump = make_instance(meshes_only, make_effect(600.0));
	REQUIRE(jump.seek(600.0));
	CHECK(jump.stats().full_steps == 1);
	CHECK(jump.stats().emitter_steps == 0);
	REQUIRE(jump.seek(300.0));
	CHECK(jump.stats().full_steps == 2);
	CHECK(jump.stats().resets == 0);
	REQUIRE(jump.seek(300.0));
	CHECK(jump.stats().full_steps == 2);
	CHECK(jump.meshes_visible());

	// Past the end: no step at all.
	const auto model = make_model();
	vfx::Effect short_lived = make_effect(1.0);
	vfx::EffectInstance gone = make_instance(model, short_lived);
	REQUIRE(gone.seek(500.0));
	CHECK(gone.phase() == vfx::Phase::gone);
	CHECK(gone.stats().full_steps + gone.stats().emitter_steps == 0);
	REQUIRE(gone.seek(1.0));
	REQUIRE(gone.alive_particles() > 0);
	const std::size_t steps_before = gone.stats().full_steps + gone.stats().emitter_steps;
	REQUIRE(gone.seek(1e300));
	CHECK(gone.phase() == vfx::Phase::gone);
	CHECK(gone.alive_particles() == 0);
	CHECK(gone.stats().full_steps + gone.stats().emitter_steps == steps_before);
	CHECK_FALSE(gone.meshes_visible());

	// The logged worst case: 200 nodes, 4 emitters, about 500 live particles, to 600 s.
	const auto big = make_model({ .bones = 196, .emitters = 4, .emitter_tracks = false, .life = 2.f, .rate = 62.5f });
	vfx::EffectInstance heavy = make_instance(big, make_effect(600.0));
	const auto started = std::chrono::steady_clock::now();
	REQUIRE(heavy.seek(600.0));
	const auto elapsed = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
	MESSAGE(std::format(
		"seek to 600 s, 200 nodes, 4 emitters, {} live particles: {:.1f} ms, {} full and {} emitter-only steps",
		heavy.alive_particles(),
		elapsed,
		heavy.stats().full_steps,
		heavy.stats().emitter_steps
	));
	CHECK(heavy.alive_particles() > 400);
	CHECK(heavy.stats().full_steps <= 126);
	CHECK(elapsed < 10'000.0);
}

TEST_CASE("vfx instance: only simulation fields start the simulation again") {
	const auto model = make_model({ .squirt = true });
	const vfx::Effect effect = make_effect();
	vfx::EffectInstance instance = make_instance(model, effect);
	REQUIRE(instance.seek(2.0));
	const std::size_t steps = instance.stats().full_steps + instance.stats().emitter_steps;

	std::vector<std::pair<std::string, std::function<void(vfx::Effect&)>>> looks {
		{ "tint", [](vfx::Effect& e) { e.tint = { 255, 0, 10 }; } },
		{ "opacity", [](vfx::Effect& e) { e.opacity = 0.5f; } },
		{ "hidden", [](vfx::Effect& e) { e.hidden = true; } },
		{ "model", [](vfx::Effect& e) { e.model.path = "other.mdx"; } },
	};
	vfx::Effect changed = effect;
	for (const auto& [name, change] : looks) {
		CAPTURE(name);
		change(changed);
		instance.set_effect(changed);
		CHECK(instance.stats().resets == 0);
		REQUIRE(instance.seek(2.0));
		CHECK(instance.stats().full_steps + instance.stats().emitter_steps == steps);
	}
	CHECK(instance.mesh_tint() == glm::vec4(1.f, 0.f, 10.f / 255.f, 0.5f));
	CHECK(instance.skeleton().particle_tint == glm::vec4(1.f));
	check_same(instance.skeleton(), reference_at(model, effect, 2.0));

	const std::vector<std::pair<std::string, std::function<void(vfx::Effect&)>>> simulation {
		{ "delay", [](vfx::Effect& e) { e.delay = 0.5; } },
		{ "offset x", [](vfx::Effect& e) { e.offset_x = 1.f; } },
		{ "offset y", [](vfx::Effect& e) { e.offset_y = 1.f; } },
		{ "height", [](vfx::Effect& e) { e.height = 1.f; } },
		{ "scale", [](vfx::Effect& e) { e.scale = 2.f; } },
		{ "facing", [](vfx::Effect& e) { e.facing = 90.f; } },
		{ "pitch", [](vfx::Effect& e) { e.pitch = 45.f; } },
		{ "roll", [](vfx::Effect& e) { e.roll = 45.f; } },
		{ "animation", [](vfx::Effect& e) { e.animation = "Stand"; } },
		{ "speed", [](vfx::Effect& e) { e.speed = 2.f; } },
		{ "end", [](vfx::Effect& e) { e.end = vfx::EndMode::after_animation; } },
		{ "remove at", [](vfx::Effect& e) { e.remove_at = 20.0; } },
		{ "id", [](vfx::Effect& e) { e.id = 99; } },
	};
	std::size_t resets = 0;
	for (const auto& [name, change] : simulation) {
		CAPTURE(name);
		change(changed);
		instance.set_effect(changed);
		CHECK(instance.stats().resets == ++resets);
		REQUIRE(instance.seek(2.0));
		check_same(instance.skeleton(), reference_at(model, changed, 2.0));
	}
	// The same values again: nothing to start again.
	instance.set_effect(changed);
	CHECK(instance.stats().resets == resets);

	// Turning the camera re-poses the nodes and leaves the particles alone.
	const auto pools = instance.skeleton().particles.pools;
	instance.set_camera_basis(camera_basis_from_direction(glm::vec3(0.f, 1.f, -1.f)));
	CHECK(instance.skeleton().camera_basis.has_value());
	for (std::size_t e = 0; e < pools.size(); ++e) {
		const EmitterPool& now = instance.skeleton().particles.pools[e];
		CHECK(now.alive_count == pools[e].alive_count);
		CHECK(now.rng_state == pools[e].rng_state);
		CHECK(std::equal(now.positions.begin(), now.positions.begin() + now.alive_count, pools[e].positions.begin()));
	}
	CHECK(instance.stats().resets == resets);
}

TEST_CASE("vfx instance: hostile models are refused or played without a crash") {
	SUBCASE("no sequences, as read from MDL") {
		const auto model = make_model();
		model->sequences.clear();
		vfx::EffectInstance instance = make_instance(model, make_effect(600.0));
		REQUIRE(instance.seek(5.0));
		CHECK(instance.alive_particles() == 0);
		CHECK(instance.stats().full_steps == 1);
		CHECK(instance.stats().emitter_steps == 0);
		CHECK(instance.timing().initial == -1);
		CHECK(instance.skeleton().world_matrices[0] == glm::mat4(1.f));
		instance.set_camera_basis(glm::mat3(1.f));
		CHECK(instance.seek(1e9));
	}
	SUBCASE("a life span that is not a number") {
		const auto model = make_model({ .life = std::numeric_limits<float>::quiet_NaN() });
		CHECK(vfx::model_timing(*model).longest_particle_life == 0.0);
		vfx::EffectInstance instance = make_instance(model, make_effect(600.0));
		REQUIRE(instance.seek(30.0));
		CHECK(instance.alive_particles() == 0);
		CHECK(instance.stats().full_steps == 1);
	}
	SUBCASE("a life span of 1000 s: every step is full and the seek still ends") {
		const auto model = make_model({ .emitter_tracks = false, .life = 1000.f, .rate = 1.f });
		vfx::EffectInstance instance = make_instance(model, make_effect(600.0));
		REQUIRE(instance.seek(600.0));
		CHECK(instance.stats().full_steps == 36001);
		CHECK(instance.stats().emitter_steps == 0);
		CHECK(instance.timing().gone - instance.timing().animation_end <= 5.0);
	}
	SUBCASE("pools over the cap are refused before anything is allocated") {
		// 2500 emitters just under render_problem's own limit each: about 2.5 billion slots, some 90 GB if they were allocated.
		const auto model = make_model({ .emitters = 2500, .emitter_tracks = false, .life = 1.f, .rate = 869'000.f });
		const auto started = std::chrono::steady_clock::now();
		const auto refused = vfx::EffectInstance::create(model, make_effect());
		REQUIRE_FALSE(refused.has_value());
		CHECK(refused.error().contains("2000000"));
		CHECK(model.use_count() == 1);
		CHECK(std::chrono::steady_clock::now() - started < std::chrono::seconds(5));

		// Just at the cap is accepted.
		const auto fits = make_model({ .emitters = 2, .emitter_tracks = false, .life = 1.f, .rate = 869'000.f });
		CHECK(vfx::EffectInstance::create(fits, make_effect()).has_value());
	}
	SUBCASE("a model render_problem refuses") {
		const auto model = make_model();
		model->pivots.pop_back();
		const auto refused = vfx::EffectInstance::create(model, make_effect());
		REQUIRE_FALSE(refused.has_value());
		CHECK(refused.error().contains("damaged"));
		CHECK(model.use_count() == 1);
		CHECK_FALSE(vfx::EffectInstance::create(nullptr, make_effect()).has_value());
	}
	SUBCASE("emission rate 0") {
		const auto model = make_model({ .emitter_tracks = false, .rate = 0.f });
		vfx::EffectInstance instance = make_instance(model, make_effect());
		REQUIRE(instance.seek(10.0));
		CHECK(instance.alive_particles() == 0);
		CHECK(instance.stats().emitter_steps == 0);
	}
	SUBCASE("a sequence that ends before it starts, and one of 49 days") {
		const auto model = make_model();
		model->sequences[0].end_frame = 0;
		model->sequences[0].start_frame = 400;
		model->sequences[1].end_frame = std::numeric_limits<std::uint32_t>::max();
		// Birth has no length, so Stand follows at once.
		vfx::EffectInstance instance = make_instance(model, make_effect());
		REQUIRE(instance.seek(0.0));
		CHECK(instance.timing().initial == 0);
		CHECK(instance.skeleton().sequence_index == 1);
		REQUIRE(instance.seek(1.0));

		// One pass of Stand outlasts the composition: a seek past its end holds the state at the end.
		vfx::Effect endless = make_effect();
		endless.animation = "Stand";
		endless.end = vfx::EndMode::after_animation;
		vfx::EffectInstance held = make_instance(model, endless);
		REQUIRE(held.seek(1e5));
		CHECK(held.phase() == vfx::Phase::alive);
		CHECK(held.stats().full_steps + held.stats().emitter_steps == 36001);
		CHECK(held.skeleton().current_frame == 601000);
	}
	SUBCASE("times that are not numbers") {
		const auto model = make_model();
		vfx::EffectInstance instance = make_instance(model, make_effect());
		REQUIRE(instance.seek(std::numeric_limits<double>::quiet_NaN()));
		CHECK(instance.phase() == vfx::Phase::waiting);
		REQUIRE(instance.seek(-std::numeric_limits<double>::infinity()));
		CHECK(instance.phase() == vfx::Phase::waiting);
		REQUIRE(instance.seek(std::numeric_limits<double>::infinity()));
		CHECK(instance.phase() == vfx::Phase::gone);
	}
	SUBCASE("effect values out of range are sanitised") {
		const auto model = make_model();
		vfx::Effect effect = make_effect();
		effect.scale = std::numeric_limits<float>::infinity();
		effect.facing = std::numeric_limits<float>::quiet_NaN();
		effect.speed = 1e9f;
		vfx::EffectInstance instance = make_instance(model, effect);
		CHECK(instance.effect().scale == 1.f);
		CHECK(instance.effect().facing == 0.f);
		CHECK(instance.effect().speed == vfx::max_speed);
		REQUIRE(instance.seek(2.0));
		CHECK(std::isfinite(instance.skeleton().world_matrices[0][3][0]));
	}
}

TEST_CASE("vfx instance: effect models load from packs, and bad references give a reason") {
	const Scratch scratch;
	const std::vector<std::uint8_t> model_bytes = fixture_mdx_bytes();
	const fs::path pack = scratch.root / "Fire Pack.wmpack";
	wmpack_build::write_bytes(
		pack,
		wmpack_build::build({
			wmpack_build::model_item("Fx.mdx", model_bytes),
			wmpack_build::blp_item("Fx.blp", wmpack_build::bytes_of("x")),
		})
	);
	const auto ref = [](const vfx::Source source, const std::string& path) {
		return vfx::ModelRef { source, path };
	};

	std::weak_ptr<mdx::MDX> watched;
	{
		auto loaded = vfx::load_effect_model(ref(vfx::Source::pack, utf8(pack / "Fx.mdx")));
		REQUIRE(loaded.has_value());
		REQUIRE(loaded->mdx);
		const auto texture = loaded->textures.find("Fx.blp");
		REQUIRE(texture.has_value());
		CHECK(texture->pack != nullptr);
		CHECK(vfx::load_effect_model(ref(vfx::Source::pack, utf8(pack / "Fx.mdl"))).has_value());

		watched = loaded->mdx;
		vfx::EffectInstance instance = make_instance(loaded->mdx, make_effect());
		loaded->mdx.reset();
		REQUIRE(instance.seek(1.0));

		// The pack is gone: the instance still plays what it read, a new load says why it cannot.
		fs::remove(pack);
		REQUIRE(instance.seek(2.0));
		const auto again = vfx::load_effect_model(ref(vfx::Source::pack, utf8(pack / "Fx.mdx")));
		REQUIRE_FALSE(again.has_value());
		CHECK(!again.error().empty());
		CHECK_FALSE(watched.expired());
	}
	// Destroying the instance frees the model.
	CHECK(watched.expired());

	wmpack_build::write_bytes(pack, wmpack_build::build({ wmpack_build::model_item("Fx.mdx", model_bytes) }));
	const auto missing = vfx::load_effect_model(ref(vfx::Source::pack, utf8(pack / "None.mdx")));
	REQUIRE_FALSE(missing.has_value());
	CHECK(missing.error().contains("not in"));

	const fs::path cut = scratch.root / "cut.wmpack";
	fs::copy_file(pack, cut);
	fs::resize_file(cut, fs::file_size(cut) / 2);
	const auto damaged = vfx::load_effect_model(ref(vfx::Source::pack, utf8(cut / "Fx.mdx")));
	REQUIRE_FALSE(damaged.has_value());
	CHECK(!damaged.error().empty());

	const auto relative_pack = vfx::load_effect_model(ref(vfx::Source::pack, "Fire Pack.wmpack/Fx.mdx"));
	REQUIRE_FALSE(relative_pack.has_value());
	CHECK(relative_pack.error().contains("absolute"));
	const auto no_pack = vfx::load_effect_model(ref(vfx::Source::pack, utf8(scratch.root / "Fx.mdx")));
	REQUIRE_FALSE(no_pack.has_value());
	CHECK(no_pack.error().contains("not inside"));
	const auto bare_pack = vfx::load_effect_model(ref(vfx::Source::pack, utf8(pack)));
	CHECK_FALSE(bare_pack.has_value());

	for (const vfx::Source source : { vfx::Source::game, vfx::Source::map }) {
		const auto absolute = vfx::load_effect_model(ref(source, utf8(pack / "Fx.mdx")));
		REQUIRE_FALSE(absolute.has_value());
		CHECK(absolute.error().contains("relative"));
		const auto rooted = vfx::load_effect_model(ref(source, "\\Abilities\\Fx.mdx"));
		REQUIRE_FALSE(rooted.has_value());
		CHECK(rooted.error().contains("relative"));
		const auto empty = vfx::load_effect_model(ref(source, ""));
		REQUIRE_FALSE(empty.has_value());
		CHECK(empty.error() == "No model is chosen.");
	}
	CHECK_FALSE(vfx::load_effect_model(ref(vfx::Source::pack, "")).has_value());
}

// The effect loader hands user files to the parser and then to the skeleton and the particles: damaged models must be refused or
// played, never crash, hang or run unbounded. (The mesh upload needs GL; render_problem is what guards it, checked in
// model_folder_test.cpp.)
TEST_CASE("vfx instance: damaged models from packs are refused or played, never a crash") {
	const Scratch scratch;
	const std::vector<std::uint8_t> good = fixture_mdx_bytes();
	const auto started = std::chrono::steady_clock::now();
	std::size_t variants = 0;
	std::size_t refused = 0;
	std::size_t played = 0;

	const auto play = [&](const std::span<const std::uint8_t> bytes) {
		++variants;
		std::shared_ptr<mdx::MDX> model;
		try {
			BinaryReader reader(std::vector<u8, default_init_allocator<u8>>(bytes.begin(), bytes.end()));
			auto parsed = parse_drawable_mdx(reader);
			if (parsed) {
				model = std::move(*parsed);
			}
		} catch (const std::exception&) {
		}
		// Every 64th variant also through a pack file and the effect loader, which must agree.
		if (variants % 64 == 0) {
			const fs::path file = scratch.root / std::format("v{}.wmpack", variants);
			wmpack_build::write_bytes(
				file,
				wmpack_build::build({ wmpack_build::model_item("Fx.mdx", std::vector<std::uint8_t>(bytes.begin(), bytes.end())) })
			);
			std::expected<LoadedModel, std::string> loaded = std::unexpected(std::string());
			CHECK_NOTHROW(loaded = vfx::load_effect_model({ vfx::Source::pack, utf8(file / "Fx.mdx") }));
			CHECK(loaded.has_value() == (model != nullptr));
			CHECK((loaded.has_value() || !loaded.error().empty()));
		}
		if (!model) {
			++refused;
			return;
		}
		std::expected<vfx::EffectInstance, std::string> instance = std::unexpected(std::string());
		CHECK_NOTHROW(instance = vfx::EffectInstance::create(model, make_effect()));
		if (!instance) {
			CHECK(!instance.error().empty());
			++refused;
			return;
		}
		++played;
		for (const double t : { 0.5, 2.0, 0.1, 600.0 }) {
			// A budget keeps a forged particle life from making this test slow; the steps are bounded either way.
			instance->seek(t, 4000);
			CHECK(instance->alive_particles() <= vfx::max_particle_capacity);
		}
	};

	play(good);
	REQUIRE(played == 1);
	for (std::size_t length = 0; length < good.size(); ++length) {
		play(std::span(good).first(length));
	}
	std::vector<std::uint8_t> damaged = good;
	for (std::size_t i = 0; i < good.size(); ++i) {
		damaged[i] = static_cast<std::uint8_t>(good[i] ^ 0xFF);
		play(damaged);
		damaged[i] = good[i];
	}
	for (std::size_t i = 0; i + 4 <= good.size(); i += 4) {
		std::fill_n(damaged.begin() + static_cast<std::ptrdiff_t>(i), 4, std::uint8_t { 0xFF });
		play(damaged);
		std::copy_n(good.begin() + static_cast<std::ptrdiff_t>(i), 4, damaged.begin() + static_cast<std::ptrdiff_t>(i));
	}
	MESSAGE(std::format("{} damaged variants: {} refused, {} played", variants, refused, played));
	CHECK(refused > 0);
	CHECK(played > 1);
	CHECK(std::chrono::steady_clock::now() - started < std::chrono::seconds(120));
}

TEST_CASE("vfx instance: every way an instance ends frees its model") {
	std::weak_ptr<mdx::MDX> first;
	std::weak_ptr<mdx::MDX> second;
	{
		auto model = make_model();
		first = model;
		std::optional<vfx::EffectInstance> slot = make_instance(model, make_effect());
		model.reset();
		REQUIRE(slot->seek(2.0));
		CHECK_FALSE(first.expired());

		// Reload: a new instance of another model in the same place.
		auto replacement = make_model({ .squirt = true });
		second = replacement;
		slot = make_instance(replacement, make_effect());
		replacement.reset();
		CHECK(first.expired());
		REQUIRE(slot->seek(2.0));

		// Removal.
		slot.reset();
		CHECK(second.expired());

		// A refused load keeps nothing.
		auto refused = make_model();
		refused->pivots.clear();
		const std::weak_ptr<mdx::MDX> watched = refused;
		CHECK_FALSE(vfx::EffectInstance::create(refused, make_effect()).has_value());
		refused.reset();
		CHECK(watched.expired());
	}
}
