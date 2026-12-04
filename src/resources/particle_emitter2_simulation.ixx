export module ParticleEmitter2Simulation;

import std;
import MDX;
import MathOperations;
import <glm/glm.hpp>;

export struct EmitterPool {
	std::vector<glm::vec3> positions;
	std::vector<glm::vec3> velocities;
	std::vector<float> ages;
	std::vector<uint32_t> key_frames;
	size_t alive_count = 0;

	float emission_accumulator = 0.f;
	uint32_t rng_state = 0;
	/// Squirt emitters: the KP2E key last burst or passed over, -1 for none. A lone key stays here once used.
	int last_key = -1;
};

export class ParticleEmitter2Simulation {
  public:
	std::vector<EmitterPool> pools;

	/// The current KP2E key of a squirt emitter. index -1: this track bursts nothing here.
	struct SquirtKey {
		int index = -1;
		float value = 0.f;
		/// A window that fires once (mdx::SquirtWindow::once): with index -1 (before the key) the pool keeps its last key.
		bool once = false;
	};

	struct EmitterFrameParams {
		float emission_rate;
		float speed;
		float variation;
		float latitude;
		float gravity;
		float width;
		float length;
		float visibility;
		glm::mat4 world_matrix;
		/// Not read here: squirt emitters follow their KP2E keys, not the sequence wrap.
		bool sequence_just_wrapped;
		/// false: nothing spawns (no squirt burst either) and no emission is stored for later; live particles move on.
		bool emitting = true;
		/// Read by squirt emitters only (squirt_key at the current frame); emission_rate is not.
		SquirtKey squirt;
	};

	/// The key a squirt emitter is on at `frame`, taken from the track alone, so a seek and forward play agree. [start, end] is the
	/// sequence, or [0, length] of the track's global sequence. The index is the last key at or before the frame among those inside
	/// the window; before the first of them it is the last (wrap). The value is interpolated as the track says (WarMash SdSequence).
	/// A lone key (mdx::squirt_window): itself from its frame on, nothing before it. A silent window: nothing.
	static SquirtKey squirt_key(const mdx::TrackHeader<float>& track, const int frame, const int start, const int end) {
		const int count = static_cast<int>(track.tracks.size());
		int first = -1;
		int last = -1;
		int at = -1;
		for (int i = 0; i < count; ++i) {
			const int key_frame = track.tracks[i].frame;
			if (key_frame < start) {
				continue;
			}
			if (key_frame > end) {
				break;
			}
			if (first == -1) {
				first = i;
			}
			last = i;
			if (key_frame <= frame) {
				at = i;
			}
		}
		const mdx::SquirtWindow kind = mdx::squirt_window(track, start, end);
		if (kind == mdx::SquirtWindow::silent) {
			return {};
		}
		if (kind == mdx::SquirtWindow::once) {
			return { at, at == -1 ? 0.f : track.tracks[at].value, true };
		}
		if (at == -1) {
			at = last;
		}

		const mdx::Track<float>& left = track.tracks[at];
		const mdx::Track<float>& right = track.tracks[at == last ? first : at + 1];
		std::int64_t left_frame = left.frame;
		std::int64_t between = static_cast<std::int64_t>(right.frame) - left_frame;
		if (between < 0) {
			between += static_cast<std::int64_t>(end) - start;
			if (frame < left_frame) {
				left_frame = right.frame;
			}
		}
		const float t = between == 0 ? 0.f : static_cast<float>(frame - left_frame) / static_cast<float>(between);
		return {
			at,
			interpolate(left.value, left.outTan, right.inTan, right.value, t, static_cast<int>(track.interpolation_type)),
		};
	}

