module;

#include <glad/glad.h>

export module RenderManager;

import std;
import types;
import SkinnedMesh;
import SkinnedMeshGlobals;
import LayerAnimation;
import Shader;
import SkeletalModelInstance;
import ParticleEmitter2Renderer;
import ResourceManager;
import Timer;
import MDX;
import Camera;
import Utilities;
import Globals;
import OpenGLUtilities;
import Units;
import SLK;
import UnorderedMap;
import <glm/glm.hpp>;
import <glm/gtc/matrix_transform.hpp>;
import <glm/gtc/quaternion.hpp>;
import Doodads;
import Doodad;

export class RenderManager {
	static constexpr std::array<glm::u8vec4, 28> team_colors = {
		glm::u8vec4(255, 3, 3, 255),
		glm::u8vec4(0, 66, 255, 255),
		glm::u8vec4(27, 231, 186, 255),
		glm::u8vec4(85, 0, 129, 255),
		glm::u8vec4(254, 252, 0, 255),
		glm::u8vec4(254, 137, 13, 255),
		glm::u8vec4(33, 191, 0, 255),
		glm::u8vec4(228, 92, 175, 255),
		glm::u8vec4(147, 149, 150, 255),
		glm::u8vec4(126, 191, 241, 255),
		glm::u8vec4(16, 98, 71, 255),
		glm::u8vec4(79, 43, 5, 255),
		glm::u8vec4(156, 0, 0, 255),
		glm::u8vec4(0, 0, 195, 255),
		glm::u8vec4(0, 235, 255, 255),
		glm::u8vec4(189, 0, 255, 255),
		glm::u8vec4(236, 206, 135, 255),
		glm::u8vec4(247, 165, 139, 255),
		glm::u8vec4(191, 255, 129, 255),
		glm::u8vec4(219, 184, 235, 255),
		glm::u8vec4(79, 80, 85, 255),
		glm::u8vec4(236, 240, 255, 255),
		glm::u8vec4(0, 120, 30, 255),
		glm::u8vec4(165, 111, 52, 255),
		glm::u8vec4(46, 45, 46, 255),
		glm::u8vec4(46, 45, 46, 255),
		glm::u8vec4(46, 45, 46, 255),
		glm::u8vec4(46, 45, 46, 255),
	};

	struct PerMeshOffsets {
		uint32_t instance_offset;
		uint32_t bone_offset;
		uint32_t layer_color_offset;
		uint32_t layer_animation_offset;
	};

	/// DrawInfo::layer_animation_offset of a layer that does not change with time.
	static constexpr uint32_t no_layer_animation = 0xFFFFFFFFu;

	struct SkinnedInstance {
		SkinnedMesh* mesh;
		uint32_t instance_id;
		float distance;
	};

	/// A drawn instance of a model with particle emitters, for render_particles.
	struct ParticleInstance {
		const SkinnedMesh* mesh;
		const SkeletalModelInstance* skeleton;
		float distance;
	};

	struct StartLocationMarker {
		glm::vec3 position;
		glm::u8vec4 color;
		float scale;
	};

	std::shared_ptr<Shader> skinned_mesh_shader_sd;
	std::shared_ptr<Shader> skinned_mesh_shader_hd;
	std::shared_ptr<Shader> colored_skinned_shader;
	std::shared_ptr<Shader> selection_circle_shader;

	std::vector<SkinnedMesh*> skinned_meshes;
	std::vector<SkinnedInstance> skinned_transparent_instances;
	std::vector<ParticleInstance> particle_instances;
	ParticleEmitter2Renderer particle_renderer;

	std::shared_ptr<SkinnedMesh> click_helper;
	std::vector<SkeletalModelInstance> click_helper_instances;
	std::vector<StartLocationMarker> start_location_markers;

	GLuint color_buffer;
	GLuint depth_buffer;
	GLuint color_picking_framebuffer;

	int window_width;
	int window_height;

