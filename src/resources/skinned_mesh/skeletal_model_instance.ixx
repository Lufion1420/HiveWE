module;

#include <cassert>
#include <chrono>

export module SkeletalModelInstance;

import std;
import Camera;
import Utilities;
import MathOperations;
import RenderNode;
import MDX;
import ParticleEmitter2Simulation;
import <glm/glm.hpp>;
import <glm/gtc/matrix_transform.hpp>;
import <glm/gtc/quaternion.hpp>;

// Ghostwolf mentioned this to me once, so I used it,
// as 0.75, experimentally determined as a guess at
// whatever WC3 is doing. Do more research if necessary?
#define MAGIC_RENDER_SHOW_CONSTANT 0.75

// Instead of recalculating the extents of the current sequence every frame we can keep track of it
struct CurrentKeyFrame {
	int start = -1;
	int end = 0;
	int left = 0;
	int right = 0;
};

// Recognized tokens for sequence selection. Names with substrings not in this set are ignored
// when tokenizing a sequence name; the request side substitutes "stand" for unrecognized substrings.
static constexpr std::array<std::string_view, 64> sequence_tokens = {
	"alternate",   "alternateex", "attack",  "berserk", "birth",     "chain",   "channel", "cinematic",
	"complete",    "critical",    "death",   "decay",   "defend",    "dissipate", "drain", "eattree",
	"entangle",    "fast",        "fifth",   "fill",    "fire",      "first",   "five",    "flail",
	"flesh",       "four",        "fourth",  "gold",    "hit",       "large",   "left",    "light",
	"looping",     "lumber",      "medium",  "moderate", "morph",    "off",     "one",     "portrait",
	"puke",        "ready",       "right",   "second",  "severe",    "sleep",   "slam",    "small",
	"spiked",      "spell",       "spin",    "stand",   "swim",      "talk",    "third",   "three",
	"throw",       "two",         "turn",    "upgrade", "victory",   "walk",    "work",    "wounded",
};

/// Node slots a skeleton of `model` has: one per node of every kind. MATS and SKIN entries are indices into this list.
export std::size_t skeleton_node_count(const mdx::MDX& model) {
	return model.bones.size() + model.lights.size() + model.help_bones.size() + model.attachments.size() + model.emitters1.size()
		+ model.emitters2.size() + model.ribbons.size() + model.event_objects.size() + model.collision_shapes.size()
		+ model.corn_emitters.size();
}

/// Camera-to-world rotation of a view matrix: columns right, up and back (from the scene toward the eye). Camera-facing nodes turn to
/// it, and a view that needs its own view-inverse (the Model Editor, thumbnails, a future VFX sandbox) builds it here.
export glm::mat3 camera_basis_from_view(const glm::mat4& view) {
	return glm::mat3(glm::inverse(view));
}

/// The same basis for a glm::lookAt camera looking along `direction` with the up hint `up`.
export glm::mat3 camera_basis_from_direction(const glm::vec3& direction, const glm::vec3& up = glm::vec3(0.f, 0.f, 1.f)) {
	const glm::vec3 forward = glm::normalize(direction);
	const glm::vec3 right = glm::normalize(glm::cross(forward, up));
	return glm::mat3(right, glm::cross(right, forward), -forward);
}

/// WarMash's camera-facing node kinds. When several flags are set the first of full, lock X, lock Y, lock Z wins.
export enum class BillboardMode {
	none,
	full,
	lock_x,
	lock_y,
	lock_z,
};

export BillboardMode billboard_mode(const int flags) {
	if (flags & mdx::Node::Flags::billboarded) {
		return BillboardMode::full;
	}
	if (flags & mdx::Node::Flags::billboarded_lock_x) {
		return BillboardMode::lock_x;
	}
	if (flags & mdx::Node::Flags::billboarded_lock_y) {
		return BillboardMode::lock_y;
	}
	if (flags & mdx::Node::Flags::billboarded_lock_z) {
		return BillboardMode::lock_z;
	}
	return BillboardMode::none;
}

/// The rotation of a node relative to its parent under WarMash's rules (SkeletalNode). `local` is the node's KGRT value, `parent_world`
/// the parent's world rotation (the instance rotation for a root), `camera_basis` see camera_basis_from_view. Full: the parent's
/// rotation is undone and model +X points at the camera, +Y right, +Z up, then the local rotation applies in that frame. A locked axis
/// turns the node about its own (locally rotated) X, Y or Z so that +Y (lock X) or +X (lock Y, Z) points as close to the camera as the
/// axis allows. WarMash also negates a lock X node's local Z scale; its matrix helper scales before rotating, HiveWE's after, so the
/// caller mirrors the node's own Z axis instead (mirror_own_z), which is the same for uniform scale.
export glm::quat billboard_rotation(
	const BillboardMode mode,
	const glm::quat& local,
	const glm::quat& parent_world,
	const glm::mat3& camera_basis
) {
	if (mode == BillboardMode::none) {
		return local;
	}
	if (mode == BillboardMode::full) {
		// Model +X to the camera's back axis, +Y to its right, +Z to its up.
		static const glm::quat facing = glm::quat_cast(glm::mat3(glm::vec3(0.f, 0.f, 1.f), glm::vec3(1.f, 0.f, 0.f), glm::vec3(0.f, 1.f, 0.f)));
		return glm::conjugate(parent_world) * glm::quat_cast(camera_basis) * facing * local;
	}
	// The direction toward the camera in the node's frame after its local rotation.
	const glm::vec3 to_camera = glm::conjugate(local) * (glm::conjugate(parent_world) * camera_basis[2]);
	switch (mode) {
		case BillboardMode::lock_x:
			return local * glm::angleAxis(std::atan2(to_camera.z, to_camera.y), glm::vec3(1.f, 0.f, 0.f));
		case BillboardMode::lock_y:
			return local * glm::angleAxis(std::atan2(-to_camera.z, to_camera.x), glm::vec3(0.f, 1.f, 0.f));
		default:
			return local * glm::angleAxis(std::atan2(to_camera.y, to_camera.x), glm::vec3(0.f, 0.f, 1.f));
	}
}

