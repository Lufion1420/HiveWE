export module SkinnedMesh;

import std;
import MDX;
import BinaryReader;
import ResourceManager;
import GPUTexture;
import Shader;
import Hierarchy;
import Timer;
import Camera;
import SkeletalModelInstance;
import SkinnedMeshGlobals;
import LayerAnimation;
import EditorSkin;
import Utilities;
import <glm/glm.hpp>;
import <glm/gtc/matrix_transform.hpp>;
import <glm/gtc/quaternion.hpp>;
import <glm/gtc/packing.hpp>;
import <glad/glad.h>;

namespace fs = std::filesystem;

export class SkinnedMesh: public Resource {
  public:
	struct MeshEntry {
		int vertices = 0;
		int indices = 0;
		int base_vertex = 0; // mesh-local
		int base_index = 0; // mesh-local

		int material_id = 0;
		mdx::Extent extent;

		mdx::GeosetAnimation* geoset_anim; // can be nullptr, often

		/// editor_skin::MapSkin::average: the shaders average the weighted nodes instead of dividing by 255.
		bool skin_average = true;
	};

	std::shared_ptr<mdx::MDX> mdx;

	std::vector<MeshEntry> geosets;
	bool has_mesh; // ToDo remove when added support for meshless
	bool has_transparent_layers = false;

  private:
	/// An effect-only model's bounds radii as loaded, per sequence and for the whole model: its `mdx` bounds are grown to hold the
	/// particles (for culling), which would make selection circles several tiles wide.
	std::vector<float> effect_sequence_radii;
	float effect_model_radius = 0.f;

	/// An effect-only model without a radius of its own still gets a visible circle: 0.75 tiles.
	static float effect_radius_or_default(const float radius) {
		return radius > 0.f ? radius : 96.f;
	}

  public:
	/// The radius, in model units, that sizes the selection circle of an object playing sequence `sequence`.
	[[nodiscard]]
	float selection_radius(const size_t sequence) const {
		return sequence < effect_sequence_radii.size() ? effect_radius_or_default(effect_sequence_radii[sequence])
													   : mdx->sequences[sequence].extent.bounds_radius;
	}

	/// selection_radius for the whole model.
	[[nodiscard]]
	float model_selection_radius() const {
		return effect_sequence_radii.empty() ? mdx->extent.bounds_radius : effect_radius_or_default(effect_model_radius);
	}

	uint32_t instance_vertex_count = 0;

	/// Node matrices uploaded per instance: the highest node a weight of any drawn geoset uses, plus 1. Can exceed mdx->bones.size()
	/// (a vertex skinned to a helper or another node).
	uint32_t bone_count = 1;

	// Offsets into the global SkinnedMeshGlobals buffers.
	uint32_t vertex_base = 0;
	uint32_t index_base = 0;
	uint32_t layer_base = 0;
	uint32_t texture_base = 0;

	// Per-mesh GPU buffer used only by the color-coded picking path.
	GLuint bones_ssbo_colored = 0;

	// Mirrors std430 layout in skinned_mesh_*.frag - 8 * uint = 32 bytes per entry.
	struct LayerTextureIds {
		uint32_t albedo; // also serves as SD diffuse
		uint32_t normal;
		uint32_t orm;
		uint32_t emissive;
		uint32_t team_color;
		uint32_t environment;
		uint32_t _pad0;
		uint32_t _pad1;
	};

	// Mirrors std430 layout in skinned_mesh_*.frag - 16 bytes per entry.
	struct LayerParams {
		float alpha_test;
		uint32_t layer_lit;
		uint32_t is_team_color;
		uint32_t _pad;
	};

	struct DrawState {
		GLenum src_factor;
		GLenum dst_factor;
		bool cull_face;
		bool depth_test;
		bool depth_mask;
		auto operator<=>(const DrawState&) const = default;
	};

