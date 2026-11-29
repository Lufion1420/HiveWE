export module EditableMesh;

import std;
import MDX;
import ResourceManager;
import GPUTexture;
export import ModelTextureSource;
import Shader;
import SkeletalModelInstance;
import EditorSkin;
export import LayerAnimation;
import ParticleEmitter2Renderer;
import Hierarchy;
import BinaryReader;
import <glm/glm.hpp>;
import <glad/glad.h>;

namespace fs = std::filesystem;

export class EditableMesh: public Resource {
  public:
	struct MeshEntry {
		int vertices = 0;
		int indices = 0;
		int base_vertex = 0;
		int base_index = 0;

		int material_id = 0;
		/// Index into mdx->geosets (this list skips geosets with a non-zero lod).
		int source_index = 0;
		mdx::Extent extent;

		bool hd = true;
		/// SD matrix-group skinning: the shader averages the node matrices. HD skin weights are divided by 255 instead.
		bool skin_average = false;
		mdx::GeosetAnimation* geoset_anim; // can be nullptr, often
	};

	std::shared_ptr<mdx::MDX> mdx;

	std::vector<MeshEntry> geosets;

	/// One geoset layer in draw order: `entry` indexes `geosets`, `layer` the material's layers.
	struct DrawItem {
		int entry = 0;
		int layer = 0;
	};
	/// Every geoset layer in WarMash's draw order (layer_animation::draw_order): the first `opaque_draw_count` are the None and
	/// Transparent layers in model order, the rest the sorted translucent layers. Built once; the order does not animate.
	std::vector<DrawItem> draw_items;
	std::size_t opaque_draw_count = 0;

	/// What one draw item shows at the skeleton's current time. The render passes and the Model Editor QA hook both read this.
	struct LayerState {
		/// Index into mdx->geosets.
		int geoset = 0;
		int layer = 0;
		std::uint32_t blend_mode = 0;
		std::uint32_t priority_plane = 0;
		float depth_key = 0.f;
		bool opaque = true;
		bool hd = false;
		/// Hidden in the viewport by the user (hidden_geosets).
		bool hidden = false;
		/// Geoset and layer alpha each above 0.01, and a texture to draw.
		bool visible = true;
		float geoset_alpha = 1.f;
		float layer_alpha = 1.f;
		glm::vec3 geoset_color = glm::vec3(1.f);
		/// Texture of slot 0 after the KMTF flipbook; nothing when neither the flipbook nor the static id is a model texture.
		std::optional<std::uint32_t> texture;
		layer_animation::UvTransform uv;
	};

	/// View-only: geosets (by index into mdx->geosets) that the render passes skip. Not part of the model data.
	std::vector<bool> hidden_geosets;

	GLuint vao = 0;
	GLuint vertex_buffer = 0;
	GLuint uv_buffer = 0;
	GLuint normal_buffer = 0;
	GLuint tangent_buffer = 0;
	GLuint weight_buffer = 0;
	GLuint index_buffer = 0;
	GLuint layer_alpha = 0;
	GLuint geoset_color = 0;
	/// Every node's world matrix (skeleton.world_matrices), uploaded each pass and read by the shaders at binding bone_binding.
	GLuint bone_buffer = 0;
	/// Node slots of the model's skeleton (skeleton_node_count); a skeleton of another size is not drawn.
	std::size_t node_count = 0;
	/// Shader storage binding of bone_buffer. The Model Editor views use no other storage buffer; SkinnedMesh's bones use 7 too, in
	/// the map's own context.
	static constexpr GLuint bone_binding = 7;

	std::vector<std::shared_ptr<GPUTexture>> textures;

	mutable ParticleEmitter2Renderer particle_renderer;

	static constexpr const char* name = "EditableMesh";

	EditableMesh() = delete;