/// Mirrors a local node matrix (from from_rotation_translation_scale_origin) along the node's own Z axis through `pivot`: the matrix
/// times translate(pivot) * scale(1, 1, -1) * translate(-pivot).
export void mirror_own_z(glm::mat4& local, const glm::vec3& pivot) {
	const glm::vec3 z = glm::vec3(local[2]);
	local[2] = -local[2];
	local[3] += glm::vec4(2.f * pivot.z * z, 0.f);
}

/// An update order with every node after its parent: breadth first from the roots in id order. A parent id that names no other node
/// (out of range, or the node itself) makes the node a root. Nodes in a parent cycle are never reached from a root and come last in id
/// order, so the order always holds every node exactly once.
export std::vector<std::uint32_t> parent_first_order(const std::vector<std::int32_t>& parents) {
	const std::size_t count = parents.size();
	const auto is_root = [&](const std::size_t i) {
		return parents[i] < 0 || static_cast<std::size_t>(parents[i]) >= count || static_cast<std::size_t>(parents[i]) == i;
	};
	std::vector<std::vector<std::uint32_t>> children(count);
	std::vector<std::uint32_t> order;
	order.reserve(count);
	std::vector<bool> placed(count, false);
	for (std::size_t i = 0; i < count; ++i) {
		if (is_root(i)) {
			order.push_back(static_cast<std::uint32_t>(i));
			placed[i] = true;
		} else {
			children[parents[i]].push_back(static_cast<std::uint32_t>(i));
		}
	}
	for (std::size_t head = 0; head < order.size(); ++head) {
		for (const std::uint32_t child : children[order[head]]) {
			if (!placed[child]) {
				placed[child] = true;
				order.push_back(child);
			}
		}
	}
	for (std::size_t i = 0; i < count; ++i) {
		if (!placed[i]) {
			order.push_back(static_cast<std::uint32_t>(i));
		}
	}
	return order;
}

static bool is_recognized_sequence_token(const std::string_view token) {
	return std::ranges::find(sequence_tokens, token) != sequence_tokens.end();
}

// Splits `name` on whitespace (lowercased). Unrecognized substrings are dropped, or replaced by "stand"
// when `replace_unrecognized` is true (used for the request side, per the selection spec).
static std::vector<std::string> tokenize_sequence_name(const std::string_view name, const bool replace_unrecognized) {
	std::vector<std::string> tokens;
	size_t i = 0;
	while (i < name.size()) {
		while (i < name.size() && std::isspace(static_cast<unsigned char>(name[i]))) {
			i++;
		}
		const size_t start = i;
		while (i < name.size() && !std::isspace(static_cast<unsigned char>(name[i]))) {
			i++;
		}
		if (start == i) {
			break;
		}
		std::string token(name.substr(start, i - start));
		std::ranges::transform(token, token.begin(), [](unsigned char c) { return std::tolower(c); });
		if (is_recognized_sequence_token(token)) {
			tokens.push_back(std::move(token));
		} else if (replace_unrecognized) {
			tokens.emplace_back("stand");
		}
	}
	return tokens;
}

export class SkeletalModelInstance {
  public:
	std::shared_ptr<mdx::MDX> model;

	// Todo, with validate() we ensure all MDXs have at least one sequence, so this could be a size_t
	int sequence_index = 0; // can be -1 if not animating
	// Todo can this be negative?
	int current_frame = 0;

	glm::mat4 matrix = glm::mat4(1.f);

	std::vector<CurrentKeyFrame> current_keyframes;
	std::vector<RenderNode> render_nodes;
	std::vector<glm::mat4> world_matrices;

	ParticleEmitter2Simulation particles;
	bool sequence_just_started = true;

	/// true: the instance matrix (update_location) moves the emitters too. false: they stay at the model's own place.
	bool emitters_follow_matrix = false;
	/// false: the emitters spawn nothing and store nothing for later; live particles move on.
	bool particle_emission = true;
	/// Multiplies emitter gravity and the drawn particle size. Model-space emitters that follow the matrix get the matrix scale on
	/// top, so their gravity grows with the square, as in WarMash.
	float particle_scale = 1.f;
	/// Length of one model unit in the space `matrix` leads to: 1 in the model views, 1/128 on the map (update_map_location). It sizes
	/// the particles and the gravity of world-space emitters; model-space gravity gets it from the matrix.
	float particle_unit_scale = 1.f;
	/// Multiplies the drawn particle colour and alpha.
	glm::vec4 particle_tint = glm::vec4(1.f);