	struct DrawEntry {
		DrawState state;
		uint32_t count;
		uint32_t first_index; // already global (includes index_base)
		int32_t base_vertex; // already global (includes vertex_base)
		uint32_t layer_index_global; // includes layer_base
		uint32_t layer_index_local; // mesh-local
		int32_t animation_slot = -1; // index into animated_layers, -1 for a layer that does not change with time
		uint32_t run = 0; // opaque entries only: layer_animation::state_runs
		uint32_t skin_average = 1; // MeshEntry::skin_average of the layer's geoset
	};

	/// A layer whose texture or texture coordinates change with time (KMTF, TXAN); RenderManager samples it per instance.
	struct AnimatedLayer {
		const mdx::Layer* layer; // into mdx->materials, which does not change after the load
		uint32_t layer_index_local;
	};
	std::vector<AnimatedLayer> animated_layers;

	// Mirrors std430 LayerAnimationData in skinned_mesh_* - 48 bytes per instance and animated layer.
	struct LayerAnimationData {
		glm::vec2 uv_translation;
		glm::vec2 uv_rotation;
		glm::vec2 uv_scale;
		uint32_t textures[layer_animation::texture_slot_count]; // global texture_handles indices
		uint32_t is_team_color;
	};

	// The entries are in WarMash's order (layer_animation::draw_order): None and Transparent layers in model order in the opaque lists,
	// the others sorted in the transparent lists. A layer that never has a texture to draw is in none of them.
	std::vector<DrawEntry> opaque_entries_hd;
	std::vector<DrawEntry> opaque_entries_sd;
	std::vector<DrawEntry> transparent_entries_hd;
	std::vector<DrawEntry> transparent_entries_sd;

	int skip_count = 0;

	fs::path path;
	std::vector<std::shared_ptr<GPUTexture>> textures;
	bool textures_resident = false;

	std::vector<glm::mat4> render_jobs;
	std::vector<glm::vec3> render_colors;
	std::vector<uint32_t> render_team_color_indexes;
	std::vector<const SkeletalModelInstance*> skeletons;

	static constexpr const char* name = "SkinnedMesh";