	/// `texture_source` is where this model looks for its textures before the map and game data; leave it empty for models from there.
	explicit EditableMesh(
		std::shared_ptr<mdx::MDX> mdx,
		std::optional<std::pair<int, std::string>> replaceable_id_override,
		const ModelTextureSource& texture_source = {}
	) {
		this->mdx = mdx;

		size_t vertices = 0;
		size_t indices = 0;
		size_t matrices = 0;

		// Refuse before creating GL objects: every node index a vertex uses must lie inside the bone buffer. The map and the Object
		// Editor grid draw models that never passed MDX::render_problem, so the mesh checks for itself.
		node_count = skeleton_node_count(*mdx);
		std::vector<std::vector<editor_skin::VertexSkin>> skins;
		for (const auto& i : mdx->geosets) {
			if (i.lod == 0) {
				skins.push_back(editor_skin::pack(i, node_count));
			}
		}

		// A throw from here on (a texture that fails to load) skips the destructor: free what was created so far.
		struct ReleaseOnThrow {
			EditableMesh& mesh;
			bool built = false;
			~ReleaseOnThrow() {
				if (!built) {
					mesh.release_gl();
				}
			}
		} guard { *this };

		glGenVertexArrays(1, &vao);
		glBindVertexArray(vao);

		// Calculate required space
		for (const auto& i : mdx->geosets) {
			if (i.lod != 0) {
				continue;
			}
			vertices += i.vertices.size();
			indices += i.faces.size();
			matrices += i.matrix_groups.size();
		}

		// Allocate space
		glCreateBuffers(1, &vertex_buffer);
		glNamedBufferData(vertex_buffer, vertices * sizeof(glm::vec3), nullptr, GL_DYNAMIC_DRAW);

		glCreateBuffers(1, &uv_buffer);
		glNamedBufferData(uv_buffer, vertices * sizeof(glm::vec2), nullptr, GL_DYNAMIC_DRAW);

		glCreateBuffers(1, &normal_buffer);
		glNamedBufferData(normal_buffer, vertices * sizeof(glm::vec3), nullptr, GL_DYNAMIC_DRAW);

		glCreateBuffers(1, &tangent_buffer);
		glNamedBufferData(tangent_buffer, vertices * sizeof(glm::vec4), nullptr, GL_DYNAMIC_DRAW);

		glCreateBuffers(1, &weight_buffer);
		glNamedBufferData(weight_buffer, vertices * sizeof(editor_skin::VertexSkin), nullptr, GL_DYNAMIC_DRAW);

		glCreateBuffers(1, &bone_buffer);
		glNamedBufferData(bone_buffer, std::max<std::size_t>(node_count, 1) * sizeof(glm::mat4), nullptr, GL_DYNAMIC_DRAW);

		glCreateBuffers(1, &index_buffer);
		glNamedBufferData(index_buffer, indices * sizeof(uint16_t), nullptr, GL_DYNAMIC_DRAW);

		// Buffer Data
		int base_vertex = 0;
		int base_index = 0;

		for (size_t geoset_index = 0; geoset_index < mdx->geosets.size(); ++geoset_index) {
			const auto& i = mdx->geosets[geoset_index];
			if (i.lod != 0) {
				continue;
			}
			MeshEntry entry;
			entry.source_index = static_cast<int>(geoset_index);
			entry.vertices = static_cast<int>(i.vertices.size());
			entry.base_vertex = base_vertex;

			entry.indices = static_cast<int>(i.faces.size());
			entry.base_index = base_index;

			entry.material_id = i.material_id;
			entry.geoset_anim = nullptr;
			entry.extent = i.extent;

			// SD matrix groups keep up to 8 nodes and are averaged by the shader; HD skin keeps its 4 weights out of 255.
			entry.skin_average = i.skin.empty();
			geosets.push_back(entry);

			const std::vector<editor_skin::VertexSkin>& skin = skins[geosets.size() - 1];
			glNamedBufferSubData(
				weight_buffer, base_vertex * sizeof(editor_skin::VertexSkin), skin.size() * sizeof(editor_skin::VertexSkin), skin.data()
			);

			glNamedBufferSubData(vertex_buffer, base_vertex * sizeof(glm::vec3), entry.vertices * sizeof(glm::vec3), i.vertices.data());
			glNamedBufferSubData(uv_buffer, base_vertex * sizeof(glm::vec2), entry.vertices * sizeof(glm::vec2), i.uv_sets.front().data());
			glNamedBufferSubData(normal_buffer, base_vertex * sizeof(glm::vec3), entry.vertices * sizeof(glm::vec3), i.normals.data());
			glNamedBufferSubData(tangent_buffer, base_vertex * sizeof(glm::vec4), entry.vertices * sizeof(glm::vec4), i.tangents.data());
			glNamedBufferSubData(index_buffer, base_index * sizeof(uint16_t), entry.indices * sizeof(uint16_t), i.faces.data());

			base_vertex += entry.vertices;
			base_index += entry.indices;
		}

		// animations geoset ids > geosets
		for (auto& i : mdx->animations) {
			if (i.geoset_id < geosets.size()) {
				geosets[i.geoset_id].geoset_anim = &i;
			}
		}

		build_draw_order();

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
				std::shared_ptr<GPUTexture> loaded;
				if (const auto own = texture_source.find(texture.file_name)) {
					// A pack entry that cannot be unpacked is an error here, and counts as absent: the normal lookup follows.
					loaded = resource_manager
								 .load_keyed<GPUTexture>(own->cache_key + std::to_string(texture.flags), *own, static_cast<int>(texture.flags))
								 .value_or(nullptr);
				}
				if (!loaded) {
					loaded = resource_manager.load<GPUTexture>(texture.file_name, std::to_string(texture.flags), static_cast<int>(texture.flags)).value();
				}
				textures.push_back(std::move(loaded));
			}
		}

		glEnableVertexArrayAttrib(vao, 0);
		glEnableVertexArrayAttrib(vao, 1);
		glEnableVertexArrayAttrib(vao, 2);
		glEnableVertexArrayAttrib(vao, 3);
		glEnableVertexArrayAttrib(vao, 4);
		glEnableVertexArrayAttrib(vao, 5);

		glVertexArrayElementBuffer(vao, index_buffer);

		glBindBuffer(GL_ARRAY_BUFFER, vertex_buffer);
		glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 0, nullptr);

		glBindBuffer(GL_ARRAY_BUFFER, uv_buffer);
		glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 0, nullptr);

		glBindBuffer(GL_ARRAY_BUFFER, normal_buffer);
		glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, 0, nullptr);

		glBindBuffer(GL_ARRAY_BUFFER, tangent_buffer);
		glVertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, 0, nullptr);

		// VertexSkin: 8 u16 node indices (location 4, two per component), then 8 u8 weights (location 5, four per component).
		glBindBuffer(GL_ARRAY_BUFFER, weight_buffer);
		glVertexAttribIPointer(4, 4, GL_UNSIGNED_INT, sizeof(editor_skin::VertexSkin), nullptr);
		glVertexAttribIPointer(5, 2, GL_UNSIGNED_INT, sizeof(editor_skin::VertexSkin), reinterpret_cast<void*>(std::uintptr_t { 16 }));

		particle_renderer.init();
		guard.built = true;
	}

	/// Needs the context the mesh was built in to be current: the vertex array is not shared between contexts, and while it lives it
	/// keeps every buffer it references alive, deleted or not.
	virtual ~EditableMesh() {
		release_gl();
	}

	EditableMesh(const EditableMesh&) = delete;
	EditableMesh& operator=(const EditableMesh&) = delete;

	/// `instance_tint` multiplies every layer's colour and alpha. Below alpha 1 the None and Transparent layers blend
	/// (layer_animation::instance_layer_rule). The skeleton's matrix is not applied: put it into `projection_view`.
	void render_opaque(
		const bool render_hd,
		const int team_color_index,
		const SkeletalModelInstance& skeleton,
		const glm::mat4& projection_view,
		const glm::vec3 light_direction,
		const glm::vec4 instance_tint = glm::vec4(1.f)
	) const {
		render_pass(true, render_hd, team_color_index, skeleton, projection_view, light_direction, instance_tint);
	}

	void render_transparent(
		const bool render_hd,
		const int team_color_index,
		const SkeletalModelInstance& skeleton,
		const glm::mat4& projection_view,
		const glm::vec3 light_direction,
		const glm::vec4 instance_tint = glm::vec4(1.f)
	) const {
		render_pass(false, render_hd, team_color_index, skeleton, projection_view, light_direction, instance_tint);
	}

	void render_particles(
		const SkeletalModelInstance& skeleton,
		const glm::mat4& projection_view,
		const glm::vec3& camera_right,
		const glm::vec3& camera_up,
		const glm::vec3& camera_forward
	) const {
		particle_renderer.render(*mdx, textures, skeleton, projection_view, camera_right, camera_up, camera_forward);
	}

  private:
	void release_gl() {
		const GLuint buffers[] = {
			vertex_buffer, uv_buffer, normal_buffer, tangent_buffer, weight_buffer, index_buffer, layer_alpha, geoset_color, bone_buffer,
		};
		glDeleteBuffers(static_cast<GLsizei>(std::size(buffers)), buffers);
		glDeleteVertexArrays(1, &vao);
		vao = vertex_buffer = uv_buffer = normal_buffer = tangent_buffer = weight_buffer = index_buffer = layer_alpha = geoset_color =
			bone_buffer = 0;
	}

	void render_pass(
		const bool opaque_pass,
		const bool render_hd,
		const int team_color_index,
		const SkeletalModelInstance& skeleton,
		const glm::mat4& projection_view,
		const glm::vec3 light_direction,
		const glm::vec4 instance_tint
	) const {
		// A skeleton of another model (or an empty one after a failed build) would leave bone matrices unset.
		if (mdx->geosets.empty() || node_count == 0 || skeleton.world_matrices.size() != node_count) {
			return;
		}

		glBindVertexArray(vao);

		glUniformMatrix4fv(0, 1, false, &projection_view[0][0]);
		glUniform3fv(3, 1, &light_direction.x);
		glUniform1i(9, team_color_index);
		// Every pass binds its own bones, so nothing else drawing in this context leaves its buffer on the binding.
		glNamedBufferSubData(bone_buffer, 0, node_count * sizeof(glm::mat4), skeleton.world_matrices.data());
		glBindBufferBase(GL_SHADER_STORAGE_BUFFER, bone_binding, bone_buffer);

		const std::size_t first = opaque_pass ? 0 : opaque_draw_count;
		const std::size_t last = opaque_pass ? opaque_draw_count : draw_items.size();
		for (std::size_t draw_index = first; draw_index < last; ++draw_index) {
			const DrawItem& item = draw_items[draw_index];
			const MeshEntry& geoset_entry = geosets[item.entry];
			const mdx::Layer& layer = mdx->materials[geoset_entry.material_id].layers[item.layer];
			if (layer.hd != render_hd) {
				continue;
			}
			const LayerState state = layer_state(draw_index, skeleton);
			if (state.hidden || !state.visible) {
				continue;
			}

			const glm::vec4 layer_color =
				glm::vec4(state.geoset_color * glm::vec3(instance_tint), state.layer_alpha * state.geoset_alpha * instance_tint.a);
			const layer_animation::InstanceLayerRule rule = layer_animation::instance_layer_rule(layer.blend_mode, instance_tint.a);

			// SD and HD alike: WarMash's HD shader (MdxShaders.fsHd) also discards only Transparent below 0.75, never None.
			glUniform1f(1, rule.alpha_test);
			glUniform1i(2, !(layer.shading_flags & 0x1));
			glUniform4fv(8, 1, &layer_color[0]);
			glUniform1i(12, geoset_entry.skin_average);
			if (!render_hd) {
				// Texture animation (TXAN); the SD vertex shader applies it. The HD shaders do not animate UVs yet.
				glUniform2fv(4, 1, &state.uv.translation.x);
				glUniform2fv(5, 1, &state.uv.rotation.x);
				glUniform2fv(6, 1, &state.uv.scale.x);
			}

			const uint32_t replaceable = mdx->textures[*state.texture].replaceable_id;
			glUniform1i(10, replaceable == 1 || replaceable == 2);

			switch (layer.blend_mode) {
				case 0:
				case 1:
					if (rule.force_blend) {
						glEnable(GL_BLEND);
						glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
					} else {
						glBlendFunc(GL_ONE, GL_ZERO);
					}
					break;
				case 2:
					glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
					break;
				case 3:
				case 4:
					glBlendFunc(GL_SRC_ALPHA, GL_ONE);
					break;
				case 5:
					glBlendFunc(GL_ZERO, GL_SRC_COLOR);
					break;
				case 6:
					glBlendFunc(GL_DST_COLOR, GL_SRC_COLOR);
					break;
				default: // an unknown filter mode: draw it as Blend rather than with the previous layer's blend state
					glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
					break;
			}

			if (layer.shading_flags & 0x10) {
				glDisable(GL_CULL_FACE);
			} else {
				glEnable(GL_CULL_FACE);
			}
			if (layer.shading_flags & 0x40) {
				glDisable(GL_DEPTH_TEST);
			} else {
				glEnable(GL_DEPTH_TEST);
			}
			if (opaque_pass) {
				glDepthMask(!(layer.shading_flags & 0x80));
			}

			// SD path: just albedo (slot 0). HD path: albedo/normal/orm/emissive/team_color (slots 0..4).
			// For HD layers with fewer than 5 textures, fall back to albedo so we don't read stale state.
			const size_t slot_count = render_hd ? 5 : 1;
			const layer_animation::TrackTime time = track_time(skeleton);
			for (size_t slot = 0; slot < slot_count; slot++) {
				std::uint32_t tex_id = *state.texture;
				if (slot > 0 && slot < layer.textures.size()) {
					tex_id = layer_animation::layer_texture_id(layer.textures[slot], time, textures.size()).value_or(tex_id);
				}
				glBindTextureUnit(static_cast<GLuint>(slot), textures[tex_id]->id);
			}

			glDrawElementsBaseVertex(
				GL_TRIANGLES,
				geoset_entry.indices,
				GL_UNSIGNED_SHORT,
				reinterpret_cast<void*>(static_cast<uintptr_t>(geoset_entry.base_index) * sizeof(uint16_t)),
				geoset_entry.base_vertex
			);
		}
	}

  public:
	/// The clock the layer tracks of `skeleton` are sampled at: its sequence and frame, and its global-sequence clock.
	layer_animation::TrackTime track_time(const SkeletalModelInstance& skeleton) const {
		layer_animation::TrackTime time;
		time.has_sequence = skeleton.sequence_index >= 0 && static_cast<std::size_t>(skeleton.sequence_index) < mdx->sequences.size();
		if (time.has_sequence) {
			const mdx::Sequence& sequence = mdx->sequences[skeleton.sequence_index];
			time.sequence_start = sequence.start_frame;
			time.sequence_end = sequence.end_frame;
		}
		time.frame = skeleton.current_frame;
		time.global_ms = skeleton.global_clock_ms();
		time.global_sequences = mdx->global_sequences;
		return time;
	}

	/// The state of draw item `draw_index` (an index into draw_items) at the skeleton's current time.
	LayerState layer_state(const std::size_t draw_index, const SkeletalModelInstance& skeleton) const {
		const DrawItem& item = draw_items[draw_index];
		const MeshEntry& geoset_entry = geosets[item.entry];
		const mdx::Material& material = mdx->materials[geoset_entry.material_id];
		const mdx::Layer& layer = material.layers[item.layer];
		const bool animating = skeleton.sequence_index >= 0;
		const layer_animation::TrackTime time = track_time(skeleton);

		LayerState state;
		state.geoset = geoset_entry.source_index;
		state.layer = item.layer;
		state.blend_mode = layer.blend_mode;
		state.priority_plane = material.priority_plane;
		state.depth_key = layer_animation::translucent_depth_key(geoset_entry.extent);
		state.opaque = draw_index < opaque_draw_count;
		state.hd = layer.hd;
		state.hidden = static_cast<std::size_t>(geoset_entry.source_index) < hidden_geosets.size() && hidden_geosets[geoset_entry.source_index];
		if (geoset_entry.geoset_anim && animating) {
			state.geoset_color = skeleton.get_geoset_animation_color(*geoset_entry.geoset_anim);
			state.geoset_alpha = skeleton.get_geoset_animation_visiblity(*geoset_entry.geoset_anim);
		}
		if (animating) {
			state.layer_alpha = skeleton.get_layer_visiblity(layer);
		}
		if (!layer.textures.empty()) {
			state.texture = layer_animation::layer_texture_id(layer.textures[0], time, textures.size());
		}
		state.uv = layer_animation::texture_animation_transform(*mdx, layer.texture_animation_id, time);
		state.visible = state.texture.has_value() && layer_animation::layer_visible(state.geoset_alpha, state.layer_alpha);
		return state;
	}

  private:
	/// Fills draw_items once. A geoset whose material id is past the material list has nothing to draw and is left out.
	void build_draw_order() {
		std::vector<layer_animation::DrawCandidate> candidates;
		std::vector<DrawItem> items;
		for (std::size_t entry = 0; entry < geosets.size(); ++entry) {
			const MeshEntry& geoset_entry = geosets[entry];
			if (geoset_entry.material_id < 0 || static_cast<std::size_t>(geoset_entry.material_id) >= mdx->materials.size()) {
				continue;
			}
			const mdx::Material& material = mdx->materials[geoset_entry.material_id];
			const float depth_key = layer_animation::translucent_depth_key(geoset_entry.extent);
			for (std::size_t layer = 0; layer < material.layers.size(); ++layer) {
				candidates.push_back({
					geoset_entry.source_index,
					static_cast<int>(layer),
					material.layers[layer].blend_mode,
					material.priority_plane,
					depth_key,
				});
				items.push_back({ static_cast<int>(entry), static_cast<int>(layer) });
			}
		}
		for (const std::size_t index : layer_animation::draw_order(candidates)) {
			draw_items.push_back(items[index]);
			opaque_draw_count += layer_animation::is_opaque_filter(candidates[index].blend_mode) ? 1 : 0;
		}
	}
};