	/// Particle slots of one emitter of `model` (mdx::particle_emitter2_slots, rounded up). 0 when that is not a positive finite
	/// number; a number past size_t gives the largest size_t, so check each emitter against a limit before adding them up.
	static std::size_t capacity(const mdx::ParticleEmitter2& emitter, const mdx::MDX& model) {
		const float capacity_f = std::ceil(mdx::particle_emitter2_slots(emitter, model.sequences, model.global_sequences));
		if (!std::isfinite(capacity_f) || capacity_f <= 0.f) {
			return 0;
		}
		// The largest size_t rounds up to 2^64 as a float, the first value the conversion cannot hold.
		if (capacity_f >= static_cast<float>(std::numeric_limits<std::size_t>::max())) {
			return std::numeric_limits<std::size_t>::max();
		}
		return static_cast<std::size_t>(capacity_f);
	}

	/// Empties the pools and restarts every emitter's random numbers. Equal seeds repeat the same particles; 0 is the plain state.
	void init(const mdx::MDX& mdx, const std::uint32_t seed = 0) {
		pools.clear();
		pools.resize(mdx.emitters2.size());

		// MurmurHash3's finaliser: one to one and 0 stays 0, so seed 0 changes nothing and other seeds all differ.
		std::uint32_t seed_hash = seed;
		seed_hash ^= seed_hash >> 16;
		seed_hash *= 0x85EBCA6Bu;
		seed_hash ^= seed_hash >> 13;
		seed_hash *= 0xC2B2AE35u;
		seed_hash ^= seed_hash >> 16;

		for (size_t i = 0; i < mdx.emitters2.size(); ++i) {
			const size_t slots = capacity(mdx.emitters2[i], mdx);

			EmitterPool& pool = pools[i];
			pool.positions.assign(slots, glm::vec3(0.f));
			pool.velocities.assign(slots, glm::vec3(0.f));
			pool.ages.assign(slots, 0.f);
			pool.key_frames.assign(slots, 0u);
			pool.alive_count = 0;
			pool.emission_accumulator = 0.f;
			pool.last_key = -1;
			pool.rng_state = (static_cast<uint32_t>(i) * 0x9E3779B9u + 1u) ^ seed_hash;
			// The generator never leaves 0. Not 1 instead: that is the first pool's state without a seed.
			if (pool.rng_state == 0) {
				pool.rng_state = 0x9E3779B9u;
			}
		}
	}

	/// For a sequence change: the next key a squirt emitter is on bursts, whatever its index was before (a used lone key too). WarMash and mdx-m3-viewer
	/// keep the index across sequences; HiveWE deliberately does not, so choosing a sequence always shows its first burst.
	void forget_squirt_keys() {
		for (EmitterPool& pool : pools) {
			pool.last_key = -1;
		}
	}

