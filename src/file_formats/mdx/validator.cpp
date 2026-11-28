module;

module MDX;

import std;

namespace mdx {
	void MDX::validate() {
		// Remove geoset animations that reference non-existing geosets
		for (size_t i = animations.size(); i-- > 0;) {
			if (animations[i].geoset_id >= geosets.size()) {
				animations.erase(animations.begin() + i);
			}
		}

		size_t node_count = bones.size() +
							lights.size() +
							help_bones.size() +
							attachments.size() +
							emitters1.size() +
							emitters2.size() +
							ribbons.size() +
							event_objects.size() +
							collision_shapes.size() +
							corn_emitters.size();

		// If there are no bones we have to add one to prevent crashing and stuff.
		if (bones.empty()) {
			Bone bone{};
			bone.node.parent_id = -1;
			bone.node.id = node_count++;
			bones.push_back(bone);
		}

		// ———————————No sequences?———————————
		// ⣞⢽⢪⢣⢣⢣⢫⡺⡵⣝⡮⣗⢷⢽⢽⢽⣮⡷⡽⣜⣜⢮⢺⣜⢷⢽⢝⡽⣝
		//⠸⡸⠜⠕⠕⠁⢁⢇⢏⢽⢺⣪⡳⡝⣎⣏⢯⢞⡿⣟⣷⣳⢯⡷⣽⢽⢯⣳⣫⠇
		//⠀⠀⢀⢀⢄⢬⢪⡪⡎⣆⡈⠚⠜⠕⠇⠗⠝⢕⢯⢫⣞⣯⣿⣻⡽⣏⢗⣗⠏⠀
		//⠀⠪⡪⡪⣪⢪⢺⢸⢢⢓⢆⢤⢀⠀⠀⠀⠀⠈⢊⢞⡾⣿⡯⣏⢮⠷⠁⠀⠀
		//⠀⠀⠀⠈⠊⠆⡃⠕⢕⢇⢇⢇⢇⢇⢏⢎⢎⢆⢄⠀⢑⣽⣿⢝⠲⠉⠀⠀⠀⠀
		//⠀⠀⠀⠀⠀⡿⠂⠠⠀⡇⢇⠕⢈⣀⠀⠁⠡⠣⡣⡫⣂⣿⠯⢪⠰⠂⠀⠀⠀⠀
		//⠀⠀⠀⠀⡦⡙⡂⢀⢤⢣⠣⡈⣾⡃⠠⠄⠀⡄⢱⣌⣶⢏⢊⠂⠀⠀⠀⠀⠀⠀
		//⠀⠀⠀⠀⢝⡲⣜⡮⡏⢎⢌⢂⠙⠢⠐⢀⢘⢵⣽⣿⡿⠁⠁⠀⠀⠀⠀⠀⠀⠀
		//⠀⠀⠀⠀⠨⣺⡺⡕⡕⡱⡑⡆⡕⡅⡕⡜⡼⢽⡻⠏⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀
		//⠀⠀⠀⠀⣼⣳⣫⣾⣵⣗⡵⡱⡡⢣⢑⢕⢜⢕⡝⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀
		//⠀⠀⠀⣴⣿⣾⣿⣿⣿⡿⡽⡑⢌⠪⡢⡣⣣⡟⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀
		//⠀⠀⠀⡟⡾⣿⢿⢿⢵⣽⣾⣼⣘⢸⢸⣞⡟⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀
		//⠀⠀⠀⠀⠁⠇⠡⠩⡫⢿⣝⡻⡮⣒⢽⠋⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀⠀
		//————————————————————————————————————
		if (sequences.empty()) {
			sequences.push_back(Sequence {
				.name = "stand",
				.start_frame = 0,
				.end_frame = 0,
				.movespeed = 0.f,
				.flags = Sequence::Flags::looping,
				.rarity = 0.f,
				.sync_point = 0,
				.extent = extent
			});
		}

		// Can't have zero-sized extents unless you're rendering nothing!
		if (extent.minimum == glm::vec3(0.f) && extent.maximum == glm::vec3(0.f)) {
			calculate_extents();
		}

		// Sometimes (for doodads mostly) the sequence extents are empty (0.0) which messes with culling
		for (auto& i : sequences) {
			if (i.extent.minimum == glm::vec3(0.f) && i.extent.maximum == glm::vec3(0.f)) {
				i.extent = extent;
			}
		}

		// We rely on sortedness for MDX optimization
		std::ranges::sort(sequences, [](const auto& a, const auto& b) {
			return a.start_frame < b.start_frame;
		});

		// Ensure that the pivot buffer is big enough
		pivots.resize(node_count, {});

		// Compact node IDs
		std::vector<int> IDs;
		IDs.reserve(node_count);
		for_each_node([&](mdx::Node& node) {
			if (node.id < 0) {
				std::println("Error: MDX {} node \"{}\" has invalid ID {}", name, node.name, node.id);
				return;
			}
			IDs.push_back(node.id);
		});

		// A map, not a vector indexed by ID: the IDs come from the file, so a damaged one can be huge. An ID or parent ID that names no
		// node becomes 0, as an unfilled vector slot did before.
		std::unordered_map<int, int> remapping;
		for (size_t i = 0; i < IDs.size(); i++) {
			remapping[IDs[i]] = static_cast<int>(i);
		}
		const auto remapped = [&](const int id) {
			const auto found = remapping.find(id);
			return found == remapping.end() ? 0 : found->second;
		};

		for_each_node([&](mdx::Node& node) {
			if (node.id < 0) {
				std::println("Error: Invalid node \"{}\" with ID {}", node.name, node.id);
				return;
			}
			node.id = remapped(node.id);
			if (node.parent_id != -1) {
				node.parent_id = remapped(node.parent_id);
			}
		});

		for (auto& i : geosets) {
			if (i.uv_sets.empty()) {
				std::println("Error: No UV sets in model");
				return;
			}

			if (!i.vertex_groups.empty() && !i.skin.empty()) {
				std::println("Error: Both vertex_groups and skin weights are set");
				return;
			}

			bool same = i.vertices.size() == i.uv_sets.front().size() && i.vertices.size() == i.normals.size();
			if (i.vertex_groups.size() > 0) {
				same = same && i.vertices.size() == i.vertex_groups.size();

				if (!same) {
					std::println("One or more of these are inequal.\nvertices: {}\nuv_sets: {}\nnormals: {}\nvertex_groups: {}", i.vertices.size(), i.uv_sets.front().size(), i.normals.size(), i.vertex_groups.size());
					return;
				}
			} else {
				same = same && i.vertices.size() == i.skin.size() / 8;

				if (!same) {
					std::println("One or more of these are inequal.\nvertices: {}\nuv_sets: {}\nnormals: {}\nskin weights: {}", i.vertices.size(), i.uv_sets.front().size(), i.normals.size(), i.skin.size() / 8);
					return;
				}
			}

			for (const auto& set : i.uv_sets) {
				if (set.empty()) {
					std::println("Error: Empty UV set");
					return;
				}
			}
		}

		// Fix vertex groups that reference non existent matrix groups
		for (auto& i : geosets) {
			// RMS seems to output -1 here sometimes ;(
			if (i.lod == std::numeric_limits<uint32_t>::max()) {
				i.lod = 0;
			}
			for (auto& j : i.vertex_groups) {
				// If no matrix groups exist, we insert one
				if (i.matrix_groups.empty()) {
					i.matrix_groups.push_back(1);
					i.matrix_indices.push_back(0);
				}
				// Don't reference non-existing ones!
				if (j >= i.matrix_groups.size()) {
					j = std::min<uint8_t>(j, i.matrix_groups.size() - 1);
				}
			}
		}
	}