	explicit SkinnedMesh(const fs::path& path, std::optional<std::pair<int, std::string>> replaceable_id_override) {
		if (path.extension() != ".mdx" && path.extension() != ".MDX") {
			throw std::invalid_argument("SkinnedMesh requires .mdx file, got: " + path.string());
		}

		BinaryReader reader = [&] {
			ScopedTimer t(profile_casc_ns);
			auto file = hierarchy.open_file(path);
			if (!file) {
				// .value() would throw bad_expected_access, which loses the missing file's name.
				throw std::runtime_error(file.error());
			}
			return std::move(*file);
		}();
		this->path = path;

		size_t vertices = 0;
		size_t indices = 0;
		size_t matrices = 0;
		size_t total_layers = 0;

		{
			ScopedTimer t(profile_parse_ns);
			mdx = std::make_shared<mdx::MDX>(reader);
		}

		has_mesh = mdx->geosets.size();
		if (!has_mesh) {
			// An effect-only model: its particles still need textures, and culling needs bounds that hold them (an authored extent may
			// not). Without emitters there is nothing to draw.
			if (!mdx->emitters2.empty()) {
				effect_model_radius = mdx->extent.bounds_radius;
				for (const auto& sequence : mdx->sequences) {
					effect_sequence_radii.push_back(sequence.extent.bounds_radius);
				}
				mdx->calculate_extents();
				try {
					load_textures(replaceable_id_override);
				} catch (const std::exception& e) {
					// Such a model loaded before its textures were read, so it must not turn into the invalid-model box now.
					std::println("Error loading the particle textures of {}: {}", path.string(), e.what());
					textures.clear();
				}
			}
			return;
		}

		// Calculate required space
		for (const auto& i : mdx->geosets) {
			if (i.lod != 0) {
				continue;
			}
			vertices += i.vertices.size();
			indices += i.faces.size();
			matrices += i.matrix_groups.size();
			total_layers += layers_of(i.material_id).size();
		}

		// Reserve a contiguous range in each global mega-buffer. Mutex-protected; safe from worker threads.
		const auto alloc = skinned_mesh_globals.reserve(
			static_cast<uint32_t>(vertices),
			static_cast<uint32_t>(indices),
			static_cast<uint32_t>(total_layers),
			static_cast<uint32_t>(mdx->textures.size())
		);
		vertex_base = alloc.vertex_base;
		index_base = alloc.index_base;
		layer_base = alloc.layer_base;
		texture_base = alloc.texture_base;

		{
			ScopedTimer t(profile_gl_ns);
			glCreateBuffers(1, &bones_ssbo_colored);
		}

		// Buffer Data
		struct GeosetBuffers {
			editor_skin::MapSkin skin;
			std::vector<glm::uvec2> vertices_snorm;
			std::vector<uint32_t> uvs_snorm;
			std::vector<uint32_t> normals_oct_snorm;
		};

		std::vector<GeosetBuffers> packed_geosets;

		// Pack vertices/uvs/normals
		{
			ScopedTimer t(profile_parse_ns);
			// At least 1: MDX::validate gives a model without bones one.
			const size_t node_count = skeleton_node_count(*mdx);
			// path.string() throws for characters outside the system code page.
			const std::u8string u8_name = path.u8string();
			const std::string model_name(u8_name.begin(), u8_name.end());
			for (const auto& i : mdx->geosets) {
				if (i.lod != 0) {
					continue;
				}
				GeosetBuffers buf;

				// Damaged skinning does not refuse the model: that geoset follows node 0.
				buf.skin = editor_skin::pack_for_map(i, node_count, model_name);
				bone_count = std::max(bone_count, static_cast<uint32_t>(buf.skin.bone_count));

				buf.vertices_snorm.reserve(i.vertices.size());
				for (const auto& j : i.vertices) {
					buf.vertices_snorm.push_back(pack_vec3_to_uvec2(j, 8192.f));
				}

				buf.uvs_snorm.reserve(i.uv_sets.front().size());
				for (const auto& j : i.uv_sets.front()) {
					// Half floats so we can represent the large tiling UVs some models use (e.g. -34). A
					// fixed-range snorm encoding clamped anything outside roughly [-9, 7], collapsing such
					// geosets to a single texel and rendering them as a flat average colour.
					buf.uvs_snorm.push_back(glm::packHalf2x16(j));
				}

				buf.normals_oct_snorm.reserve(i.normals.size());
				for (const auto& normal : i.normals) {
					buf.normals_oct_snorm.push_back(glm::packSnorm2x16(float32x3_to_oct(normal)));
				}

				packed_geosets.push_back(std::move(buf));
			}
		}

		// Upload
		int local_base_vertex = 0;
		int local_base_index = 0;
		int packed_index = 0;

		for (const auto& i : mdx->geosets) {
			if (i.lod != 0) {
				continue;
			}
			MeshEntry entry;
			entry.vertices = static_cast<int>(i.vertices.size());
			entry.base_vertex = local_base_vertex;

			entry.indices = static_cast<int>(i.faces.size());
			entry.base_index = local_base_index;

			entry.material_id = i.material_id;
			entry.geoset_anim = nullptr;
			entry.extent = i.extent;

			const GeosetBuffers& buf = packed_geosets[packed_index++];
			entry.skin_average = buf.skin.average;
			geosets.push_back(entry);

			const GLintptr v_off = vertex_base + local_base_vertex;
			const GLintptr i_off = index_base + local_base_index;

			glNamedBufferSubData(
				skinned_mesh_globals.weight_buffer,
				v_off * sizeof(editor_skin::VertexSkin),
				buf.skin.skin.size() * sizeof(editor_skin::VertexSkin),
				buf.skin.skin.data()
			);

			glNamedBufferSubData(
				skinned_mesh_globals.vertex_snorm_buffer,
				v_off * sizeof(glm::uvec2),
				entry.vertices * sizeof(glm::uvec2),
				buf.vertices_snorm.data()
			);

			glNamedBufferSubData(
				skinned_mesh_globals.uv_snorm_buffer,
				v_off * sizeof(uint32_t),
				entry.vertices * sizeof(uint32_t),
				buf.uvs_snorm.data()
			);

			glNamedBufferSubData(
				skinned_mesh_globals.normal_buffer,
				v_off * sizeof(uint32_t),
				entry.vertices * sizeof(uint32_t),
				buf.normals_oct_snorm.data()
			);

			if (!i.tangents.empty()) {
				glNamedBufferSubData(
					skinned_mesh_globals.tangent_buffer,
					v_off * sizeof(glm::vec4),
					entry.vertices * sizeof(glm::vec4),
					i.tangents.data()
				);
			}

			glNamedBufferSubData(
				skinned_mesh_globals.index_buffer,
				i_off * sizeof(uint16_t),
				entry.indices * sizeof(uint16_t),
				i.faces.data()
			);

			local_base_vertex += entry.vertices;
			local_base_index += entry.indices;
		}

		for (const auto& i : geosets) {
			skip_count += layers_of(i.material_id).size();
			instance_vertex_count += i.indices;
		}

		// animations geoset ids > geosets
		for (auto& i : mdx->animations) {
			if (i.geoset_id >= 0 && i.geoset_id < geosets.size()) {
				geosets[i.geoset_id].geoset_anim = &i;
			}
		}

		load_textures(replaceable_id_override);

		// Bindless texture handles into the global texture_handles SSBO.
		std::vector<GLuint64> handles;
		handles.reserve(textures.size());
		for (const auto& texture : textures) {
			handles.push_back(texture->bindless_handle);
		}

		glNamedBufferSubData(
			skinned_mesh_globals.texture_handles_ssbo,
			texture_base * sizeof(GLuint64),
			handles.size() * sizeof(GLuint64),
			handles.data()
		);

		// Layer texture-id and layer-param tables, written at this mesh's global slot.
		// Texture slots are pre-globalized so the fragment shader can index `textures[]` directly.
		std::vector<LayerTextureIds> layer_ids;
		layer_ids.reserve(total_layers);
		std::vector<LayerParams> layer_params;
		layer_params.reserve(total_layers);
		for (const auto& g : geosets) {
			for (const auto& layer : layers_of(g.material_id)) {
				// The static textures. Ids past the model's list never reach the GPU: they would read another mesh's slot.
				const auto slot_textures = layer_animation::layer_slot_textures(layer, {}, mdx->textures.size());
				LayerTextureIds e {};
				uint32_t* slots = &e.albedo;
				for (size_t s = 0; s < layer_animation::texture_slot_count; s++) {
					slots[s] = texture_base + (slot_textures ? (*slot_textures)[s] : 0u);
				}
				e.environment = layer.textures.size() > 5 && layer.textures[5].id < mdx->textures.size() ? texture_base + layer.textures[5].id : e.albedo;
				layer_ids.push_back(e);

				LayerParams p {};
				// As WarMash and the Model Editor: Transparent cuts out below 0.75, None never discards (many SD models store a 0 alpha
				// channel on opaque textures), the blended modes discard below 0.01 or, SD Modulate, 0.02.
				p.alpha_test = layer_animation::alpha_test_threshold(layer.blend_mode, layer.hd);
				p.layer_lit = (layer.shading_flags & 0x1) ? 0u : 1u;
				p.is_team_color = slot_textures ? is_team_color_texture((*slot_textures)[0]) : 0u;
				layer_params.push_back(p);
			}
		}

		glNamedBufferSubData(
			skinned_mesh_globals.layer_texture_ids_ssbo,
			layer_base * sizeof(LayerTextureIds),
			layer_ids.size() * sizeof(LayerTextureIds),
			layer_ids.data()
		);
		glNamedBufferSubData(
			skinned_mesh_globals.layer_params_ssbo,
			layer_base * sizeof(LayerParams),
			layer_params.size() * sizeof(LayerParams),
			layer_params.data()
		);

		// Pre-build per-layer indirect-draw entries. Walks geosets/layers in declaration order so the
		// global lay_index matches the layer_textures / layer_params buffers; the lists are then filled in draw order.
		auto blend_factors_for = [](const uint32_t blend_mode) -> std::pair<GLenum, GLenum> {
			switch (blend_mode) {
				case 2:
					return {GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA};
				case 3:
					return {GL_SRC_ALPHA, GL_ONE};
				case 4:
					return {GL_SRC_ALPHA, GL_ONE};
				case 5:
					return {GL_ZERO, GL_SRC_COLOR};
				case 6:
					return {GL_DST_COLOR, GL_SRC_COLOR};
				case 0:
				case 1:
					return {GL_ONE, GL_ZERO};
				default: // an unknown filter mode draws as Blend, as in the Model Editor
					return {GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA};
			}
		};

		{
			std::vector<layer_animation::DrawCandidate> candidates;
			std::vector<DrawEntry> entries;
			std::vector<const mdx::Layer*> entry_layers;
			int lay_index = 0;
			for (const auto& g : geosets) {
				const auto& layers = layers_of(g.material_id);
				const uint32_t priority_plane = layers.empty() ? 0u : mdx->materials[g.material_id].priority_plane;
				const float depth_key = layer_animation::translucent_depth_key(g.extent);

				for (const auto& layer : layers) {
					DrawEntry entry;
					const auto [src, dst] = blend_factors_for(layer.blend_mode);
					entry.state.src_factor = src;
					entry.state.dst_factor = dst;
					entry.state.cull_face = !(layer.shading_flags & 0x10);
					entry.state.depth_test = !(layer.shading_flags & 0x40);
					entry.state.depth_mask = !(layer.shading_flags & 0x80);
					entry.skin_average = g.skin_average;
					entry.count = static_cast<uint32_t>(g.indices);
					entry.first_index = static_cast<uint32_t>(g.base_index + index_base);
					entry.base_vertex = static_cast<int32_t>(g.base_vertex + vertex_base);
					entry.layer_index_global = static_cast<uint32_t>(lay_index + layer_base);
					entry.layer_index_local = static_cast<uint32_t>(lay_index);
					if (layer_animation::is_animated_layer(*mdx, layer)) {
						entry.animation_slot = static_cast<int32_t>(animated_layers.size());
						animated_layers.push_back({&layer, entry.layer_index_local});
					}

					candidates.push_back({0, lay_index, layer.blend_mode, priority_plane, depth_key});
					entries.push_back(entry);
					entry_layers.push_back(&layer);

					lay_index += 1;
				}
			}

			for (const size_t index : layer_animation::draw_order(candidates)) {
				const mdx::Layer& layer = *entry_layers[index];
				const bool flipbook = std::ranges::any_of(layer.textures, [](const mdx::LayerTexture& slot) { return !slot.KMTF.tracks.empty(); });
				// A flipbook may name a texture at some times only; RenderManager hides the layer at the others.
				if (mdx->textures.empty() || layer.textures.empty()
					|| (!flipbook && !layer_animation::layer_slot_textures(layer, {}, mdx->textures.size()))) {
					continue;
				}
				if (layer_animation::is_opaque_filter(layer.blend_mode)) {
					(layer.hd ? opaque_entries_hd : opaque_entries_sd).push_back(entries[index]);
				} else {
					(layer.hd ? transparent_entries_hd : transparent_entries_sd).push_back(entries[index]);
					has_transparent_layers = true;
				}
			}

			for (auto* list : {&opaque_entries_hd, &opaque_entries_sd}) {
				std::vector<DrawState> states;
				states.reserve(list->size());
				for (const auto& entry : *list) {
					states.push_back(entry.state);
				}
				const auto runs = layer_animation::state_runs(std::span<const DrawState>(states));
				for (size_t i = 0; i < list->size(); i++) {
					(*list)[i].run = runs[i];
				}
			}
		}

		// Reclaim some space
		for (auto& i : mdx->geosets) {
			i.vertices.clear();
			i.vertices.shrink_to_fit();
			i.normals.clear();
			i.normals.shrink_to_fit();
			i.face_type_groups.clear();
			i.face_type_groups.shrink_to_fit();
			i.face_groups.clear();
			i.face_groups.shrink_to_fit();
			i.faces.clear();
			i.faces.shrink_to_fit();
			i.vertex_groups.clear();
			i.vertex_groups.shrink_to_fit();
			i.matrix_groups.clear();
			i.matrix_groups.shrink_to_fit();
			i.matrix_indices.clear();
			i.matrix_indices.shrink_to_fit();
			i.tangents.clear();
			i.tangents.shrink_to_fit();
			i.skin.clear();
			i.skin.shrink_to_fit();
			i.uv_sets.clear();
			i.uv_sets.shrink_to_fit();
		}
	}