	std::vector<std::string> required_animation_names;

	/// The time global-sequence tracks run on. Unset (normal use): the wall clock. Set for a repeatable pose.
	std::optional<long long> global_time_ms;

	/// The camera that camera-facing nodes turn to (camera_basis_from_view of the view drawing this instance). Set it before update() in
	/// the same frame, after the camera moved. Unset: the global map camera, with the billboard rules chosen by the switch below.
	std::optional<glm::mat3> camera_basis;

	/// The switch for instances without a camera_basis (map units, items and doodads, brushes, click helpers). false: they keep the
	/// billboard math HiveWE had before WarMash's rules (local rotation and lock axes ignored). true: they get WarMash's rules with the
	/// map camera, like the Model Editor views.
	static constexpr bool warmash_billboards_without_camera_basis = false;

	/// Whether update() poses camera-facing nodes with WarMash's rules (billboard_rotation) rather than the earlier math.
	bool uses_warmash_billboards() const {
		return camera_basis.has_value() || warmash_billboards_without_camera_basis;
	}

	/// The basis the next update() turns camera-facing nodes to.
	glm::mat3 effective_camera_basis() const {
		return camera_basis.value_or(glm::mat3(camera.view_inverse));
	}

	/// Rotation of the instance (update_location), the parent rotation of root nodes under WarMash's rules.
	glm::quat instance_rotation = glm::quat(1.f, 0.f, 0.f, 0.f);
	/// World rotation of every node, kept by WarMash's rules only (a product of rotations; scale never enters it).
	std::vector<glm::quat> world_rotations;
	/// Each node's parent, or -1 for a root or a parent id that names no other node.
	std::vector<std::int32_t> parents;
	/// Every node once, parents first (parent_first_order). Built once, so updating allocates nothing.
	std::vector<std::uint32_t> update_order;

	long long global_clock_ms() const {
		if (global_time_ms) {
			return *global_time_ms;
		}
		return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
	}

	SkeletalModelInstance() = default;

	explicit SkeletalModelInstance(const std::shared_ptr<mdx::MDX>& model, std::vector<std::string>&& required_animation_names = {}) :
		model(model),
		required_animation_names(required_animation_names) {
		const size_t node_count = skeleton_node_count(*model);

		// ToDo: for each camera: add camera source node to renderNodes
		render_nodes.resize(node_count);
		world_matrices.resize(node_count);
		world_rotations.resize(node_count, glm::quat(1.f, 0.f, 0.f, 0.f));
		model->for_each_node([&](const mdx::Node& node) {
			// Seen it happen with Emmitter1, is this an error in the model?
			// ToDo purge (when adding a validation layer or just crashing)
			// Map models never pass MDX::render_problem, so an id past the slots is skipped here rather than written past them.
			if (node.id < 0 || static_cast<size_t>(node.id) >= node_count) {
				return;
			}

			const glm::vec3 pivot = static_cast<size_t>(node.id) < model->pivots.size() ? model->pivots[node.id] : glm::vec3(0.f);
			render_nodes[node.id] = RenderNode(node, pivot);
		});

		// A slot without a node is skipped by every loop; a parent id that names none (or the node itself) makes a root.
		parents.assign(node_count, -1);
		for (size_t i = 0; i < node_count; ++i) {
			if (!render_nodes[i].node) {
				continue;
			}
			const int parent = render_nodes[i].node->parent_id;
			if (parent >= 0 && static_cast<size_t>(parent) < node_count && static_cast<size_t>(parent) != i && render_nodes[parent].node) {
				parents[i] = parent;
			}
		}
		update_order = parent_first_order(parents);

		current_keyframes.resize(model->unique_tracks);

		particles.init(*model);

		set_sequence("stand");
	}

	void update_location(const glm::vec3 position, const glm::quat& rotation, const glm::vec3& scale) {
		// glm::quat() is all zeros, which the matrix below turns into no rotation: keep the same meaning for the node rotations.
		instance_rotation = glm::dot(rotation, rotation) > 0.f ? rotation : glm::quat(1.f, 0.f, 0.f, 0.f);
		from_rotation_translation_scale_origin(rotation, position, scale, matrix, glm::vec3(0, 0, 0));
	}

	void update_location(const glm::vec3 position, const float angle, const glm::vec3& scale) {
		const glm::quat rotation = glm::angleAxis(angle, glm::vec3(0, 0, 1));
		instance_rotation = rotation;
		from_rotation_translation_scale_origin(rotation, position, scale, matrix, glm::vec3(0, 0, 0));
	}

	/// Map view units per model unit: one terrain tile is 128 model units.
	static constexpr float map_units_per_model_unit = 1.f / 128.f;

	/// update_location for a model placed on the map, where `scale` is the matrix scale (so it includes map_units_per_model_unit): the
	/// emitters move with the instance and the particles take the object's own scale (the mean of the three axes).
	void update_map_location(const glm::vec3 position, const glm::quat& rotation, const glm::vec3& scale) {
		update_location(position, rotation, scale);
		emitters_follow_matrix = true;
		particle_unit_scale = map_units_per_model_unit;
		particle_scale = (scale.x + scale.y + scale.z) / 3.f / map_units_per_model_unit;
	}

