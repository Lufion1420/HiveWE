export module VfxEffectInstance;

import std;
import MDX;
import ModelCatalog;
import ModelFolder;
import ParticleEmitter2Simulation;
import SkeletalModelInstance;
import VfxComposition;
import VfxPlayback;
import <glm/glm.hpp>;
import <glm/gtc/quaternion.hpp>;

namespace fs = std::filesystem;

/// One effect of a VFX Sandbox composition, played on its model: a SkeletalModelInstance placed, timed and seeded by the Effect.
///
/// Determinism. The state after a seek is a function of the effect, the model, the camera basis and the step number
/// n = floor((t - delay) / step_seconds): step 0 poses the effect at its start, step k at delay + k * step_seconds (vfx::pose), and
/// the particles are seeded with the effect id. Time is never accumulated in floating point.
///
/// Bounded seek. Only the last W steps before n are full steps (nodes posed, particles spawned where the emitters are); the steps before
/// them only run the emitter tracks and the particle counts, ages and random numbers (update_emitters_only), which come out exactly as in
/// full steps. W covers the longest particle life with 2 % and 2 steps to spare, so every particle alive at n was spawned in a full
/// step and the pools equal those of plain forward play. A model without particles jumps straight to n (one full step), and a time
/// past the end costs nothing.
///
/// Known differences from plain forward play: node, geoset animation and layer tracks restart their keyframe cursors at the first full
/// step (and on every jump of a model without particles). SkeletalModelInstance's cursors give a track without interpolation the
/// previous key's value on the one step whose frame lies exactly on a later key when they came there step by step, and that key's value
/// after a jump. That one-step difference cannot reach the particles (they are spawned W steps later), but a model without particles
/// can show it on the frame it is sought to.
///
/// Camera. Camera-facing emitter nodes spawn according to the camera basis in use while stepping. set_camera_basis re-poses the nodes
/// for the meshes but does not simulate again, so determinism holds for an equal basis only.
///
/// The instance owns no GL data: whoever draws it keeps one mesh per model and draws with skeleton().

export namespace vfx {
	inline constexpr double step_seconds = 1.0 / 60.0;
	/// Particle slots of one effect, over all its emitters
	inline constexpr std::size_t max_particle_capacity = 2'000'000;

	/// The sequences and the longest particle life of a model. Only emitters that can hold particles count (a life span that is not a
	/// positive finite number, or a pool of 0 slots, never draws anything).
	ModelTiming model_timing(const mdx::MDX& model);

	/// Facing about Z, then pitch about Y, then roll about X (WarMash's order, not checked against Warcraft III). Degrees; a value that
	/// is not finite counts as 0.
	glm::quat effect_rotation(const Effect& effect);

	/// Reads the model of an effect. Game and map models take a relative path (a .mdl name is read as .mdx), a pack model the absolute
	/// "<pack>.wmpack\<entry>" path. Map and game paths both go through the Hierarchy's order, so a map file that overrides a stock path
	/// is what loads for either source. Safe on a worker thread. Never throws.
	std::expected<LoadedModel, std::string> load_effect_model(const ModelRef& reference);

	class EffectInstance {
	  public:
		struct Stats {
			std::size_t full_steps = 0;
			std::size_t emitter_steps = 0;
			std::size_t resets = 0;
		};

		/// Refuses a model the renderers cannot draw safely (MDX::render_problem) and one whose particle pools would together hold more
		/// than max_particle_capacity slots, both before anything is allocated for the instance. Never throws.
		static std::expected<EffectInstance, std::string> create(std::shared_ptr<mdx::MDX> model, const Effect& effect);

		/// The same effect changed. Its model reference is not looked at: another model needs a new instance. Only a change of the
		/// delay, place, scale, angles, animation, speed, end, remove time or id starts the simulation again; tint, opacity and hidden
		/// do not.
		void set_effect(const Effect& effect);

		/// Stores the basis for the next steps and turns the camera-facing nodes of the current pose to it. Particles are not touched.
		void set_camera_basis(const glm::mat3& basis);

		/// Brings the effect to `composition_time`. With `max_steps` it stops after that many steps and returns false; the next call
		/// goes on from there. While it returns false the pose is mid-way.
		bool seek(double composition_time, std::size_t max_steps = std::numeric_limits<std::size_t>::max());

		const SkeletalModelInstance& skeleton() const {
			return instance;
		}
		const Effect& effect() const {
			return current;
		}
		Phase phase() const {
			return reported_phase;
		}
		const Timing& timing() const {
			return plan;
		}
		bool meshes_visible() const {
			return current_step >= 0 && pose_now.meshes_visible && (reported_phase == Phase::alive || reported_phase == Phase::dying);
		}
		bool particles_visible() const {
			return current_step >= 0
				&& (reported_phase == Phase::alive || reported_phase == Phase::dying || reported_phase == Phase::lingering);
		}
		/// Colour and alpha for the mesh passes: tint / 255 and opacity
		glm::vec4 mesh_tint() const;
		std::size_t alive_particles() const;
		const Stats& stats() const {
			return counters;
		}