	/// Fills `textures`, one per model texture and in the same order.
	void load_textures(const std::optional<std::pair<int, std::string>>& replaceable_id_override) {
		for (size_t i = 0; i < mdx->textures.size(); i++) {
			const mdx::Texture& texture = mdx->textures[i];

			if (texture.replaceable_id != 0) {
				// Figure out if this is an HD texture
				// Unfortunately replaceable ID textures don't have any additional information on whether they are diffuse/normal/orm
				// So we take a guess using the index
				std::string suffix("");
				bool found = false;
				for (const auto& material : mdx->materials) {
					for (const auto& layer : material.layers) {
						for (size_t j = 0; j < layer.textures.size(); j++) {
							if (layer.textures[j].id != i) {
								continue;
							}

							found = true;

							if (layer.hd) {
								switch (j) {
									case 0:
										suffix = "_diffuse";
										break;
									case 1:
										suffix = "_normal";
										break;
									case 2:
										suffix = "_orm";
										break;
									case 3:
										suffix = "_emissive";
										break;
								}
							}
							break;
						}
						if (found) {
							break;
						}
					}
					if (found) {
						break;
					}
				}

				if (replaceable_id_override && texture.replaceable_id == replaceable_id_override->first) {
					textures.push_back(
						resource_manager.load<GPUTexture>(replaceable_id_override->second + suffix, std::to_string(texture.flags), static_cast<int>(texture.flags)).value()
					);
				} else {
					textures.push_back(resource_manager.load<GPUTexture>(
						mdx::replaceable_id_to_texture.at(texture.replaceable_id) + suffix,
						std::to_string(texture.flags),
						static_cast<int>(texture.flags)
					).value());
				}
			} else {
				textures.push_back(resource_manager.load<GPUTexture>(texture.file_name, std::to_string(texture.flags), static_cast<int>(texture.flags)).value());
			}
		}
	}