	void update_map_location(const glm::vec3 position, const float angle, const glm::vec3& scale) {
		update_map_location(position, glm::angleAxis(angle, glm::vec3(0, 0, 1)), scale);
	}

	/// Multiplies a particle's size from the model file to give its drawn size.
	float particle_draw_scale() const {
		return particle_scale * particle_unit_scale;
	}

	/// With advance_frame false the caller owns the time: current_frame is left as set and `delta` only drives the particles.
	/// `wrapped` tells the particle emitters that the caller's own time wrapped, since current_frame is then set before this call.
	void update(const double delta, const bool advance_frame = true, const bool wrapped = false) {
		if (model->sequences.empty() || sequence_index == -1) {
			return;
		}

		// Advance current frame
		const mdx::Sequence& sequence = model->sequences[sequence_index];
		const int frame_before_advance = current_frame;
		//if (sequence.flags & mdx::Sequence::non_looping) {
		//	current_frame = std::min<int>(current_frame + delta * 1000.0, sequence.end_frame);
		//} else {
		if (advance_frame) {
			current_frame += delta * 1000.0;
			if (current_frame > sequence.end_frame) {
				current_frame = sequence.start_frame;
			}
		}
		//}

		const bool sequence_wrapped = sequence_just_started || wrapped || (current_frame < frame_before_advance);
		sequence_just_started = false;

		for (const auto& i : render_nodes) {
			if (!i.node) {
				continue;
			}
			advance_keyframes(i.node->KGTR);
			advance_keyframes(i.node->KGRT);
			advance_keyframes(i.node->KGSC);
		}

		for (const auto& i : model->animations) {
			advance_keyframes(i.KGAC);
			advance_keyframes(i.KGAO);
		}

		for (const auto& i : model->materials) {
			for (const auto& j : i.layers) {
				advance_keyframes(j.KMTA);
				// Add more when required
			}
		}

		advance_emitter_keyframes();

		update_nodes();
		update_particle_emitters2(delta, sequence_wrapped);
	}

	/// The particle part of update(delta, false, wrapped): advances the emitter tracks and the particles but poses no node, and every
	/// emitter sits at the identity. Particle counts, ages and random numbers come out as with update(); positions do not, so use it
	/// only for a stretch whose particles are all gone before they are drawn.
	void update_emitters_only(const double delta, const bool wrapped) {
		if (model->sequences.empty() || sequence_index == -1) {
			return;
		}

		const bool sequence_wrapped = sequence_just_started || wrapped;
		sequence_just_started = false;

		advance_emitter_keyframes();
		update_particle_emitters2(delta, sequence_wrapped, false);
	}

	/// Where emitter `emitter` is in the current pose, for the simulation and the renderer; the identity without a node.
	glm::mat4 emitter_world_matrix(const std::size_t emitter) const {
		if (!emitter_has_node(emitter)) {
			return glm::mat4(1.f);
		}
		const int id = model->emitters2[emitter].node.id;
		// world_matrices[id] is built in skinning convention (no pivot offset when the node is at rest), so append the pivot
		// translation to recover the emitter's actual position.
		const glm::mat4 posed = world_matrices[id] * glm::translate(glm::mat4(1.f), model->pivots[id]);
		return emitters_follow_matrix ? matrix * posed : posed;
	}

	/// Empties the particles and restarts their random numbers (ParticleEmitter2Simulation::init).
	void reset_particles(const std::uint32_t seed = 0) {
		particles.init(*model, seed);
	}

	/// With `posed` false every emitter is simulated at the identity.
	void update_particle_emitters2(const double delta, const bool sequence_wrapped, const bool posed = true) {
		for (size_t i = 0; i < model->emitters2.size(); ++i) {
			const mdx::ParticleEmitter2& e = model->emitters2[i];
			if (!emitter_has_node(i)) {
				continue;
			}

			ParticleEmitter2Simulation::EmitterFrameParams p {};
			p.emission_rate = interpolate_keyframes(e.KP2E, e.emission_rate);
			p.speed = interpolate_keyframes(e.KP2S, e.speed);
			p.variation = interpolate_keyframes(e.KP2R, e.variation);
			p.latitude = glm::radians(interpolate_keyframes(e.KP2L, e.latitude));
			const bool model_space = (e.node.flags & mdx::Node::model_space) != 0;
			p.gravity = interpolate_keyframes(e.KP2G, e.gravity) * particle_scale * (model_space ? 1.f : particle_unit_scale);
			p.width = interpolate_keyframes(e.KP2W, e.width);
			p.length = interpolate_keyframes(e.KP2N, e.length);
			p.visibility = interpolate_keyframes(e.KP2V, 1.0f);
			p.world_matrix = posed ? emitter_world_matrix(i) : glm::mat4(1.f);
			p.sequence_just_wrapped = sequence_wrapped;
			p.emitting = particle_emission;

			particles.update_emitter(i, delta, e, p);
		}
	}