	  private:
		EffectInstance(const std::shared_ptr<mdx::MDX>& model, const Effect& effect);

		/// Placement, timing and seek window from `current`
		void configure();
		/// Back to the state before step 0: empty pools seeded with the id, the initial sequence started.
		void restart();
		/// restart() unless the state is already that one, counted.
		void ensure_fresh();
		void step(std::int64_t k, bool full);
		int frame_of(int sequence, double offset) const;

		Effect current;
		ModelTiming sequences_timing;
		Timing plan;
		SkeletalModelInstance instance;

		double particle_dt = step_seconds;
		/// Full steps before the target, see the header comment
		std::int64_t window = 0;
		/// The model has sequences and an emitter with particle slots
		bool simulates_particles = false;

		/// The last step done, -1 for none
		std::int64_t current_step = -1;
		/// The last step done as an emitter-only step, -1 for none
		std::int64_t emitter_only_through = -1;
		/// The state is that of restart()
		bool fresh = true;
		std::uint64_t last_play = 0;
		Pose pose_now;
		Phase reported_phase = Phase::waiting;
		Stats counters;
	};
} // namespace vfx

namespace vfx {
	/// Times this close to the start or a step count as on it (as in VfxPlayback).
	constexpr double start_tolerance = 1e-9;
	/// Absorbs rounding when a time is cut to whole steps or milliseconds.
	constexpr double step_rounding = 1e-6;
	/// The 2 % of the window: float drift of particle ages over a long seek.
	constexpr double window_margin = 1.02;
	constexpr std::int64_t window_extra_steps = 2;
	/// More steps than any seek within max_time takes; keeps a forged life span from overflowing the window.
	constexpr double max_window = 1e9;

	/// The life of the particles of one emitter, or 0 if it never holds any.
	double particle_life(const mdx::ParticleEmitter2& emitter, const mdx::MDX& model) {
		const double life = emitter.life_span;
		if (!std::isfinite(life) || life <= 0.0 || ParticleEmitter2Simulation::capacity(emitter, model) == 0) {
			return 0.0;
		}
		return life;
	}

	float finite_or_zero(const float value) {
		return std::isfinite(value) ? value : 0.f;
	}

	bool ends_with_mdl(const std::string_view path) {
		if (path.size() < 4) {
			return false;
		}
		const std::string_view tail = path.substr(path.size() - 4);
		return tail[0] == '.' && (tail[1] | 0x20) == 'm' && (tail[2] | 0x20) == 'd' && (tail[3] | 0x20) == 'l';
	}

	bool same_simulation(const Effect& a, const Effect& b) {
		return a.id == b.id && a.delay == b.delay && a.offset_x == b.offset_x && a.offset_y == b.offset_y && a.height == b.height
			&& a.scale == b.scale && a.facing == b.facing && a.pitch == b.pitch && a.roll == b.roll && a.animation == b.animation
			&& a.speed == b.speed && a.end == b.end && a.remove_at == b.remove_at;
	}
} // namespace vfx

export namespace vfx {
	ModelTiming model_timing(const mdx::MDX& model) {
		ModelTiming result;
		result.sequences.reserve(model.sequences.size());
		for (const mdx::Sequence& sequence : model.sequences) {
			const double length = sequence.end_frame > sequence.start_frame
				? (static_cast<double>(sequence.end_frame) - static_cast<double>(sequence.start_frame)) / 1000.0
				: 0.0;
			result.sequences.push_back({ sequence.name, length, sequence.flags == mdx::Sequence::looping, sequence.rarity });
		}
		for (const mdx::ParticleEmitter2& emitter : model.emitters2) {
			result.longest_particle_life = std::max(result.longest_particle_life, particle_life(emitter, model));
		}
		return result;
	}

	glm::quat effect_rotation(const Effect& effect) {
		const glm::quat facing = glm::angleAxis(glm::radians(finite_or_zero(effect.facing)), glm::vec3(0.f, 0.f, 1.f));
		const glm::quat pitch = glm::angleAxis(glm::radians(finite_or_zero(effect.pitch)), glm::vec3(0.f, 1.f, 0.f));
		const glm::quat roll = glm::angleAxis(glm::radians(finite_or_zero(effect.roll)), glm::vec3(1.f, 0.f, 0.f));
		return facing * pitch * roll;
	}