	/// The layers of a material; none for an id past the material list (a damaged model).
	[[nodiscard]]
	const std::vector<mdx::Layer>& layers_of(const int material_id) const {
		static const std::vector<mdx::Layer> no_layers;
		if (material_id < 0 || static_cast<size_t>(material_id) >= mdx->materials.size()) {
			return no_layers;
		}
		return mdx->materials[material_id].layers;
	}

	[[nodiscard]]
	uint32_t is_team_color_texture(const uint32_t texture) const {
		const uint32_t replaceable_id = mdx->textures[texture].replaceable_id;
		return (replaceable_id == 1 || replaceable_id == 2) ? 1u : 0u;
	}

	/// Writes what `animated` shows at `time` into `data`. False when it names no texture of the model at that time.
	bool sample_animated_layer(const AnimatedLayer& animated, const layer_animation::TrackTime& time, LayerAnimationData& data) const {
		const mdx::Layer& layer = *animated.layer;
		const auto slots = layer_animation::layer_slot_textures(layer, time, mdx->textures.size());
		// As the Model Editor: the HD shaders do not animate texture coordinates.
		const layer_animation::UvTransform uv = layer.hd
			? layer_animation::UvTransform {}
			: layer_animation::texture_animation_transform(*mdx, layer.texture_animation_id, time);
		data.uv_translation = uv.translation;
		data.uv_rotation = uv.rotation;
		data.uv_scale = uv.scale;
		for (size_t s = 0; s < layer_animation::texture_slot_count; s++) {
			data.textures[s] = texture_base + (slots ? (*slots)[s] : 0u);
		}
		data.is_team_color = slots ? is_team_color_texture((*slots)[0]) : 0u;
		return slots.has_value();
	}