	std::optional<std::string> MDX::render_problem() const {
		// Geometry: what EditableMesh and SkinnedMesh upload per geoset. A per-vertex array may be empty (SD models have no tangents; the
		// upload then passes no data, as it always did) but never shorter than the vertex list. EditableMesh (every Model Editor view:
		// browser, thumbnails, preview, open tabs, Browse Models) uploads only LOD 0 geosets, so the others are never read.
		// Its bone buffer holds one matrix per node slot (u16 indices, so at most 65536), and it uses the first 8 nodes of a matrix
		// group (module EditorSkin; the same rules, as this module cannot import it).
		const std::size_t node_slots = bones.size() + lights.size() + help_bones.size() + attachments.size() + emitters1.size()
			+ emitters2.size() + ribbons.size() + event_objects.size() + collision_shapes.size() + corn_emitters.size();
		if (node_slots > 65536) {
			return std::format("{} nodes, more than the 65536 the renderer holds", node_slots);
		}
		for (std::size_t g = 0; g < geosets.size(); ++g) {
			const Geoset& geoset = geosets[g];
			if (geoset.lod != 0) {
				continue;
			}
			const std::size_t vertices = geoset.vertices.size();
			const auto short_of = [&](const std::size_t size) {
				return size != 0 && size < vertices;
			};
			if (geoset.uv_sets.empty()) {
				return std::format("geoset {} has no UV set", g);
			}
			if (short_of(geoset.uv_sets.front().size()) || short_of(geoset.normals.size()) || short_of(geoset.tangents.size())) {
				return std::format("geoset {} has fewer UVs, normals or tangents than its {} vertices", g, vertices);
			}
			for (const std::uint16_t face : geoset.faces) {
				if (face >= vertices) {
					return std::format("geoset {} has a face on vertex {} of {}", g, face, vertices);
				}
			}
			if (!geoset.skin.empty()) {
				if (geoset.skin.size() != vertices * 8) {
					return std::format("geoset {} has skin weights that do not fit its vertices", g);
				}
				for (std::size_t i = 0; i < geoset.skin.size(); ++i) {
					if (i % 8 < 4 && geoset.skin[i] >= node_slots) {
						return std::format("geoset {} has a skin bone index {} of {} nodes", g, geoset.skin[i], node_slots);
					}
					if (i % 8 >= 4 && geoset.skin[i] > 255) {
						return std::format("geoset {} has a skin weight {} above 255", g, geoset.skin[i]);
					}
				}
				continue;
			}
			// SD bone weights: every vertex group names a matrix group, and every matrix group (1 or more bones) lies within the indices.
			if (short_of(geoset.vertex_groups.size())) {
				return std::format("geoset {} has fewer vertex groups than vertices", g);
			}
			for (const std::uint8_t group : geoset.vertex_groups) {
				if (group >= geoset.matrix_groups.size()) {
					return std::format("geoset {} has a vertex in matrix group {} of {}", g, group, geoset.matrix_groups.size());
				}
			}
			std::uint64_t matrices = 0;
			for (const std::uint32_t group_size : geoset.matrix_groups) {
				if (group_size == 0) {
					return std::format("geoset {} has an empty matrix group", g);
				}
				matrices += group_size;
			}
			if (matrices > geoset.matrix_indices.size()) {
				return std::format("geoset {} has matrix groups of {} bones but {} matrix indices", g, matrices, geoset.matrix_indices.size());
			}
			if (vertices != 0 && node_slots == 0) {
				return std::format("geoset {} has vertices in a model without nodes", g);
			}
			std::size_t offset = 0;
			for (const std::uint32_t group_size : geoset.matrix_groups) {
				for (std::size_t j = 0; j < std::min<std::size_t>(group_size, 8); ++j) {
					if (geoset.matrix_indices[offset + j] >= node_slots) {
						return std::format("geoset {} has the matrix index {} of {} nodes", g, geoset.matrix_indices[offset + j], node_slots);
					}
				}
				offset += group_size;
			}
		}

		// ParticleEmitter2Simulation::init allocates a pool of 1.15 * peak rate * life span particles up front.
		for (std::size_t e = 0; e < emitters2.size(); ++e) {
			float peak_rate = emitters2[e].emission_rate;
			for (const auto& track : emitters2[e].KP2E.tracks) {
				peak_rate = std::max(peak_rate, track.value);
			}
			if (const float capacity = 1.15f * peak_rate * emitters2[e].life_span; capacity > 1'000'000.f) {
				return std::format("particle emitter {} would hold {} particles", e, capacity);
			}
		}

		for (const Texture& texture : textures) {
			if (texture.replaceable_id != 0 && !replaceable_id_to_texture.contains(static_cast<int>(texture.replaceable_id))) {
				return std::format("a texture has the unknown replaceable id {}", texture.replaceable_id);
			}
		}

		// Nodes: SkeletalModelInstance fills one render node per id and leaves any other slot empty, then reads every slot, the parent's
		// matrix and the pivot. So the ids must be 0 to count-1, each once.
		std::vector<const Node*> nodes;
		const auto add = [&](const Node& node) {
			nodes.push_back(&node);
		};
		std::ranges::for_each(bones, [&](const Bone& bone) { add(bone.node); });
		std::ranges::for_each(lights, [&](const Light& light) { add(light.node); });
		std::ranges::for_each(help_bones, add);
		std::ranges::for_each(attachments, [&](const Attachment& attachment) { add(attachment.node); });
		std::ranges::for_each(emitters1, [&](const ParticleEmitter1& emitter) { add(emitter.node); });
		std::ranges::for_each(emitters2, [&](const ParticleEmitter2& emitter) { add(emitter.node); });
		std::ranges::for_each(ribbons, [&](const RibbonEmitter& ribbon) { add(ribbon.node); });
		std::ranges::for_each(event_objects, [&](const EventObject& event) { add(event.node); });
		std::ranges::for_each(collision_shapes, [&](const CollisionShape& shape) { add(shape.node); });
		std::ranges::for_each(corn_emitters, [&](const CornEmitter& emitter) { add(emitter.node); });

		const std::size_t node_count = nodes.size();
		std::vector<bool> seen(node_count, false);
		for (const Node* node : nodes) {
			if (node->id < 0 || static_cast<std::size_t>(node->id) >= node_count || seen[node->id]) {
				return std::format("node \"{}\" has the id {}, not one of 0 to {} used once", node->name, node->id, node_count - 1);
			}
			seen[node->id] = true;
			if (node->parent_id != -1 && (node->parent_id < 0 || static_cast<std::size_t>(node->parent_id) >= node_count)) {
				return std::format("node \"{}\" has the parent id {} of {} nodes", node->name, node->parent_id, node_count);
			}
		}
		if (pivots.size() < node_count) {
			return std::format("{} pivot points for {} nodes", pivots.size(), node_count);
		}
		// A node must not be its own ancestor: walk each parent chain once (iteratively; state 1 = on the chain being walked, 2 = known
		// to end at a root).
		std::vector<int> parent_of(node_count, -1);
		std::vector<const std::string*> name_of(node_count, nullptr);
		for (const Node* node : nodes) {
			parent_of[node->id] = node->parent_id;
			name_of[node->id] = &node->name;
		}
		std::vector<std::uint8_t> state(node_count, 0);
		for (std::size_t start = 0; start < node_count; ++start) {
			int current = static_cast<int>(start);
			while (current != -1 && state[current] == 0) {
				state[current] = 1;
				current = parent_of[current];
			}
			if (current != -1 && state[current] == 1) {
				return std::format("node \"{}\" is its own ancestor", *name_of[current]);
			}
			for (int walked = static_cast<int>(start); walked != -1 && state[walked] == 1; walked = parent_of[walked]) {
				state[walked] = 2;
			}
		}

		// Tracks the skeleton advances and samples: its keyframe slot, the global sequence, and the sequence it reads them in.
		// Without sequences SkeletalModelInstance::update returns early, so node and emitter tracks are never sampled. Geoset animation
		// and layer alpha tracks are: EditableMesh::layer_state samples them whenever sequence_index >= 0, and sequence_index stays 0
		// when there is no sequence to pick, so interpolate_keyframes would read sequences[0]. (MDX::load adds a sequence; from_mdl
		// does not.)
		std::optional<std::string> problem;
		const auto check_track = [&](const auto& header, const bool sampled_without_sequences) {
			if (problem || header.id == -1) {
				return;
			}
			if (header.id < -1 || header.id >= unique_tracks) {
				problem = std::format("a track has the id {} of {}", header.id, unique_tracks);
			} else if (header.global_sequence_ID >= 0 && !global_sequences.empty()
				&& static_cast<std::size_t>(header.global_sequence_ID) >= global_sequences.size()) {
				problem = std::format("a track uses global sequence {} of {}", header.global_sequence_ID, global_sequences.size());
			} else if (sampled_without_sequences && sequences.empty()) {
				problem = std::string("a geoset animation or layer alpha track in a model without sequences");
			}
		};
		for (const Node* node : nodes) {
			check_track(node->KGTR, false);
			check_track(node->KGRT, false);
			check_track(node->KGSC, false);
		}
		for (const GeosetAnimation& animation : animations) {
			check_track(animation.KGAC, true);
			check_track(animation.KGAO, true);
		}
		for (const Material& material : materials) {
			for (const Layer& layer : material.layers) {
				check_track(layer.KMTA, true);
			}
		}
		for (const ParticleEmitter2& emitter : emitters2) {
			for (const auto* track : { &emitter.KP2S, &emitter.KP2R, &emitter.KP2L, &emitter.KP2G, &emitter.KP2E, &emitter.KP2N, &emitter.KP2W,
					 &emitter.KP2V }) {
				check_track(*track, false);
			}
		}
		return problem;
	}
} // namespace mdx