	std::expected<LoadedModel, std::string> load_effect_model(const ModelRef& reference) {
		try {
			if (reference.path.empty()) {
				return std::unexpected("No model is chosen.");
			}
			if (reference.source == Source::pack) {
				const fs::path path = path_from_utf8(reference.path);
				if (!path.is_absolute()) {
					return std::unexpected(std::format("{}: a pack model needs the absolute path of its pack.", reference.path));
				}
				const auto in_pack = parse_pack_path(path);
				if (!in_pack) {
					return std::unexpected(std::format("{}: {}", reference.path, in_pack.error()));
				}
				if (!in_pack->has_value()) {
					return std::unexpected(std::format("{} is not inside an effect pack.", reference.path));
				}
				return load_browser_model(path);
			}

			std::string name = reference.path;
			if (ends_with_mdl(name)) {
				name.replace(name.size() - 3, 3, "mdx");
			}
			const fs::path path = path_from_utf8(name);
			if (path.is_absolute() || path.has_root_name() || path.has_root_directory()) {
				return std::unexpected(
					std::format("{}: a game or map model needs a path relative to the game or the map.", reference.path)
				);
			}
			return load_browser_model(path);
		} catch (const std::exception& e) {
			return std::unexpected(std::format("{} is not a readable model: {}", reference.path, e.what()));
		} catch (...) {
			return std::unexpected(std::format("{} is not a readable model", reference.path));
		}
	}

	std::expected<EffectInstance, std::string> EffectInstance::create(std::shared_ptr<mdx::MDX> model, const Effect& effect) {
		try {
			if (!model) {
				return std::unexpected("No model.");
			}
			if (const auto problem = model->render_problem()) {
				return std::unexpected("The model is damaged: " + *problem + ".");
			}
			// Each emitter on its own first: a sum of sizes near the largest size_t would wrap.
			std::size_t slots = 0;
			for (const mdx::ParticleEmitter2& emitter : model->emitters2) {
				const std::size_t capacity = ParticleEmitter2Simulation::capacity(emitter, *model);
				if (capacity > max_particle_capacity - slots) {
					return std::unexpected(std::format(
						"The particle emitters of this model would hold more than {} particles together.",
						max_particle_capacity
					));
				}
				slots += capacity;
			}
			EffectInstance result(model, effect);
			return result;
		} catch (const std::bad_alloc&) {
			return std::unexpected("Not enough memory for this effect.");
		} catch (const std::exception& e) {
			return std::unexpected(std::format("The effect cannot be played: {}", e.what()));
		}
	}

	EffectInstance::EffectInstance(const std::shared_ptr<mdx::MDX>& model, const Effect& effect)
		: current(effect),
		  sequences_timing(vfx::model_timing(*model)),
		  instance(model) {
		sanitize(current);
		instance.emitters_follow_matrix = true;
		// Never the global map camera
		instance.camera_basis = camera_basis_from_direction(glm::vec3(-1.f, 0.f, -0.5f));
		if (model->sequences.empty()) {
			// Nothing ever poses the nodes: show the bind pose.
			std::ranges::fill(instance.world_matrices, glm::mat4(1.f));
		}
		configure();
		restart();
	}

	glm::vec4 EffectInstance::mesh_tint() const {
		return glm::vec4(
			static_cast<float>(current.tint[0]) / 255.f,
			static_cast<float>(current.tint[1]) / 255.f,
			static_cast<float>(current.tint[2]) / 255.f,
			current.opacity
		);
	}

	std::size_t EffectInstance::alive_particles() const {
		std::size_t alive = 0;
		for (const EmitterPool& pool : instance.particles.pools) {
			alive += pool.alive_count;
		}
		return alive;
	}

	void EffectInstance::configure() {
		instance.update_location(
			glm::vec3(current.offset_x, current.offset_y, current.height),
			effect_rotation(current),
			glm::vec3(current.scale)
		);
		instance.particle_scale = current.scale;
		instance.particle_tint = tint_reaches_particles ? mesh_tint() : glm::vec4(1.f);
		plan = vfx::timing(current, sequences_timing);

		particle_dt = speed_scales_particles ? step_seconds * static_cast<double>(current.speed) : step_seconds;
		const double life = sequences_timing.longest_particle_life;
		window = life > 0.0
			? static_cast<std::int64_t>(std::min(std::ceil(window_margin * life / particle_dt), max_window)) + window_extra_steps
			: 0;
		simulates_particles = !instance.model->sequences.empty()
			&& std::ranges::any_of(instance.particles.pools, [](const EmitterPool& pool) { return !pool.positions.empty(); });
	}

	void EffectInstance::restart() {
		instance.reset_particles(current.id);
		if (!instance.model->sequences.empty()) {
			instance.set_sequence(plan.initial >= 0 ? plan.initial : 0);
		}
		instance.global_time_ms = 0;
		instance.particle_emission = true;
		current_step = -1;
		emitter_only_through = -1;
		last_play = 0;
		pose_now = Pose {};
		reported_phase = Phase::waiting;
		fresh = true;
	}