  public:
	RenderManager() {
		skinned_mesh_globals.init_gl();

		skinned_mesh_shader_sd =
			resource_manager.load<Shader>({"data/shaders/skinned_mesh_sd.vert", "data/shaders/skinned_mesh_sd.frag"}).value();
		skinned_mesh_shader_hd =
			resource_manager.load<Shader>({"data/shaders/skinned_mesh_hd.vert", "data/shaders/skinned_mesh_hd.frag"}).value();
		colored_skinned_shader =
			resource_manager
				.load<Shader>(
					{"data/shaders/skinned_mesh_instance_color_coded.vert", "data/shaders/skinned_mesh_instance_color_coded.frag"}
				)
				.value();
		selection_circle_shader =
			resource_manager.load<Shader>({"data/shaders/selection_circle.vert", "data/shaders/selection_circle.frag"}).value();

		click_helper = resource_manager.load<SkinnedMesh>("Objects/InvalidObject/InvalidObject.mdx", "", std::nullopt).value();
		particle_renderer.init();

		glCreateFramebuffers(1, &color_picking_framebuffer);

		glCreateRenderbuffers(1, &color_buffer);
		glNamedRenderbufferStorage(color_buffer, GL_RGBA8, 800, 600);
		glNamedFramebufferRenderbuffer(color_picking_framebuffer, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, color_buffer);

		glCreateRenderbuffers(1, &depth_buffer);
		glNamedRenderbufferStorage(depth_buffer, GL_DEPTH24_STENCIL8, 800, 600);
		glNamedFramebufferRenderbuffer(color_picking_framebuffer, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, depth_buffer);

		if (glCheckNamedFramebufferStatus(color_picking_framebuffer, GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
			std::println("ERROR::FRAMEBUFFER:: Framebuffer is not complete!\n");
		}
	}

	~RenderManager() {
		glDeleteRenderbuffers(1, &color_buffer);
		glDeleteRenderbuffers(1, &depth_buffer);
		glDeleteFramebuffers(1, &color_picking_framebuffer);
	}

	void
	queue_render(SkinnedMesh& skinned_mesh, const SkeletalModelInstance& skeleton, const glm::vec3 color, const uint32_t team_color_index) {
		const mdx::Extent& extent = skinned_mesh.mdx->sequences[skeleton.sequence_index].extent;

		if (!camera.inside_frustrum_transform(extent.minimum, extent.maximum, skeleton.matrix)) {
			return;
		}

		skinned_mesh.render_jobs.push_back(skeleton.matrix);
		skinned_mesh.render_colors.push_back(color);
		skinned_mesh.render_team_color_indexes.push_back(team_color_index);
		skinned_mesh.skeletons.push_back(&skeleton);

		// Register for opaque drawing
		if (skinned_mesh.render_jobs.size() == 1) {
			skinned_meshes.push_back(&skinned_mesh);
		}

		// Register for the particle pass. Not the click helpers: their instances are gone when render() returns.
		if (!skinned_mesh.mdx->emitters2.empty() && &skinned_mesh != click_helper.get()) {
			particle_instances.push_back(
				ParticleInstance {
					.mesh = &skinned_mesh,
					.skeleton = &skeleton,
					.distance = glm::distance(camera.position - camera.direction * camera.distance, glm::vec3(skeleton.matrix[3])),
				}
			);
		}

		// Register for transparent drawing
		// If the mesh contains transparent parts then those need to be sorted and drawn on top/after all the opaque parts
		if (!skinned_mesh.has_mesh) {
			return;
		}

		if (skinned_mesh.has_transparent_layers) {
			skinned_transparent_instances.push_back(
				SkinnedInstance {
					.mesh = &skinned_mesh,
					.instance_id = static_cast<uint32_t>(skinned_mesh.render_jobs.size() - 1),
					.distance = glm::distance(camera.position - camera.direction * camera.distance, glm::vec3(skeleton.matrix[3])),
				}
			);
		}
	}

	// Renders a click helper (little purple checkered box), kinda inefficient but couldn't be bothered writing a whole new rendering path
	void queue_click_helper(const glm::mat4& model) {
		auto a = SkeletalModelInstance(click_helper->mdx);
		a.matrix = model;
		a.update(0.016f);
		click_helper_instances.push_back(a);
	}

	void queue_start_location_marker(const glm::vec3& position, const glm::u8vec4 color, const float scale = 3.45f) {
		start_location_markers.push_back({position, color, scale});
	}

	[[nodiscard]]
	static glm::u8vec4 player_color(const int player) {
		if (player >= 0 && player < static_cast<int>(team_colors.size())) {
			return team_colors[player];
		}
		return glm::u8vec4(96, 224, 255, 255);
	}

	void render(const bool render_lighting, const glm::vec3 light_direction) {
		GLint old_vao;
		glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &old_vao);

		for (const auto& i : click_helper_instances) {
			queue_render(*click_helper, i, glm::vec3(1.f), 0);
		}

		// Build merged per-frame staging arrays across all meshes.
		hive::unordered_map<const SkinnedMesh*, PerMeshOffsets> mesh_offsets;
		mesh_offsets.reserve(skinned_meshes.size());

		std::vector<glm::mat4> staging_instance;
		std::vector<uint32_t> staging_team_color;
		std::vector<glm::mat4> staging_bones;
		std::vector<glm::vec4> staging_layer_colors;
		std::vector<SkinnedMesh::LayerAnimationData> staging_layer_animations;

		for (auto* mesh : skinned_meshes) {
			if (!mesh->has_mesh) {
				continue;
			}
			mesh->make_textures_resident();

			PerMeshOffsets o;
			o.instance_offset = static_cast<uint32_t>(staging_instance.size());
			o.bone_offset = static_cast<uint32_t>(staging_bones.size());
			o.layer_color_offset = static_cast<uint32_t>(staging_layer_colors.size());
			o.layer_animation_offset = static_cast<uint32_t>(staging_layer_animations.size());
			mesh_offsets[mesh] = o;

			staging_instance.insert(staging_instance.end(), mesh->render_jobs.begin(), mesh->render_jobs.end());
			staging_team_color
				.insert(staging_team_color.end(), mesh->render_team_color_indexes.begin(), mesh->render_team_color_indexes.end());

			const size_t bone_count = mesh->bone_count;
			for (size_t k = 0; k < mesh->render_jobs.size(); k++) {
				staging_bones.insert(
					staging_bones.end(),
					mesh->skeletons[k]->world_matrices.begin(),
					mesh->skeletons[k]->world_matrices.begin() + bone_count
				);

				const size_t first_layer_color = staging_layer_colors.size();
				for (const auto& g : mesh->geosets) {
					glm::vec3 c = mesh->render_colors[k];
					float vis = 1.0f;
					if (g.geoset_anim && mesh->skeletons[k]->sequence_index >= 0) {
						c *= mesh->skeletons[k]->get_geoset_animation_color(*g.geoset_anim);
						vis = mesh->skeletons[k]->get_geoset_animation_visiblity(*g.geoset_anim);
					}
					for (auto& l : mesh->layers_of(g.material_id)) {
						float lv = mesh->skeletons[k]->sequence_index >= 0 ? mesh->skeletons[k]->get_layer_visiblity(l) : 1.0f;
						staging_layer_colors.emplace_back(c, layer_animation::instance_layer_alpha(vis, lv));
					}
				}

				if (!mesh->animated_layers.empty()) {
					const SkeletalModelInstance& skeleton = *mesh->skeletons[k];
					const layer_animation::TrackTime time = layer_animation::track_time(
						*mesh->mdx, skeleton.sequence_index, skeleton.current_frame, skeleton.global_clock_ms()
					);
					for (const auto& animated : mesh->animated_layers) {
						SkinnedMesh::LayerAnimationData data;
						if (!mesh->sample_animated_layer(animated, time, data)) {
							staging_layer_colors[first_layer_color + animated.layer_index_local].a = 0.f;
						}
						staging_layer_animations.push_back(data);
					}
				}
			}
		}

		auto& g = skinned_mesh_globals;

		// Single upload per per-frame SSBO.
		if (!staging_instance.empty()) {
			glNamedBufferData(g.instance_ssbo, staging_instance.size() * sizeof(glm::mat4), staging_instance.data(), GL_DYNAMIC_DRAW);
		}
		if (!staging_team_color.empty()) {
			glNamedBufferData(
				g.instance_team_color_index_ssbo,
				staging_team_color.size() * sizeof(uint32_t),
				staging_team_color.data(),
				GL_DYNAMIC_DRAW
			);
		}
		if (!staging_bones.empty()) {
			glNamedBufferData(g.bone_matrices_ssbo, staging_bones.size() * sizeof(glm::mat4), staging_bones.data(), GL_DYNAMIC_DRAW);
		}
		if (!staging_layer_colors.empty()) {
			glNamedBufferData(
				g.layer_colors_ssbo,
				staging_layer_colors.size() * sizeof(glm::vec4),
				staging_layer_colors.data(),
				GL_DYNAMIC_DRAW
			);
		}
		if (!staging_layer_animations.empty()) {
			glNamedBufferData(
				g.layer_animations_ssbo,
				staging_layer_animations.size() * sizeof(SkinnedMesh::LayerAnimationData),
				staging_layer_animations.data(),
				GL_DYNAMIC_DRAW
			);
		}

		glBindVertexArray(g.vao);
		g.bind_static_ssbos();
		g.bind_per_frame_ssbos();
		glBindBuffer(GL_DRAW_INDIRECT_BUFFER, g.indirect_buffer);

		// OPAQUE PASS — collapse multi-draw across meshes within each draw-state group.
		skinned_mesh_shader_sd->use();
		glUniformMatrix4fv(0, 1, false, &camera.projection_view[0][0]);
		glUniform3fv(3, 1, &light_direction.x);
		glUniform1i(2, render_lighting ? 1 : 0);
		glBlendFunc(GL_ONE, GL_ZERO);
		render_opaque(false, mesh_offsets);

		skinned_mesh_shader_hd->use();
		glUniformMatrix4fv(0, 1, false, &camera.projection_view[0][0]);
		glUniform3fv(3, 1, &light_direction.x);
		glUniform1i(2, render_lighting ? 1 : 0);
		render_opaque(true, mesh_offsets);

		// TRANSPARENT PASS — distance-sorted, coalesce adjacent same-state.
		std::ranges::sort(skinned_transparent_instances, [](auto& l, auto& r) {
			return l.distance > r.distance;
		});
		glEnable(GL_BLEND);
		glDepthMask(false);

		skinned_mesh_shader_sd->use();
		glUniformMatrix4fv(0, 1, false, &camera.projection_view[0][0]);
		glUniform3fv(3, 1, &light_direction.x);
		glUniform1i(2, render_lighting ? 1 : 0);
		render_transparent(false, mesh_offsets, staging_layer_colors);

		skinned_mesh_shader_hd->use();
		glUniformMatrix4fv(0, 1, false, &camera.projection_view[0][0]);
		glUniform3fv(3, 1, &light_direction.x);
		glUniform1i(2, render_lighting ? 1 : 0);
		render_transparent(true, mesh_offsets, staging_layer_colors);

		glDepthMask(true);
		glBindVertexArray(old_vao);

		if (!start_location_markers.empty()) {
			glDisable(GL_DEPTH_TEST);
			glEnable(GL_BLEND);
			selection_circle_shader->use();
			glEnableVertexAttribArray(0);

			for (const auto& marker : start_location_markers) {
				glm::mat4 model(1.f);
				model = glm::translate(model, marker.position - glm::vec3(marker.scale * 0.5f, marker.scale * 0.5f, 0.f));
				model = glm::scale(model, glm::vec3(marker.scale));
				model = camera.projection_view * model;

				glUniformMatrix4fv(1, 1, GL_FALSE, &model[0][0]);
				glUniform4f(2, marker.color.r / 255.f, marker.color.g / 255.f, marker.color.b / 255.f, marker.color.a / 255.f);
				glUniform1i(3, GL_TRUE);

				glBindBuffer(GL_ARRAY_BUFFER, shapes.vertex_buffer);
				glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, nullptr);

				glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, shapes.index_buffer);
				glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_INT, nullptr);
			}

			glDisableVertexAttribArray(0);
			glEnable(GL_DEPTH_TEST);
		}

		for (auto* m : skinned_meshes) {
			m->clear_render_data();
		}
		click_helper_instances.clear();
		start_location_markers.clear();
		skinned_meshes.clear();
		skinned_transparent_instances.clear();
	}

	/// Draws the ParticleEmitter2 particles of the instances queued since the last call, farthest instance first. Call it after render()
	/// and the water, while the queued skeletons still live.
	void render_particles() {
		if (particle_instances.empty()) {
			return;
		}

		// A selected object is queued a second time for its tint: its particles are drawn once.
		std::ranges::sort(particle_instances, std::less {}, &ParticleInstance::skeleton);
		const auto repeated = std::ranges::unique(particle_instances, std::ranges::equal_to {}, &ParticleInstance::skeleton);
		particle_instances.erase(repeated.begin(), repeated.end());
		std::ranges::sort(particle_instances, std::ranges::greater {}, &ParticleInstance::distance);

		GLint old_vao;
		glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &old_vao);
		// A mesh layer without depth test may have left it off.
		glEnable(GL_DEPTH_TEST);

		for (const auto& i : particle_instances) {
			particle_renderer.render(
				*i.mesh->mdx, i.mesh->textures, *i.skeleton, camera.projection_view, camera.X, camera.Y, camera.direction
			);
		}

		glBindVertexArray(old_vao);
		glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
		particle_instances.clear();
	}

	void resize_framebuffers(const int width, const int height) {
		glNamedRenderbufferStorage(color_buffer, GL_RGBA8, width, height);
		glNamedRenderbufferStorage(depth_buffer, GL_DEPTH24_STENCIL8, width, height);
		window_width = width;
		window_height = height;
	}

	/// Requires the OpenGL context to be active/current.
	/// Returns the unit ID of the unit that is currently under the mouse coordinates.
	/// Renders the meshes currently inside the view frustrum coded by unit ID and then reads the pixel under the mouse coordinates
	[[nodiscard]]
	std::optional<size_t> pick_unit_id_under_mouse(const Units& units, const glm::vec2 mouse_position) const {
		GLint old_fbo;
		glGetIntegerv(GL_FRAMEBUFFER_BINDING, &old_fbo);
		GLint old_vao;
		glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &old_vao);

		glBindFramebuffer(GL_FRAMEBUFFER, color_picking_framebuffer);

		glClearColor(0, 0, 0, 1);
		glClear(GL_DEPTH_BUFFER_BIT | GL_COLOR_BUFFER_BIT);
		glViewport(0, 0, window_width, window_height);

		glDepthMask(true);
		glDisable(GL_BLEND);

		colored_skinned_shader->use();
		for (size_t i = 0; i < units.units.size(); i++) {
			const Unit& unit = units.units[i];
			if (unit.id == "sloc") {
				continue;
			} // ToDo handle starting locations

			const mdx::Extent& extent = unit.mesh->mdx->sequences[unit.skeleton.sequence_index].extent;
			if (camera.inside_frustrum_transform(extent.minimum, extent.maximum, unit.skeleton.matrix)) {
				unit.mesh->render_color_coded(unit.skeleton, i + 1);
			}
		}

		glm::u8vec4 color;
		glReadPixels(mouse_position.x, window_height - mouse_position.y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, &color);

		glBindFramebuffer(GL_FRAMEBUFFER, old_fbo);
		glBindVertexArray(old_vao);
		glEnable(GL_BLEND);

		const int index = color.r + (color.g << 8) + (color.b << 16);
		if (index != 0) {
			return {index - 1};
		} else {
			return {};
		}
	}

	/// Requires the OpenGL context to be active/current.
	/// Returns the doodad ID of the doodad that is currently under the mouse coordinates.
	/// Renders the meshes currently inside the view frustrum coded by unit ID and then reads the pixel under the mouse coordinates
	[[nodiscard]]
	std::optional<size_t> pick_doodad_id_under_mouse(const Doodads& doodads, const glm::vec2 mouse_position) const {
		GLint old_fbo;
		glGetIntegerv(GL_FRAMEBUFFER_BINDING, &old_fbo);
		GLint old_vao;
		glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &old_vao);

		glBindFramebuffer(GL_FRAMEBUFFER, color_picking_framebuffer);

		glClearColor(0, 0, 0, 1);
		glClear(GL_DEPTH_BUFFER_BIT | GL_COLOR_BUFFER_BIT);
		glViewport(0, 0, window_width, window_height);

		glDepthMask(true);
		glDisable(GL_BLEND);

		glm::vec3 window = {input_handler.mouse.x, window_height - input_handler.mouse.y, 1.f};
		glm::vec3 pos = glm::unProject(window, camera.view, camera.projection, glm::vec4(0, 0, window_width, window_height));
		glm::vec3 ray_origin = camera.position - camera.direction * camera.distance;
		glm::vec3 ray_direction = glm::normalize(pos - ray_origin);

		colored_skinned_shader->use();
		for (size_t i = 0; i < doodads.doodads.size(); i++) {
			const Doodad& doodad = doodads.doodads[i];

			const mdx::Extent& extent = doodad.mesh->mdx->sequences[doodad.skeleton.sequence_index].extent;
			glm::vec3 local_min = extent.minimum;
			glm::vec3 local_max = extent.maximum;

			const bool is_doodad = doodads_slk.row_headers.contains(doodad.id);
			const slk::SLK& slk = is_doodad ? doodads_slk : destructibles_slk;
			bool use_click_helper = slk.data<bool>("useclickhelper", doodad.id);
			if (use_click_helper) {
				local_min = glm::min(local_min, click_helper->mdx->extent.minimum);
				local_max = glm::max(local_max, click_helper->mdx->extent.maximum);
			}

			glm::vec3 min;
			glm::vec3 max;
			// From local space to world space
			transform_aabb_non_uniform(local_min, local_max, min, max, doodad.skeleton.matrix);

			if (intersect_aabb(min, max, ray_origin, ray_direction)) {
				doodad.mesh->render_color_coded(doodad.skeleton, i + 1);

				if (use_click_helper) {
					auto a = SkeletalModelInstance(click_helper->mdx);
					a.matrix = doodad.skeleton.matrix;
					a.update(0.016f);
					click_helper->render_color_coded(a, i + 1);
				}
			}
		}

		glm::u8vec4 color;
		glReadPixels(mouse_position.x, window_height - mouse_position.y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, &color);

		glBindFramebuffer(GL_FRAMEBUFFER, old_fbo);
		glBindVertexArray(old_vao);
		glEnable(GL_BLEND);

		const int index = color.r + (color.g << 8) + (color.b << 16);
		if (index != 0) {
			return {index - 1};
		} else {
			return {};
		}
	}

  private:
	void render_opaque(const bool render_hd, const hive::unordered_map<const SkinnedMesh*, PerMeshOffsets>& mesh_offsets) const {
		std::vector<SkinnedMeshGlobals::DrawElementsIndirectCommand> commands;
		std::vector<SkinnedMeshGlobals::DrawInfo> draw_infos;
		// Parallel to commands: how many state changes precede the layer in its own model, then its state.
		std::vector<std::pair<uint32_t, SkinnedMesh::DrawState>> keys;

		for (const auto* mesh : skinned_meshes) {
			if (!mesh->has_mesh) {
				continue;
			}
			const auto it = mesh_offsets.find(mesh);
			if (it == mesh_offsets.end()) {
				continue;
			}
			const auto& off = it->second;

			const auto& entries = render_hd ? mesh->opaque_entries_hd : mesh->opaque_entries_sd;
			if (entries.empty()) {
				continue;
			}
			const GLuint instance_count = static_cast<GLuint>(mesh->render_jobs.size());
			const uint32_t bone_count = mesh->bone_count;
			const uint32_t skip_count = static_cast<uint32_t>(mesh->skip_count);

			for (const auto& e : entries) {
				commands.push_back({
					.count = e.count,
					.instanceCount = instance_count,
					.firstIndex = e.first_index,
					.baseVertex = e.base_vertex,
					.baseInstance = 0,
				});
				SkinnedMeshGlobals::DrawInfo di {};
				di.instance_offset = off.instance_offset;
				di.bone_offset = off.bone_offset;
				di.bone_count = bone_count;
				di.layer_color_offset = off.layer_color_offset;
				di.layer_skip_count = skip_count;
				di.layer_index_global = e.layer_index_global;
				di.layer_index_local = e.layer_index_local;
				di.layer_animation_stride = static_cast<uint32_t>(mesh->animated_layers.size());
				di.layer_animation_offset = e.animation_slot < 0 ? no_layer_animation : off.layer_animation_offset + e.animation_slot;
				di.skin_average = e.skin_average;
				draw_infos.push_back(di);
				keys.emplace_back(e.run, e.state);
			}
		}

		if (commands.empty()) {
			return;
		}

		// Batch equal draw states across meshes without reordering the layers of any one mesh.
		const std::vector<size_t> perm = layer_animation::batch_order(std::span<const std::pair<uint32_t, SkinnedMesh::DrawState>>(keys));

		std::vector<SkinnedMeshGlobals::DrawElementsIndirectCommand> sorted_commands(commands.size());
		std::vector<SkinnedMeshGlobals::DrawInfo> sorted_infos(commands.size());
		std::vector<SkinnedMesh::DrawState> sorted_states(commands.size());
		for (size_t i = 0; i < perm.size(); i++) {
			sorted_commands[i] = commands[perm[i]];
			sorted_infos[i] = draw_infos[perm[i]];
			sorted_states[i] = keys[perm[i]].second;
		}

		auto& g = skinned_mesh_globals;
		glNamedBufferData(
			g.indirect_buffer,
			sorted_commands.size() * sizeof(SkinnedMeshGlobals::DrawElementsIndirectCommand),
			sorted_commands.data(),
			GL_DYNAMIC_DRAW
		);
		glNamedBufferData(
			g.draw_infos_ssbo,
			sorted_infos.size() * sizeof(SkinnedMeshGlobals::DrawInfo),
			sorted_infos.data(),
			GL_DYNAMIC_DRAW
		);
		// glNamedBufferData orphans the buffer object, so we must rebind for it to be visible at the binding point.
		glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 12, g.draw_infos_ssbo);
		glBindBuffer(GL_DRAW_INDIRECT_BUFFER, g.indirect_buffer);

		size_t groups = 0;

		size_t group_start = 0;
		while (group_start < sorted_commands.size()) {
			size_t group_end = group_start + 1;
			while (group_end < sorted_commands.size() && sorted_states[group_end] == sorted_states[group_start]) {
				group_end++;
			}
			groups += 1;
			const auto& s = sorted_states[group_start];
			glBlendFunc(s.src_factor, s.dst_factor);
			if (s.cull_face) {
				glEnable(GL_CULL_FACE);
			} else {
				glDisable(GL_CULL_FACE);
			}
			if (s.depth_test) {
				glEnable(GL_DEPTH_TEST);
			} else {
				glDisable(GL_DEPTH_TEST);
			}
			glDepthMask(s.depth_mask);

			glUniform1ui(8, static_cast<GLuint>(group_start));
			glMultiDrawElementsIndirect(
				GL_TRIANGLES,
				GL_UNSIGNED_SHORT,
				reinterpret_cast<void*>(group_start * sizeof(SkinnedMeshGlobals::DrawElementsIndirectCommand)),
				static_cast<GLsizei>(group_end - group_start),
				0
			);
			group_start = group_end;
		}
		// std::println("opaque commands {}, groups {}", sorted_commands.size(), groups);
	}

	void render_transparent(
		const bool render_hd,
		const hive::unordered_map<const SkinnedMesh*, PerMeshOffsets>& mesh_offsets,
		const std::vector<glm::vec4>& staging_layer_colors
	) const {
		std::vector<SkinnedMeshGlobals::DrawElementsIndirectCommand> commands;
		std::vector<SkinnedMeshGlobals::DrawInfo> draw_infos;
		std::vector<SkinnedMesh::DrawState> states;

		for (const auto& inst : skinned_transparent_instances) {
			SkinnedMesh* mesh = inst.mesh;
			const auto it = mesh_offsets.find(mesh);
			if (it == mesh_offsets.end()) {
				continue;
			}
			const auto& [instance_offset, bone_offset, layer_color_offset, layer_animation_offset] = it->second;

			const auto& entries = render_hd ? mesh->transparent_entries_hd : mesh->transparent_entries_sd;
			if (entries.empty()) {
				continue;
			}
			const uint32_t bone_count = mesh->bone_count;
			const uint32_t skip_count = static_cast<uint32_t>(mesh->skip_count);
			const uint32_t instance_id = inst.instance_id;

			for (const auto& e : entries) {
				const size_t color_idx = layer_color_offset + instance_id * skip_count + e.layer_index_local;
				// 0 is the per-factor cull (layer_animation::instance_layer_alpha); a small product of two visible factors still draws.
				if (color_idx < staging_layer_colors.size() && staging_layer_colors[color_idx].a <= 0.f) {
					continue;
				}
				commands.push_back({
					.count = e.count,
					.instanceCount = 1u,
					.firstIndex = e.first_index,
					.baseVertex = e.base_vertex,
					.baseInstance = 0,
				});
				SkinnedMeshGlobals::DrawInfo di {};
				di.instance_offset = instance_offset + instance_id;
				di.bone_offset = bone_offset + instance_id * bone_count;
				di.bone_count = bone_count;
				di.layer_color_offset = layer_color_offset + instance_id * skip_count;
				di.layer_skip_count = skip_count;
				di.layer_index_global = e.layer_index_global;
				di.layer_index_local = e.layer_index_local;
				di.layer_animation_stride = static_cast<uint32_t>(mesh->animated_layers.size());
				di.layer_animation_offset = e.animation_slot < 0
					? no_layer_animation
					: layer_animation_offset + instance_id * di.layer_animation_stride + e.animation_slot;
				di.skin_average = e.skin_average;
				draw_infos.push_back(di);
				states.push_back(e.state);
			}
		}

		if (commands.empty()) {
			return;
		}

		auto& g = skinned_mesh_globals;
		glNamedBufferData(
			g.indirect_buffer,
			commands.size() * sizeof(SkinnedMeshGlobals::DrawElementsIndirectCommand),
			commands.data(),
			GL_DYNAMIC_DRAW
		);
		glNamedBufferData(g.draw_infos_ssbo, draw_infos.size() * sizeof(SkinnedMeshGlobals::DrawInfo), draw_infos.data(), GL_DYNAMIC_DRAW);
		glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 12, g.draw_infos_ssbo);
		glBindBuffer(GL_DRAW_INDIRECT_BUFFER, g.indirect_buffer);

		// Walk in order (distance-sorted) and coalesce only adjacent same-state runs.
		size_t groups = 0;
		size_t group_start = 0;
		while (group_start < commands.size()) {
			size_t group_end = group_start + 1;
			while (group_end < commands.size() && states[group_end] == states[group_start]) {
				group_end++;
			}

			groups += 1;

			const auto& s = states[group_start];
			glBlendFunc(s.src_factor, s.dst_factor);
			if (s.cull_face) {
				glEnable(GL_CULL_FACE);
			} else {
				glDisable(GL_CULL_FACE);
			}
			if (s.depth_test) {
				glEnable(GL_DEPTH_TEST);
			} else {
				glDisable(GL_DEPTH_TEST);
			}

			glUniform1ui(8, static_cast<GLuint>(group_start));
			glMultiDrawElementsIndirect(
				GL_TRIANGLES,
				GL_UNSIGNED_SHORT,
				reinterpret_cast<void*>(group_start * sizeof(SkinnedMeshGlobals::DrawElementsIndirectCommand)),
				static_cast<GLsizei>(group_end - group_start),
				0
			);
			group_start = group_end;
		}
		// std::println("transparent commands {}, groups {}", commands.size(), groups);
	}
};