	void update_emitter(const size_t emitter_index, double delta, const mdx::ParticleEmitter2& emitter, const EmitterFrameParams& params) {
		if (emitter_index >= pools.size()) {
			return;
		}
		EmitterPool& pool = pools[emitter_index];
		const size_t capacity = pool.positions.size();
		if (capacity == 0) {
			return;
		}

		const float dt = static_cast<float>(std::clamp(delta, 0.0, 0.5));

		const float life_span = emitter.life_span;
		const float time_middle = emitter.time_middle;
		const float keyframe_end[2] = {time_middle * life_span, life_span};

		const bool model_space = (emitter.node.flags & mdx::Node::model_space) != 0;
		const bool line_emitter = (emitter.node.flags & mdx::Node::line_emitter) != 0;

		auto rand_bits = [](EmitterPool& p) -> uint32_t {
			uint32_t x = p.rng_state;
			x ^= x << 13;
			x ^= x >> 17;
			x ^= x << 5;
			if (x == 0) {
				x = 1;
			}
			p.rng_state = x;
			return x;
		};
		auto rand01 = [&](EmitterPool& p) -> float {
			return static_cast<float>(rand_bits(p)) * (1.f / 4294967296.f);
		};
		auto rand_signed = [&](EmitterPool& p) -> float {
			return rand01(p) * 2.f - 1.f;
		};

		auto spawn = [&](float elapsed) {
			if (pool.alive_count >= capacity) {
				return;
			}
			const size_t slot = pool.alive_count++;

			const float age = elapsed * rand01(pool);

			// `length` spans local X, `width` local Y.
			const glm::vec3 local_pos(params.length * 0.5f * rand_signed(pool), params.width * 0.5f * rand_signed(pool), 0.f);

			const float rotY = params.latitude * rand_signed(pool);
			const float rotZ = line_emitter ? 0.f : std::numbers::pi * rand_signed(pool);
			const float speed_j = params.speed * (1.f + params.variation * rand_signed(pool));

			float vx = speed_j * std::sin(rotY);
			const float vz = speed_j * std::cos(rotY);
			const float vy = vx * std::sin(rotZ);
			vx = vx * std::cos(rotZ);
			// A line emitter fans out in the local YZ plane.
			const glm::vec3 local_vel = line_emitter ? glm::vec3(0.f, vx, vz) : glm::vec3(vx, vy, vz);

			glm::vec3 pos;
			glm::vec3 vel;
			if (model_space) {
				pos = local_pos;
				vel = local_vel;
			} else {
				pos = glm::vec3(params.world_matrix * glm::vec4(local_pos, 1.f));
				vel = glm::mat3(params.world_matrix) * local_vel;
			}

			pool.positions[slot] = pos;
			pool.velocities[slot] = vel;
			pool.ages[slot] = age;
			pool.key_frames[slot] = 0u;
		};

		// A lone key not reached yet in this loop: it must stay used if it already fired.
		const bool keeps_last_key = params.squirt.once && params.squirt.index < 0;

		if (!params.emitting) {
			pool.emission_accumulator = 0.f;
			// The key passed while off is used up: no late burst.
			if (!keeps_last_key) {
				pool.last_key = params.squirt.index;
			}
		} else if (emitter.squirt != 0) {
			// One burst of the key's value each time the key changes, never scaled by time or visibility. An invisible emitter keeps
			// last_key, so it bursts when it shows within the same key.
			if (params.visibility > 0.f) {
				const float value = params.squirt.value;
				if (params.squirt.index != pool.last_key && params.squirt.index >= 0 && std::isfinite(value) && value > 0.f) {
					pool.emission_accumulator = std::min(pool.emission_accumulator + value, static_cast<float>(capacity));
				}
				if (!keeps_last_key) {
					pool.last_key = params.squirt.index;
				}

				// The whole burst, rounded up; the negative remainder counts against the next one.
				while (pool.emission_accumulator > 0.f && pool.alive_count < capacity) {
					spawn(0.f);
					pool.emission_accumulator -= 1.f;
				}
				// What a full pool cannot take is dropped, not burst later.
				pool.emission_accumulator = std::min(pool.emission_accumulator, 0.f);
			}
		} else {
			pool.emission_accumulator += dt * params.emission_rate * params.visibility;
			while (pool.emission_accumulator >= 1.f && pool.alive_count < capacity) {
				spawn(dt);
				pool.emission_accumulator -= 1.f;
			}
		}

		const float az = -params.gravity;
		const float half_az_dt2 = 0.5f * az * dt * dt;

		size_t i = 0;
		while (i < pool.alive_count) {
			pool.ages[i] += dt;

			while (pool.key_frames[i] < 2u && pool.ages[i] > keyframe_end[pool.key_frames[i]]) {
				++pool.key_frames[i];
			}

			if (pool.ages[i] >= life_span || pool.key_frames[i] >= 2u) {
				const size_t last = --pool.alive_count;
				if (i != last) {
					pool.positions[i] = pool.positions[last];
					pool.velocities[i] = pool.velocities[last];
					pool.ages[i] = pool.ages[last];
					pool.key_frames[i] = pool.key_frames[last];
				}
				continue;
			}

			pool.positions[i].x += pool.velocities[i].x * dt;
			pool.positions[i].y += pool.velocities[i].y * dt;
			pool.positions[i].z += pool.velocities[i].z * dt + half_az_dt2;
			pool.velocities[i].z += az * dt;

			++i;
		}
	}
};
