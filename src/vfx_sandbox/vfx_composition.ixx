export module VfxComposition;

import std;

/// The data of a VFX Sandbox composition: which effect models play, where, and when. No MDX, GL or Qt.
/// Times are seconds from the start of the composition, angles are degrees, distances are Warcraft units.

export namespace vfx {
	inline constexpr double max_time = 600.0;
	inline constexpr float min_speed = 0.05f;
	inline constexpr float max_speed = 10.f;
	/// Where the effects and actors stand on the x axis.
	inline constexpr float target_x = 0.f;
	inline constexpr float caster_x = -500.f;

	/// pack: the path is "<absolute pack>.wmpack\<entry>".
	enum class Source { game, map, pack };

	struct ModelRef {
		Source source = Source::game;
		/// UTF-8
		std::string path;
	};

	enum class EndMode { after_animation, remove_at };

	struct Effect {
		std::uint32_t id = 0;
		ModelRef model;
		double delay = 0.0;
		float offset_x = 0.f;
		float offset_y = 0.f;
		float height = 0.f;
		float scale = 1.f;
		float facing = 0.f;
		float pitch = 0.f;
		float roll = 0.f;
		std::array<std::uint8_t, 3> tint { 255, 255, 255 };
		float opacity = 1.f;
		/// Sequence name, empty = automatic
		std::string animation;
		float speed = 1.f;
		EndMode end = EndMode::after_animation;
		/// Composition time, used when `end` is remove_at. Composition::add reads 0 as "not set" and picks delay + 1.
		double remove_at = 0.0;
		bool hidden = false;
	};

	/// Brings every number into its range; a number that is not finite becomes its default (remove_at: delay + 1).
	void sanitize(Effect& effect);

	struct Actor {
		/// An empty path means no model is chosen.
		ModelRef model;
		bool shown = true;
	};

	class Composition {
	  public:
		/// Ground tile id, empty = default
		std::string ground;
		Actor caster;
		Actor target;

		/// In display order. Pointers and spans into the effects are valid until the next change.
		std::span<const Effect> effects() const {
			return items;
		}

		/// Appends the effect sanitised under a new id that was never used before. Returns that id, or 0 (nothing added) when the
		/// ids are used up, which takes an inserted id at the end of the range.
		std::uint32_t add(Effect effect) {
			if (next_id > std::numeric_limits<std::uint32_t>::max()) {
				return 0;
			}
			const bool remove_at_unset = effect.remove_at == 0.0;
			sanitize(effect);
			if (remove_at_unset) {
				effect.remove_at = std::min(effect.delay + 1.0, max_time);
			}
			effect.id = static_cast<std::uint32_t>(next_id++);
			items.push_back(std::move(effect));
			return items.back().id;
		}

		/// Appends an effect of a saved composition under its own id. Refuses id 0 and an id that is in use.
		bool insert_loaded(Effect effect) {
			if (effect.id == 0 || find(effect.id) != nullptr) {
				return false;
			}
			sanitize(effect);
			next_id = std::max(next_id, std::uint64_t { effect.id } + 1);
			items.push_back(std::move(effect));
			return true;
		}

		/// Inserts a copy under a new id after the source.
		std::optional<std::uint32_t> duplicate(const std::uint32_t id) {
			const auto source = std::ranges::find(items, id, &Effect::id);
			if (source == items.end() || next_id > std::numeric_limits<std::uint32_t>::max()) {
				return std::nullopt;
			}
			Effect copy = *source;
			copy.id = static_cast<std::uint32_t>(next_id++);
			const std::uint32_t new_id = copy.id;
			items.insert(std::next(source), std::move(copy));
			return new_id;
		}

		bool remove(const std::uint32_t id) {
			return std::erase_if(items, [id](const Effect& effect) { return effect.id == id; }) != 0;
		}

		const Effect* find(const std::uint32_t id) const {
			const auto found = std::ranges::find(items, id, &Effect::id);
			return found == items.end() ? nullptr : &*found;
		}

		/// Replaces the effect with the same id by this one, sanitised.
		bool replace(const Effect& effect) {
			const auto found = std::ranges::find(items, effect.id, &Effect::id);
			if (found == items.end()) {
				return false;
			}
			Effect copy = effect;
			sanitize(copy);
			*found = std::move(copy);
			return true;
		}

		/// Moves the start of an effect; remove_at moves by the same amount, as far as its range allows. Refuses an unknown id and a
		/// delay that is not finite.
		bool set_delay(const std::uint32_t id, const double delay) {
			const auto found = std::ranges::find(items, id, &Effect::id);
			if (found == items.end() || !std::isfinite(delay)) {
				return false;
			}
			Effect moved = *found;
			moved.delay = delay;
			// Clamps the delay first, so remove_at moves by what the start really moved
			sanitize(moved);
			moved.remove_at = found->remove_at + (moved.delay - found->delay);
			sanitize(moved);
			*found = std::move(moved);
			return true;
		}

	  private:
		std::vector<Effect> items;
		/// Wider than an id so that it can point past the last one
		std::uint64_t next_id = 1;
	};
} // namespace vfx

namespace vfx {
	/// The largest delay leaves room for the smallest gap to remove_at inside max_time.
	constexpr double max_delay = 599.99;
	constexpr double min_remove_gap = 0.01;
	constexpr float max_offset = 10000.f;
	constexpr float min_scale = 0.01f;
	constexpr float max_scale = 100.f;
	constexpr float max_tilt = 180.f;

	template <typename T>
	T finite_clamp(const T value, const T low, const T high, const T fallback) {
		return std::isfinite(value) ? std::clamp(value, low, high) : fallback;
	}

	/// Into [0, 360)
	float wrap_degrees(const float degrees) {
		if (!std::isfinite(degrees)) {
			return 0.f;
		}
		float wrapped = std::fmod(degrees, 360.f);
		if (wrapped < 0.f) {
			wrapped += 360.f;
		}
		// A tiny negative angle rounds up to 360
		return wrapped >= 360.f ? 0.f : wrapped;
	}
} // namespace vfx

export namespace vfx {
	void sanitize(Effect& effect) {
		effect.delay = finite_clamp(effect.delay, 0.0, max_delay, 0.0);
		effect.offset_x = finite_clamp(effect.offset_x, -max_offset, max_offset, 0.f);
		effect.offset_y = finite_clamp(effect.offset_y, -max_offset, max_offset, 0.f);
		effect.height = finite_clamp(effect.height, -max_offset, max_offset, 0.f);
		effect.scale = finite_clamp(effect.scale, min_scale, max_scale, 1.f);
		effect.facing = wrap_degrees(effect.facing);
		effect.pitch = finite_clamp(effect.pitch, -max_tilt, max_tilt, 0.f);
		effect.roll = finite_clamp(effect.roll, -max_tilt, max_tilt, 0.f);
		effect.opacity = finite_clamp(effect.opacity, 0.f, 1.f, 1.f);
		effect.speed = finite_clamp(effect.speed, min_speed, max_speed, 1.f);

		const double earliest = std::min(effect.delay + min_remove_gap, max_time);
		const double wanted = std::isfinite(effect.remove_at) ? effect.remove_at : effect.delay + 1.0;
		effect.remove_at = std::clamp(wanted, earliest, max_time);
	}
} // namespace vfx