	// Bindless handles must be made resident on the rendering context, but the textures may have been
	// loaded on a worker thread. Idempotent. Called from the main thread by RenderManager.
	void make_textures_resident() {
		if (textures_resident) {
			return;
		}
		for (const auto& tex : textures) {
			tex->make_resident();
		}
		textures_resident = true;
	}

	~SkinnedMesh() {
		glDeleteBuffers(1, &bones_ssbo_colored);
	}

	void clear_render_data() {
		render_jobs.clear();
		render_colors.clear();
		render_team_color_indexes.clear();
		skeletons.clear();
	}

	// Color-coded picking path: one mesh, one skeleton, per-geoset draw.
	void render_color_coded(const SkeletalModelInstance& skeleton, const int id) const {
		if (!has_mesh) {
			return;
		}

		glBindVertexArray(skinned_mesh_globals.vao);

		glm::mat4 MVP = camera.projection_view * skeleton.matrix;
		glUniformMatrix4fv(0, 1, false, &MVP[0][0]);

		glUniform1i(7, id);

		glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, bones_ssbo_colored);
		glNamedBufferData(bones_ssbo_colored, bone_count * sizeof(glm::mat4), skeleton.world_matrices.data(), GL_DYNAMIC_DRAW);

		glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 1, skinned_mesh_globals.vertex_snorm_buffer);
		glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 2, skinned_mesh_globals.weight_buffer);

		for (const auto& i : geosets) {
			float geoset_anim_visibility = 1.0f;
			if (i.geoset_anim && skeleton.sequence_index >= 0) {
				geoset_anim_visibility = skeleton.get_geoset_animation_visiblity(*i.geoset_anim);
			}

			for (const auto& j : layers_of(i.material_id)) {
				float layer_visibility = 1.0f;
				if (skeleton.sequence_index >= 0) {
					layer_visibility = skeleton.get_layer_visiblity(j);
				}

				const float final_visibility = layer_visibility * geoset_anim_visibility;
				if (final_visibility <= 0.001f) {
					continue;
				}

				if (j.shading_flags & 0x40) {
					glDisable(GL_DEPTH_TEST);
				} else {
					glEnable(GL_DEPTH_TEST);
				}

				if (j.shading_flags & 0x80) {
					glDepthMask(false);
				} else {
					glDepthMask(true);
				}

				if (j.shading_flags & 0x10) {
					glDisable(GL_CULL_FACE);
				} else {
					glEnable(GL_CULL_FACE);
				}

				glUniform1i(2, i.skin_average);
				glDrawElementsBaseVertex(
					GL_TRIANGLES,
					i.indices,
					GL_UNSIGNED_SHORT,
					reinterpret_cast<void*>((i.base_index + index_base) * sizeof(uint16_t)),
					i.base_vertex + vertex_base
				);
				break;
			}
		}
	}
};