	/// Poses every node, parents first (update_order), so a child never uses its parent's pose of the previous update.
	void update_nodes() {
		assert(sequence_index >= 0 && sequence_index < model->sequences.size());

		if (uses_warmash_billboards()) {
			update_nodes_warmash();
			return;
		}

		const glm::mat3 inverse_model_rotation = glm::transpose(
			glm::mat3 {
				glm::normalize(glm::vec3(matrix[0])),
				glm::normalize(glm::vec3(matrix[1])),
				glm::normalize(glm::vec3(matrix[2])),
			}
		);

		// The billboard math HiveWE had before WarMash's rules (warmash_billboards_without_camera_basis).
		for (const std::uint32_t index : update_order) {
			const RenderNode& node = render_nodes[index];
			if (!node.node) {
				continue;
			}
			const int parent = parents[index];
			const glm::vec3 position = interpolate_keyframes(node.node->KGTR, TRANSLATION_IDENTITY);
			const glm::quat rotation = interpolate_keyframes(node.node->KGRT, ROTATION_IDENTITY);
			const glm::vec3 scale = interpolate_keyframes(node.node->KGSC, SCALE_IDENTITY);

			glm::quat final_rotation = rotation;
			if (node.billboarded) {
				const glm::mat3 cam_world = inverse_model_rotation * glm::mat3(camera.view_inverse);
				const glm::mat3 inverse_camera_world = glm::mat3(cam_world[2], cam_world[0], cam_world[1]);

				if (parent != -1) {
					// Extract and invert parent rotation to keep billboard effect
					const glm::mat4& parent_matrix = world_matrices[parent];
					const glm::vec3 parent_scale = glm::vec3(
						glm::length(glm::vec3(parent_matrix[0])),
						glm::length(glm::vec3(parent_matrix[1])),
						glm::length(glm::vec3(parent_matrix[2]))
					);
					const glm::mat3 parent_rotation = glm::mat3(
						glm::vec3(parent_matrix[0]) / parent_scale.x,
						glm::vec3(parent_matrix[1]) / parent_scale.y,
						glm::vec3(parent_matrix[2]) / parent_scale.z
					);
					final_rotation = glm::quat_cast(glm::transpose(parent_rotation)) * glm::quat_cast(inverse_camera_world);
				} else {
					final_rotation = glm::quat_cast(inverse_camera_world);
				}
			}

			from_rotation_translation_scale_origin(final_rotation, position, scale, world_matrices[index], node.pivot);

			if (parent != -1) {
				world_matrices[index] = world_matrices[parent] * world_matrices[index];
			}
		}
	}

	/// WarMash's node rules (SkeletalNode): world rotation = parent world rotation * the node's rotation, camera-facing nodes turned by
	/// billboard_rotation to effective_camera_basis(), world matrix = parent world matrix * local matrix. Allocates nothing.
	void update_nodes_warmash() {
		const glm::mat3 basis = effective_camera_basis();
		for (const std::uint32_t index : update_order) {
			const RenderNode& node = render_nodes[index];
			if (!node.node) {
				continue;
			}
			const int parent = parents[index];
			const glm::vec3 position = interpolate_keyframes(node.node->KGTR, TRANSLATION_IDENTITY);
			const glm::quat local = interpolate_keyframes(node.node->KGRT, ROTATION_IDENTITY);
			const glm::vec3 scale = interpolate_keyframes(node.node->KGSC, SCALE_IDENTITY);

			const BillboardMode mode = billboard_mode(node.node->flags);
			const glm::quat& parent_world = parent == -1 ? instance_rotation : world_rotations[parent];
			const glm::quat rotation = billboard_rotation(mode, local, parent_world, basis);
			world_rotations[index] = parent_world * rotation;

			from_rotation_translation_scale_origin(rotation, position, scale, world_matrices[index], node.pivot);
			if (mode == BillboardMode::lock_x) {
				mirror_own_z(world_matrices[index], node.pivot);
			}
			if (parent != -1) {
				world_matrices[index] = world_matrices[parent] * world_matrices[index];
			}
		}
	}

	/// How exactly node `index` faces the camera of the last update: the cosine between the drawn axis its rule turns and where that
	/// axis should point (1 is exact). Full: +X against the camera basis turned by the local rotation (the back axis when that is
	/// none). Lock X, Y, Z: +Y, +X, +X against the camera direction projected onto the plane across the locked axis. Measured on the
	/// drawn matrix (instance matrix times world matrix). Nothing for a node that does not face the camera, or whose matrix is scaled
	/// unevenly or to nothing, or whose locked axis points at the camera.
	std::optional<float> billboard_facing(const std::size_t index) const {
		if (index >= render_nodes.size() || !render_nodes[index].node) {
			return std::nullopt;
		}
		const mdx::Node& node = *render_nodes[index].node;
		const BillboardMode mode = billboard_mode(node.flags);
		if (mode == BillboardMode::none) {
			return std::nullopt;
		}
		const glm::mat3 drawn = glm::mat3(matrix) * glm::mat3(world_matrices[index]);
		const glm::vec3 lengths(glm::length(drawn[0]), glm::length(drawn[1]), glm::length(drawn[2]));
		const float shortest = std::min({ lengths.x, lengths.y, lengths.z });
		const float longest = std::max({ lengths.x, lengths.y, lengths.z });
		if (!(shortest > 1e-6f) || longest / shortest - 1.f > 1e-3f) {
			return std::nullopt;
		}
		const glm::vec3 x = drawn[0] / lengths.x;
		const glm::vec3 y = drawn[1] / lengths.y;
		const glm::vec3 z = drawn[2] / lengths.z;
		const glm::mat3 basis = effective_camera_basis();
		const glm::vec3 back = basis[2];
		if (mode == BillboardMode::full) {
			const glm::quat local = uses_warmash_billboards() ? interpolate_keyframes(node.KGRT, ROTATION_IDENTITY) : ROTATION_IDENTITY;
			// The facing turn maps (a, b, c) to (b, c, a): model +X to the back axis, +Y to right, +Z to up.
			const glm::vec3 turned = glm::normalize(local) * glm::vec3(1.f, 0.f, 0.f);
			return glm::dot(x, glm::normalize(basis * glm::vec3(turned.y, turned.z, turned.x)));
		}
		const glm::vec3 axis = mode == BillboardMode::lock_x ? x : mode == BillboardMode::lock_y ? y : z;
		const glm::vec3 across = back - glm::dot(back, axis) * axis;
		if (!(glm::length(across) > 1e-4f)) {
			return std::nullopt;
		}
		return glm::dot(mode == BillboardMode::lock_x ? y : x, glm::normalize(across));
	}