	void EffectInstance::ensure_fresh() {
		if (!fresh) {
			restart();
			++counters.resets;
		}
	}

	int EffectInstance::frame_of(const int sequence, const double offset) const {
		const mdx::Sequence& s = instance.model->sequences[sequence];
		const std::int64_t start = s.start_frame;
		const std::int64_t end = std::max<std::int64_t>(start, s.end_frame);
		double milliseconds = std::isfinite(offset) ? std::floor(std::max(0.0, offset) * 1000.0 + step_rounding) : 0.0;
		milliseconds = std::min(milliseconds, static_cast<double>(end - start));
		const std::int64_t frame = start + static_cast<std::int64_t>(milliseconds);
		return static_cast<int>(std::min<std::int64_t>(frame, std::numeric_limits<int>::max()));
	}

	void EffectInstance::step(const std::int64_t k, const bool full) {
		const Pose pose = vfx::pose(current, sequences_timing, plan, plan.start + static_cast<double>(k) * step_seconds);
		if (pose.sequence >= 0 && static_cast<std::size_t>(pose.sequence) < instance.model->sequences.size()) {
			bool wrapped = false;
			if (pose.sequence != instance.sequence_index) {
				instance.set_sequence(pose.sequence);
			} else {
				wrapped = pose.play != last_play;
			}
			instance.current_frame = frame_of(pose.sequence, pose.offset);
			instance.global_time_ms = static_cast<long long>(std::floor(pose.global_ms + step_rounding));
			instance.particle_emission = pose.emitting;
			const double delta = k == 0 ? 0.0 : particle_dt;
			if (full) {
				instance.update(delta, false, wrapped);
			} else {
				instance.update_emitters_only(delta, wrapped);
			}
		}
		last_play = pose.play;
		pose_now = pose;
		current_step = k;
		fresh = false;
		if (full) {
			++counters.full_steps;
		} else {
			++counters.emitter_steps;
			emitter_only_through = k;
		}
	}

	void EffectInstance::set_effect(const Effect& effect) {
		Effect next = effect;
		sanitize(next);
		const bool restart_needed = !same_simulation(current, next);
		current = std::move(next);
		if (restart_needed) {
			configure();
			restart();
			++counters.resets;
		} else {
			instance.particle_tint = tint_reaches_particles ? mesh_tint() : glm::vec4(1.f);
		}
	}

	void EffectInstance::set_camera_basis(const glm::mat3& basis) {
		instance.camera_basis = basis;
		const int sequence = instance.sequence_index;
		if (current_step >= 0 && sequence >= 0 && static_cast<std::size_t>(sequence) < instance.model->sequences.size()) {
			instance.update_nodes();
		}
	}

	bool EffectInstance::seek(const double composition_time, const std::size_t max_steps) {
		if (!(composition_time >= plan.start - start_tolerance)) {
			ensure_fresh();
			reported_phase = Phase::waiting;
			return true;
		}

		// Past the composition's end the effect stays as it is at that end, unless it is gone by then.
		const double clamped = std::min(composition_time, max_time);
		const double steps = std::floor(std::max(0.0, clamped - plan.start) / step_seconds + step_rounding);
		const std::int64_t target = static_cast<std::int64_t>(steps);
		const Pose at_target = vfx::pose(current, sequences_timing, plan, plan.start + static_cast<double>(target) * step_seconds);
		const bool gone_later
			= composition_time > clamped && vfx::pose(current, sequences_timing, plan, composition_time).phase == Phase::gone;
		if (at_target.phase == Phase::gone || gone_later) {
			ensure_fresh();
			pose_now = at_target;
			reported_phase = Phase::gone;
			return true;
		}

		if (!simulates_particles) {
			if (current_step != target) {
				if (max_steps == 0) {
					return false;
				}
				// Cursors restart on every jump, so the pose depends on the target alone.
				if (at_target.sequence >= 0 && static_cast<std::size_t>(at_target.sequence) < instance.model->sequences.size()) {
					instance.set_sequence(at_target.sequence);
				}
				last_play = at_target.play;
				step(target, true);
			}
		} else {
			// Without an emitter-only step the state is that of plain forward play, also where the window starts before step 0.
			const bool can_continue = current_step >= 0 && target >= current_step
				&& (emitter_only_through < 0 || target - window > emitter_only_through);
			if (!can_continue) {
				ensure_fresh();
			}
			std::size_t budget = max_steps;
			while (current_step < target) {
				if (budget == 0) {
					reported_phase = current_step >= 0 ? pose_now.phase : Phase::waiting;
					return false;
				}
				--budget;
				const std::int64_t k = current_step + 1;
				step(k, k >= target - window);
			}
		}

		reported_phase = pose_now.phase;
		if (reported_phase == Phase::lingering && alive_particles() == 0) {
			reported_phase = Phase::gone;
		}
		return true;
	}
} // namespace vfx
