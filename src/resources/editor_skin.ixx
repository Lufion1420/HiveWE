export module EditorSkin;

import std;
import MDX;

/// Vertex skinning of the Model Editor renderer (EditableMesh and the editable_mesh_sd/hd shaders) and of the map renderer
/// (SkinnedMesh and the skinned_mesh shaders), GL-free so tests reach it.
export namespace editor_skin {
	/// Node matrices the bone buffer can hold: indices are 16 bits.
	constexpr std::size_t max_nodes = 65536;
	/// Influences per vertex. An SD matrix group of more nodes uses its first 8 (WarMash: SetupGeosets).
	constexpr std::size_t max_influences = 8;

	/// One vertex: 8 node indices and 8 weights, 24 bytes, read by the shaders as uvec4 (two indices per component) and uvec2 (four
	/// weights per component).
	struct VertexSkin {
		std::array<std::uint16_t, max_influences> indices {};
		std::array<std::uint8_t, max_influences> weights {};
	};
	static_assert(sizeof(VertexSkin) == 24);

	/// Why `geoset` cannot be skinned against `node_count` node matrices without reading past an array, or nothing.
	/// HD (SKIN): 8 entries per vertex, indices below node_count, weights at most 255. SD: a matrix group for every vertex group, no empty
	/// group, the groups within MATS, and every index a vertex uses below node_count. A geoset without vertex groups follows node 0.
	std::optional<std::string> geoset_problem(const mdx::Geoset& geoset, const std::size_t node_count) {
		if (node_count > max_nodes) {
			return std::format("{} nodes, more than the {} the renderer holds", node_count, max_nodes);
		}
		const std::size_t vertices = geoset.vertices.size();
		if (!geoset.skin.empty()) {
			if (geoset.skin.size() != vertices * 8) {
				return std::format("{} skin entries for {} vertices", geoset.skin.size(), vertices);
			}
			for (std::size_t i = 0; i < geoset.skin.size(); ++i) {
				if (i % 8 < 4 && geoset.skin[i] >= node_count) {
					return std::format("a skin index {} of {} nodes", geoset.skin[i], node_count);
				}
				if (i % 8 >= 4 && geoset.skin[i] > 255) {
					return std::format("a skin weight {}", geoset.skin[i]);
				}
			}
			return std::nullopt;
		}
		if (geoset.vertex_groups.empty()) {
			return node_count == 0 && vertices != 0 ? std::optional<std::string>("vertices but no node") : std::nullopt;
		}
		if (geoset.vertex_groups.size() < vertices) {
			return std::format("{} vertex groups for {} vertices", geoset.vertex_groups.size(), vertices);
		}
		std::size_t offset = 0;
		for (const std::uint32_t size : geoset.matrix_groups) {
			if (size == 0) {
				return std::string("an empty matrix group");
			}
			if (size > geoset.matrix_indices.size() - std::min(offset, geoset.matrix_indices.size())) {
				return std::format("matrix groups past the {} matrix indices", geoset.matrix_indices.size());
			}
			for (std::size_t j = 0; j < std::min<std::size_t>(size, max_influences); ++j) {
				if (geoset.matrix_indices[offset + j] >= node_count) {
					return std::format("a matrix index {} of {} nodes", geoset.matrix_indices[offset + j], node_count);
				}
			}
			offset += size;
		}
		for (std::size_t v = 0; v < vertices; ++v) {
			if (geoset.vertex_groups[v] >= geoset.matrix_groups.size()) {
				return std::format("a vertex in matrix group {} of {}", geoset.vertex_groups[v], geoset.matrix_groups.size());
			}
		}
		return std::nullopt;
	}

	/// One VertexSkin per vertex. HD: the 4 indices and weights of SKIN as they are (the shader divides by 255). SD: the first 8 nodes
	/// of the vertex's matrix group with weight 1 each (the shader averages, so a node listed twice counts twice). Throws
	/// std::runtime_error with geoset_problem's text when the geoset cannot be skinned.
	std::vector<VertexSkin> pack(const mdx::Geoset& geoset, const std::size_t node_count) {
		if (const auto problem = geoset_problem(geoset, node_count)) {
			throw std::runtime_error("The model's skinning does not fit the renderer: " + *problem);
		}
		const std::size_t vertices = geoset.vertices.size();
		std::vector<VertexSkin> packed(vertices);
		if (!geoset.skin.empty()) {
			for (std::size_t v = 0; v < vertices; ++v) {
				for (std::size_t j = 0; j < 4; ++j) {
					packed[v].indices[j] = geoset.skin[v * 8 + j];
					packed[v].weights[j] = static_cast<std::uint8_t>(geoset.skin[v * 8 + 4 + j]);
				}
			}
			return packed;
		}
		if (geoset.vertex_groups.empty()) {
			for (VertexSkin& skin : packed) {
				skin.weights[0] = 1;
			}
			return packed;
		}
		std::vector<VertexSkin> groups;
		groups.reserve(geoset.matrix_groups.size());
		std::size_t offset = 0;
		for (const std::uint32_t size : geoset.matrix_groups) {
			VertexSkin& group = groups.emplace_back();
			for (std::size_t j = 0; j < std::min<std::size_t>(size, max_influences); ++j) {
				group.indices[j] = static_cast<std::uint16_t>(geoset.matrix_indices[offset + j]);
				group.weights[j] = 1;
			}
			offset += size;
		}
		for (std::size_t v = 0; v < vertices; ++v) {
			packed[v] = groups[geoset.vertex_groups[v]];
		}
		return packed;
	}

	/// A geoset packed for the map renderer, which draws what it can of a damaged model instead of refusing it.
	struct MapSkin {
		std::vector<VertexSkin> skin;
		/// The highest node a weight uses, plus 1 (at least 1): the node matrices the geoset needs.
		std::size_t bone_count = 1;
		/// true: the weights are 1 each and the shader averages them. false: HD weights out of 255.
		bool average = true;
		/// Why the whole geoset follows node 0 instead of its own skinning (geoset_problem's text), or nothing.
		std::optional<std::string> problem;
	};

	/// pack() that never refuses a geoset: when geoset_problem reports something, every vertex follows node 0 and one line naming
	/// `model` is logged. `node_count` is at least 1 for a loaded model (MDX::validate adds a bone to a model without one); with 0 the
	/// result still says bone_count 1, so the caller must not upload more matrices than it has.
	MapSkin pack_for_map(const mdx::Geoset& geoset, const std::size_t node_count, const std::string_view model) {
		MapSkin result;
		result.problem = geoset_problem(geoset, node_count);
		if (result.problem) {
			std::println("{}: a geoset follows node 0, {}", model, *result.problem);
			result.skin.resize(geoset.vertices.size());
			for (VertexSkin& vertex : result.skin) {
				vertex.weights[0] = 1;
			}
			return result;
		}
		result.skin = pack(geoset, node_count);
		result.average = geoset.skin.empty();
		for (const VertexSkin& vertex : result.skin) {
			for (std::size_t j = 0; j < max_influences; ++j) {
				// The shaders do not read the matrix of an influence without weight.
				if (vertex.weights[j] != 0) {
					result.bone_count = std::max(result.bone_count, std::size_t { vertex.indices[j] } + 1);
				}
			}
		}
		return result;
	}
}