	// Sets the current sequence to sequence_index and recalculates required keyframe data
	void set_sequence(const int sequence_index) {
		this->sequence_index = sequence_index;
		current_frame = model->sequences[sequence_index].start_frame;
		sequence_just_started = true;

		for (const auto& i : render_nodes) {
			if (!i.node) {
				continue;
			}
			calculate_sequence_extents(i.node->KGTR);
			calculate_sequence_extents(i.node->KGRT);
			calculate_sequence_extents(i.node->KGSC);
		}

		for (const auto& i : model->animations) {
			calculate_sequence_extents(i.KGAC);
			calculate_sequence_extents(i.KGAO);
		}

		for (const auto& i : model->materials) {
			for (const auto& j : i.layers) {
				calculate_sequence_extents(j.KMTA);
				// Add more when required
			}
		}

		for (const auto& i : model->emitters2) {
			calculate_sequence_extents(i.KP2S);
			calculate_sequence_extents(i.KP2R);
			calculate_sequence_extents(i.KP2L);
			calculate_sequence_extents(i.KP2G);
			calculate_sequence_extents(i.KP2E);
			calculate_sequence_extents(i.KP2N);
			calculate_sequence_extents(i.KP2W);
			calculate_sequence_extents(i.KP2V);
		}
	}

	// True if `name` contains at least one WC3-recognized animation token. Lets callers filter
	// out sequences like "nothing" that the set_sequence tiebreaker may otherwise pick over a
	// recognized-but-mismatched name (e.g. "Birth" when asking for "stand").
	static bool sequence_name_has_recognized_token(const std::string_view name) {
		return !tokenize_sequence_name(name, false).empty();
	}

	// True if the sequence has the uninitialized-extent sentinel (BoundRadius == 0, min/max swapped
	// to +/-FLT_MAX). Spell models like FlameStrike ship empty "stand"/"death" placeholders that
	// match by name but have no animated content — previews should fall back to "birth".
	static bool sequence_has_empty_extent(const mdx::Sequence& sequence) {
		return sequence.extent.bounds_radius == 0.f
		    && sequence.extent.minimum.x > sequence.extent.maximum.x;
	}

	// Adjust the skeleton's current sequence to one suited for a static/looping preview. The
	// constructor's `set_sequence("stand")` works for unit models but for spell effects with no
	// "stand" sequence its random tiebreaker can land on a "death" sequence whose Visibility
	// track holds the emitters at 0 which is an empty thumbnail. We want to keep a suitable stand and
	// otherwise prefer a Birth-named sequence, otherwise any suitable sequence, otherwise leave it.
	static void pick_preview_sequence(SkeletalModelInstance& skeleton, const mdx::MDX& mdx) {
		auto suitable = [&](size_t i) {
			const auto& s = mdx.sequences[i];
			return sequence_name_has_recognized_token(s.name) && !sequence_has_empty_extent(s);
		};
		auto lower_name = [](const mdx::Sequence& s) {
			std::string out = s.name;
			std::ranges::transform(out, out.begin(), [](unsigned char c) { return std::tolower(c); });
			return out;
		};

		const int current = skeleton.sequence_index;
		const bool current_valid = current >= 0 && current < static_cast<int>(mdx.sequences.size());

		if (current_valid && suitable(current) && lower_name(mdx.sequences[current]).contains("stand")) {
			return;
		}

		for (size_t i = 0; i < mdx.sequences.size(); ++i) {
			if (suitable(i) && lower_name(mdx.sequences[i]).contains("birth")) {
				skeleton.set_sequence(static_cast<int>(i));
				return;
			}
		}

		if (current_valid && suitable(current)) {
			return;
		}

		for (size_t i = 0; i < mdx.sequences.size(); ++i) {
			if (suitable(i)) {
				skeleton.set_sequence(static_cast<int>(i));
				return;
			}
		}
	}

