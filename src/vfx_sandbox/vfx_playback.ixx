export module VfxPlayback;

import std;
import VfxComposition;

/// What an effect of a VFX Sandbox composition does at a given time. A pure function of the effect, the model's sequences and the
/// time: no MDX, GL or Qt, no randomness, nothing accumulated from earlier calls. The rules follow WarMash's special effects and
/// are not checked against Warcraft III.

export namespace vfx {
	/// Animation speed changes the frames and the global sequence clock only; particles keep real time.
	inline constexpr bool speed_scales_particles = false;
	/// Tint and opacity reach the meshes only.
	inline constexpr bool tint_reaches_particles = false;

	struct Sequence {
		std::string name;
		/// Seconds, 0 if the sequence ends at or before its start
		double length = 0.0;
		bool looping = false;
		float rarity = 0.f;
	};

	struct ModelTiming {
		std::vector<Sequence> sequences;
		/// Seconds, over the particle emitters that are drawn
		double longest_particle_life = 0.0;
	};

	enum class Phase { waiting, alive, dying, lingering, gone };

	/// The fixed points of one effect, in composition seconds. Sequence members are indices into ModelTiming::sequences, -1 = none.
	struct Timing {
		double start = 0.0;
		/// The effect is destroyed (the game's DestroyEffect)
		double destroy = 0.0;
		/// The last animation is over and the meshes disappear
		double animation_end = 0.0;
		/// The remaining particles are cleared
		double gone = 0.0;
		/// Played from the start
		int initial = -1;
		/// Started at `destroy`; -1 if the model has no Death or `initial` already is one
		int death = -1;
		/// The effect names a sequence the model does not have
		bool missing_animation = false;
		/// Looped after one pass of `initial`; -1 if `initial` loops or holds its last frame
		int follow = -1;
		bool initial_loops = false;
	};

	struct Pose {
		Phase phase = Phase::waiting;
		int sequence = -1;
		/// Seconds into the sequence, in unscaled model time
		double offset = 0.0;
		/// Differs whenever a sequence has (re)started in between; only meant to be compared for equality
		std::uint64_t play = 0;
		/// Clock of the global sequences
		double global_ms = 0.0;
		bool emitting = false;
		bool meshes_visible = false;
	};
} // namespace vfx

namespace vfx {
	/// Times this close to a phase or pass boundary count as on it, which absorbs rounding in delay + step * length.
	constexpr double time_tolerance = 1e-9;
	/// Lengths outside this range come from no real model and would overflow the pass arithmetic.
	constexpr double min_length = 1e-6;
	constexpr double max_length = 1e9;
	constexpr double max_drain = 5.0;
	constexpr double drain_margin = 0.1;
	/// Pose::play: 0 while waiting, then 1 + pass of the initial sequence, or one of these bases (+ pass for the follow-up loop)
	constexpr std::uint64_t first_initial_play = 1;
	constexpr std::uint64_t first_follow_play = std::uint64_t { 1 } << 62;
	constexpr std::uint64_t death_play = std::uint64_t { 1 } << 63;

	char ascii_lower(const char c) {
		return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
	}

	bool equals_ignoring_case(const std::string_view a, const std::string_view b) {
		return std::ranges::equal(a, b, {}, ascii_lower, ascii_lower);
	}

	bool is_space(const char c) {
		return c == ' ' || (c >= '\t' && c <= '\r') || c == '\0';
	}

	bool is_word_of_letters(const std::string_view word) {
		return std::ranges::all_of(word, [](const char c) { return ascii_lower(c) >= 'a' && ascii_lower(c) <= 'z'; });
	}

	/// How many alphabetic words of the name differ from `word`; nothing if `word` is not one of its words.
	std::optional<std::size_t> other_words(const std::string_view name, const std::string_view word) {
		bool found = false;
		std::size_t others = 0;
		std::size_t begin = 0;
		while (begin < name.size()) {
			if (is_space(name[begin])) {
				++begin;
				continue;
			}
			std::size_t end = begin;
			while (end < name.size() && !is_space(name[end])) {
				++end;
			}
			const std::string_view current = name.substr(begin, end - begin);
			if (equals_ignoring_case(current, word)) {
				found = true;
			} else if (is_word_of_letters(current)) {
				++others;
			}
			begin = end;
		}
		return found ? std::optional(others) : std::nullopt;
	}

	bool has_any_word(const std::string_view name, const std::initializer_list<std::string_view> words) {
		return std::ranges::any_of(words, [name](const std::string_view word) { return other_words(name, word).has_value(); });
	}