	/// Set sequence by name, matching the WC3 (Reforged) token-based selection rules.
	///
	/// The request is split into whitespace-delimited substrings; unrecognized substrings are
	/// replaced by "stand". Each animation in the model is tokenized the same way, but
	/// unrecognized substrings are dropped. For every candidate we count tokens that match the
	/// request (order-insensitive) and tokens that do not. The best match is the animation with
	/// the most matches; ties are broken by fewest non-matches. Among remaining ties one is
	/// picked at random, weighted by the per-sequence Rarity (uniform when all rarities are 0).
	///
	/// Special case: if the request has at least two recognized tokens and the first is
	/// "cinematic", we first try an exact full-string (case-insensitive) name match before
	/// falling back to the standard tokenized selection.
	void set_sequence(const std::string& sequence_name) {
		const auto& sequences = model->sequences;
		if (sequences.empty()) {
			return;
		}

		// Cinematic special-case: arg with 2+ recognized tokens whose first recognized token is
		// "cinematic" attempts a full-string match before falling back to tokenized selection.
		const auto recognized_request = tokenize_sequence_name(sequence_name, false);
		if (recognized_request.size() >= 2 && recognized_request.front() == "cinematic") {
			const std::string lower_request = to_lowercase_copy(sequence_name);
			for (size_t i = 0; i < sequences.size(); i++) {
				if (to_lowercase_copy(sequences[i].name) == lower_request) {
					set_sequence(static_cast<int>(i));
					return;
				}
			}
		}

		std::vector<std::string> request_tokens = tokenize_sequence_name(sequence_name, true);
		if (request_tokens.empty()) {
			request_tokens.emplace_back("stand");
		}

		struct Candidate {
			int index;
			int matches;
			int mismatches;
			float rarity;
		};
		std::vector<Candidate> candidates;
		candidates.reserve(sequences.size());

		for (size_t i = 0; i < sequences.size(); i++) {
			const std::string lower_name = to_lowercase_copy(sequences[i].name);

			bool meets_required = true;
			for (const auto& req : required_animation_names) {
				if (!lower_name.contains(req)) {
					meets_required = false;
					break;
				}
			}
			if (!meets_required) {
				continue;
			}

			const auto anim_tokens = tokenize_sequence_name(lower_name, false);

			int matches = 0;
			int mismatches = 0;
			for (const auto& tok : anim_tokens) {
				if (std::ranges::find(request_tokens, tok) != request_tokens.end()) {
					matches++;
				} else {
					mismatches++;
				}
			}

			candidates.push_back({static_cast<int>(i), matches, mismatches, sequences[i].rarity});
		}

		if (candidates.empty()) {
			return;
		}

		int best_matches = -1;
		int best_mismatches = std::numeric_limits<int>::max();
		for (const auto& c : candidates) {
			if (c.matches > best_matches || (c.matches == best_matches && c.mismatches < best_mismatches)) {
				best_matches = c.matches;
				best_mismatches = c.mismatches;
			}
		}

		std::vector<Candidate> winners;
		for (const auto& c : candidates) {
			if (c.matches == best_matches && c.mismatches == best_mismatches) {
				winners.push_back(c);
			}
		}

		int chosen = winners.front().index;
		if (winners.size() > 1) {
			static thread_local std::mt19937 rng{std::random_device{}()};

			float total_weight = 0.f;
			for (const auto& w : winners) {
				total_weight += w.rarity;
			}

			if (total_weight > 0.f) {
				std::uniform_real_distribution<float> dist(0.f, total_weight);
				float roll = dist(rng);
				for (const auto& w : winners) {
					roll -= w.rarity;
					if (roll <= 0.f) {
						chosen = w.index;
						break;
					}
				}
			} else {
				std::uniform_int_distribution<size_t> dist(0, winners.size() - 1);
				chosen = winners[dist(rng)].index;
			}
		}

		set_sequence(chosen);
	}

  private:
	/// Whether emitter `emitter` names a node this skeleton has a matrix and a pivot for. Other emitters are never simulated.
	bool emitter_has_node(const std::size_t emitter) const {
		if (emitter >= model->emitters2.size()) {
			return false;
		}
		const int id = model->emitters2[emitter].node.id;
		return id >= 0 && static_cast<std::size_t>(id) < world_matrices.size() && static_cast<std::size_t>(id) < model->pivots.size();
	}

	void advance_emitter_keyframes() {
		for (const auto& i : model->emitters2) {
			advance_keyframes(i.KP2S);
			advance_keyframes(i.KP2R);
			advance_keyframes(i.KP2L);
			advance_keyframes(i.KP2G);
			advance_keyframes(i.KP2E);
			advance_keyframes(i.KP2N);
			advance_keyframes(i.KP2W);
			advance_keyframes(i.KP2V);
		}
	}

  public:
	template<typename T>
	void calculate_sequence_extents(const mdx::TrackHeader<T>& header) {
		if (header.id == -1) {
			return;
		}

		const mdx::Sequence& sequence = model->sequences[sequence_index];
		int local_sequence_start = sequence.start_frame;
		int local_sequence_end = sequence.end_frame;

		if (header.global_sequence_ID >= 0 && model->global_sequences.size()) {
			local_sequence_start = 0;
			local_sequence_end = model->global_sequences[header.global_sequence_ID];
		}

		CurrentKeyFrame& current = current_keyframes[header.id];
		current.start = -1;
		current.right = -1;

		// Find the sequence start and end tracks, these are not always exactly at the sequence start/end
		for (int i = 0; i < header.tracks.size(); i++) {
			const mdx::Track<T>& track = header.tracks[i];

			if (track.frame > local_sequence_end) {
				break;
			}

			if (track.frame >= local_sequence_start && current.start == -1) {
				current.start = i;
			}

			current.end = i;
		}

		// Set the starting left/right track index
		if (current.start != -1) {
			current.left = current.start;

			if (current.end > current.start) {
				current.right = current.left + 1;
			} else {
				current.right = current.left;
			}
		}
	}

	template<typename T>
	void advance_keyframes(const mdx::TrackHeader<T>& header) {
		if (header.id == -1) {
			return;
		}
		CurrentKeyFrame& current = current_keyframes[header.id];

		int local_current_frame = current_frame;

		if (header.global_sequence_ID >= 0 && model->global_sequences.size()) {
			int local_sequence_end = model->global_sequences[header.global_sequence_ID];
			if (local_sequence_end == 0) {
				local_current_frame = 0;
			} else {
				local_current_frame = global_clock_ms() % local_sequence_end;
			}
		}

		// If there are no tracks in sequence
		if (current.start == -1) {
			return;
		}

		// If there is only 1 track
		if (current.start == current.end) {
			return;
		}

		// Detect if we looped
		if (header.tracks[current.left].frame > local_current_frame) {
			current.left = current.start;
			current.right = current.start + 1;
		}

		// Scan till we find two tracks
		while (header.tracks[current.right].frame < local_current_frame) {
			current.left = current.right;
			current.right++;

			// Reached last keyframe
			if (current.right > current.end) {
				break;
			}

			// No need for interpolation if current_frame is exactly on a track
			if (header.tracks[current.right].frame == local_current_frame) {
				current.left = current.right;
			}
		}

		// The first/last tracks are not always exactly at the sequence start/end
		const bool past_end = header.tracks[current.end].frame < local_current_frame;
		const bool before_start = header.tracks[current.start].frame > local_current_frame;
		if (past_end || before_start) {
			current.left = current.end;
			current.right = current.start;
		}
	}

	// Returns RGB instead of BGR as Blizzard used internally
	glm::vec3 get_geoset_animation_color(const mdx::GeosetAnimation& animation) const {
		// bgr to rgb
		const auto animation_color = glm::vec3(animation.color.b, animation.color.g, animation.color.r);
		const auto interpolated_color = interpolate_keyframes<glm::vec3>(animation.KGAC, animation_color);
		// rgb to bgr
		return glm::vec3(interpolated_color.b, interpolated_color.g, interpolated_color.r);
	}

	float get_geoset_animation_visiblity(const mdx::GeosetAnimation& animation) const {
		return interpolate_keyframes(animation.KGAO, animation.alpha);
	}

	float get_layer_visiblity(const mdx::Layer& layer) const {
		return interpolate_keyframes(layer.KMTA, layer.alpha);
	}

	template<typename T>
	T interpolate_keyframes(const mdx::TrackHeader<T>& header, const T& default_value) const {
		if (header.id == -1) {
			return default_value;
		}

		const CurrentKeyFrame& current = current_keyframes[header.id];
		const mdx::Sequence& sequence = model->sequences[sequence_index];

		int local_current_frame = current_frame;
		int local_sequence_start = sequence.start_frame;
		int local_sequence_end = sequence.end_frame;

		if (header.global_sequence_ID >= 0 && model->global_sequences.size()) {
			local_sequence_start = 0;
			local_sequence_end = model->global_sequences[header.global_sequence_ID];
			if (local_sequence_end == 0) {
				local_current_frame = 0;
			} else {
				local_current_frame = global_clock_ms() % local_sequence_end;
			}
		}

		// If there are no tracks in sequence
		if (current.start == -1) {
			return default_value;
		}

		// If there is only 1 track
		if (current.start == current.end) {
			return header.tracks[current.left].value;
		}

		const T ceil_in_tan = header.tracks[current.right].inTan;
		const T floor_out_tan = header.tracks[current.left].outTan;

		int floor_time = header.tracks[current.left].frame;
		const int ceil_time = header.tracks[current.right].frame;
		const T floor_value = header.tracks[current.left].value;
		const T ceil_value = header.tracks[current.right].value;

		// This is the implementation that correctly handles missing start/end frames.
		// The game and WE however have a buggy implementation which is the one we end up using for compatibility
		// float t;
		// if (ceil_time - floor_time < 0) {
		//	int duration = (local_sequence_end - floor_time) + (ceil_time - local_sequence_start);

		//	if (local_current_frame > floor_time) {
		//		t = (local_current_frame - floor_time) / (float)duration;
		//	} else {
		//		t = (local_current_frame - local_sequence_start + (local_sequence_end - floor_time)) / (float)duration;
		//	}
		//} else {
		//	t = (local_current_frame - floor_time) / static_cast<float>(ceil_time - floor_time);
		//}

		// The (incorrect) implementation both the game and WE use
		int time_between_frames = ceil_time - floor_time;
		if (time_between_frames < 0) {
			time_between_frames += (local_sequence_end - local_sequence_start);
			if (local_current_frame < floor_time) {
				floor_time = ceil_time;
			}
		}
		const float t = time_between_frames == 0 ? 0.f : ((local_current_frame - floor_time) / static_cast<float>(time_between_frames));

		return interpolate(floor_value, floor_out_tan, ceil_in_tan, ceil_value, t, static_cast<int>(header.interpolation_type));
	}
};