	double sequence_length(const std::span<const Sequence> sequences, const int index) {
		if (index < 0 || static_cast<std::size_t>(index) >= sequences.size()) {
			return 0.0;
		}
		const double length = sequences[index].length;
		return std::isfinite(length) && length >= min_length ? std::min(length, max_length) : 0.0;
	}

	double playback_speed(const float speed) {
		return std::isfinite(speed) ? std::clamp(speed, min_speed, max_speed) : 1.f;
	}

	/// The first end of a pass at or after `time`, for passes of `pass` seconds counted from `origin`.
	double next_pass_end(const double origin, const double pass, const double time) {
		if (pass <= 0.0) {
			return time;
		}
		const double passes = std::max(0.0, std::ceil((time - origin - time_tolerance) / pass));
		return std::max(time, origin + passes * pass);
	}

	struct Playing {
		int sequence = -1;
		double offset = 0.0;
		std::uint64_t play = first_initial_play;
		/// A sequence that does not loop sits on its last frame (or there is nothing to play)
		bool holding = false;
	};

	/// `time` is model seconds since the loop began. With `from_left` a pass boundary reads as the end of the finished pass.
	Playing loop_at(
		const int sequence,
		const double time,
		const double length,
		const std::uint64_t first_play,
		const double tolerance,
		const bool from_left
	) {
		if (length <= 0.0) {
			return { sequence, 0.0, first_play, false };
		}
		double offset = std::fmod(time, length);
		std::int64_t pass = std::llround((time - offset) / length);
		if (length - offset <= tolerance) {
			offset = 0.0;
			++pass;
		}
		if (from_left && offset <= tolerance && pass > 0) {
			offset = length;
			--pass;
		}
		return { sequence, offset, first_play + static_cast<std::uint64_t>(pass), false };
	}

	/// The animation before (or without) a Death, `time` model seconds after the start.
	Playing playing_at(
		const std::span<const Sequence> sequences,
		const Timing& plan,
		const double time,
		const double tolerance,
		const bool from_left
	) {
		if (plan.initial < 0) {
			return { -1, 0.0, first_initial_play, true };
		}
		const double length = sequence_length(sequences, plan.initial);
		if (plan.initial_loops) {
			return loop_at(plan.initial, time, length, first_initial_play, tolerance, from_left);
		}
		if (time < length - tolerance) {
			return { plan.initial, time, first_initial_play, false };
		}
		if (from_left && time <= length + tolerance) {
			return { plan.initial, length, first_initial_play, false };
		}
		if (plan.follow >= 0) {
			const double since = std::max(0.0, time - length);
			return loop_at(plan.follow, since, sequence_length(sequences, plan.follow), first_follow_play, tolerance, from_left);
		}
		return { plan.initial, length, first_initial_play, true };
	}
} // namespace vfx

export namespace vfx {
	/// The sequence for a primary word such as "stand" or "death": among those with that word in their name the one with the fewest
	/// other words, then one without a rarity, then the first. -1 if there is none. Never random.
	int pick_sequence(const std::span<const Sequence> sequences, const std::string_view primary) {
		int best = -1;
		std::pair<std::size_t, bool> best_rank;
		for (std::size_t i = 0; i < sequences.size(); i++) {
			const auto others = other_words(sequences[i].name, primary);
			if (!others) {
				continue;
			}
			const std::pair<std::size_t, bool> rank { *others, sequences[i].rarity != 0.f };
			if (best == -1 || rank < best_rank) {
				best = static_cast<int>(i);
				best_rank = rank;
			}
		}
		return best;
	}

	/// The first sequence with exactly this name, ignoring ASCII case; -1 if there is none.
	int find_sequence(const std::span<const Sequence> sequences, const std::string_view name) {
		for (std::size_t i = 0; i < sequences.size(); i++) {
			if (equals_ignoring_case(sequences[i].name, name)) {
				return static_cast<int>(i);
			}
		}
		return -1;
	}

	Timing timing(const Effect& effect, const ModelTiming& model) {
		// The ranges of sanitize, without copying the effect's strings
		Effect numbers;
		numbers.delay = effect.delay;
		numbers.remove_at = effect.remove_at;
		numbers.speed = effect.speed;
		sanitize(numbers);

		const std::span<const Sequence> sequences = model.sequences;
		const double speed = numbers.speed;

		int automatic = pick_sequence(sequences, "birth");
		if (automatic < 0) {
			automatic = pick_sequence(sequences, "stand");
		}
		if (automatic < 0 && !sequences.empty()) {
			const auto alive = std::ranges::find_if(sequences, [](const Sequence& s) { return !has_any_word(s.name, { "death" }); });
			automatic = alive == sequences.end() ? 0 : static_cast<int>(alive - sequences.begin());
		}
		const int named = effect.animation.empty() ? -1 : find_sequence(sequences, effect.animation);

		Timing result;
		result.start = numbers.delay;
		result.missing_animation = !effect.animation.empty() && named < 0;
		result.initial = named >= 0 ? named : automatic;

		bool initial_is_death = false;
		if (result.initial >= 0) {
			const Sequence& initial = sequences[result.initial];
			initial_is_death = has_any_word(initial.name, { "death" });
			result.initial_loops = has_any_word(initial.name, { "stand", "walk" }) || (result.initial == automatic && initial.looping);
			if (!result.initial_loops && !has_any_word(initial.name, { "death", "decay", "dissipate" })) {
				result.follow = pick_sequence(sequences, "stand");
			}
		}

		const double first_pass = sequence_length(sequences, result.initial) / speed;
		const double first_pass_end = result.start + first_pass;
		result.destroy = effect.end == EndMode::after_animation ? first_pass_end : numbers.remove_at;

		const int death = pick_sequence(sequences, "death");
		if (initial_is_death) {
			result.animation_end = std::max(result.destroy, first_pass_end);
		} else if (death >= 0) {
			result.death = death;
			result.animation_end = result.destroy + sequence_length(sequences, death) / speed;
		} else if (result.initial < 0 || result.destroy <= result.start + time_tolerance) {
			result.animation_end = result.destroy;
		} else if (result.initial_loops) {
			result.animation_end = next_pass_end(result.start, first_pass, result.destroy);
		} else if (result.destroy <= first_pass_end + time_tolerance) {
			result.animation_end = std::max(result.destroy, first_pass_end);
		} else if (result.follow >= 0) {
			result.animation_end = next_pass_end(first_pass_end, sequence_length(sequences, result.follow) / speed, result.destroy);
		} else {
			// Holding the last frame: nothing left to finish
			result.animation_end = result.destroy;
		}

		const double life = model.longest_particle_life;
		const double drain = std::isfinite(life) && life > 0.0 ? std::min(life + drain_margin, max_drain) : 0.0;
		result.gone = result.animation_end + drain;
		return result;
	}

	/// The effect at a composition time. `plan` must be timing() of the same effect and model. Does not allocate.
	/// A time that is not a number counts as before the start.
	Pose pose(const Effect& effect, const ModelTiming& model, const Timing& plan, const double composition_time) {
		Pose result;
		result.sequence = plan.initial;
		if (!(composition_time >= plan.start - time_tolerance)) {
			return result;
		}

		const double speed = playback_speed(effect.speed);
		result.global_ms = std::clamp(composition_time - plan.start, 0.0, max_length) * speed * 1000.0;

		const auto before = [composition_time](const double boundary) { return composition_time < boundary - time_tolerance; };
		result.phase = before(plan.destroy) ? Phase::alive
			: before(plan.animation_end)    ? Phase::dying
			: before(plan.gone)             ? Phase::lingering
											: Phase::gone;
		const bool ended = result.phase == Phase::lingering || result.phase == Phase::gone;

		Playing playing;
		if (plan.death >= 0 && result.phase != Phase::alive) {
			const double length = sequence_length(model.sequences, plan.death);
			const double offset = ended ? length : std::clamp((composition_time - plan.destroy) * speed, 0.0, length);
			playing = { plan.death, offset, death_play, false };
		} else {
			// After the end the animation stays where it stopped
			const double at = ended ? plan.animation_end : composition_time;
			const double time = std::max(0.0, (at - plan.start) * speed);
			playing = playing_at(model.sequences, plan, time, time_tolerance * speed, ended);
		}

		result.sequence = playing.sequence;
		result.offset = playing.offset;
		result.play = playing.play;
		result.emitting = !ended && !playing.holding;
		result.meshes_visible = !ended;
		return result;
	}

	/// When the last effect that is not hidden is gone. `lookup` returns nullptr for a model whose timing is not known; such an
	/// effect counts up to its remove_at, or only to its delay if it ends after its animation.
	double duration(const Composition& composition, const std::function<const ModelTiming*(const Effect&)>& lookup) {
		double result = 0.0;
		for (const Effect& effect : composition.effects()) {
			if (effect.hidden) {
				continue;
			}
			const ModelTiming* model = lookup ? lookup(effect) : nullptr;
			const double fallback = effect.end == EndMode::remove_at ? effect.remove_at : effect.delay;
			result = std::max(result, model ? timing(effect, *model).gone : fallback);
		}
		return result;
	}
} // namespace vfx
