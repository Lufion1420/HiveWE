export module VfxEffectRenderer;

import std;
import MDX;
import EditableMesh;
import Shader;
import SkeletalModelInstance;
import VfxEffectInstance;
import <glm/glm.hpp>;
import <glm/gtc/quaternion.hpp>;
import <glad/glad.h>;

/// Drawing of the effects of a VFX Sandbox composition, and the owner of the GL data that takes.
///
/// Lifetime. An EffectInstance owns no GL data. Everything an effect needs on the GPU (vertex arrays, buffers, particle buffers, texture
/// references) is the EditableMesh of its model, and EffectMeshes owns one per model, shared by all effects of that model. Vertex arrays
/// belong to one GL context: get, release, clear and the destructor need the context the meshes were built in to be current, so a
/// widget keeps its EffectMeshes as a member and clears it with its context current before the context goes (as
/// ModelEditorGLWidget::release_gl does). Textures stay in resource_manager after a mesh is gone; the owner's user evicts them
/// (snapshot_keys, evict_unused_since) with the same context current.
export namespace vfx {
	/// The camera effects are drawn with: its matrix and its axes in the world.
	struct DrawCamera {
		glm::mat4 projection_view = glm::mat4(1.f);
		glm::vec3 right = glm::vec3(1.f, 0.f, 0.f);
		glm::vec3 up = glm::vec3(0.f, 0.f, 1.f);
		/// Forward, also the direction the light falls in
		glm::vec3 direction = glm::vec3(0.f, 1.f, 0.f);
	};

	/// Draw the opaque pass of every effect, then the transparent pass of every effect, then the particles of every effect.
	enum class DrawPass { opaque, transparent, particles };

	/// One pass of `effect` with its model's mesh: SD and HD layers for the mesh passes, placed by the effect's matrix and lit in model
	/// space; the particles are in the world already. Draws nothing in a phase that hides that part. Sets the blend, depth and shader
	/// state it needs and leaves it changed.
	void draw_effect(
		const DrawPass pass,
		const EditableMesh& mesh,
		const EffectInstance& effect,
		const DrawCamera& camera,
		const Shader& sd,
		const Shader& hd,
		const int team_color = 0
	) {
		const SkeletalModelInstance& skeleton = effect.skeleton();
		if (pass == DrawPass::particles) {
			if (effect.particles_visible()) {
				// The last mesh layer drawn may have switched the depth test off.
				glEnable(GL_DEPTH_TEST);
				mesh.render_particles(skeleton, camera.projection_view, camera.right, camera.up, camera.direction);
			}
			return;
		}
		if (!effect.meshes_visible()) {
			return;
		}

		const glm::mat4 projection_view = camera.projection_view * skeleton.matrix;
		const glm::vec3 light = glm::inverse(effect_rotation(effect.effect())) * camera.direction;
		const glm::vec4 tint = effect.mesh_tint();

		glEnable(GL_BLEND);
		glEnable(GL_DEPTH_TEST);
		glDepthMask(pass == DrawPass::opaque);
		for (const bool render_hd : { false, true }) {
			(render_hd ? hd : sd).use();
			if (pass == DrawPass::opaque) {
				mesh.render_opaque(render_hd, team_color, skeleton, projection_view, light, tint);
			} else {
				mesh.render_transparent(render_hd, team_color, skeleton, projection_view, light, tint);
			}
		}
		glDepthMask(GL_TRUE);
	}

	/// One mesh per model. See the lifetime note above.
	class EffectMeshes {
	  public:
		EffectMeshes() = default;
		EffectMeshes(const EffectMeshes&) = delete;
		EffectMeshes& operator=(const EffectMeshes&) = delete;

		/// The mesh of `model`, built on first use with `textures`, and owned here until release, clear or the destructor. The model
		/// must have passed MDX::render_problem (EffectInstance::create checks that). When the mesh cannot be built nothing is kept.
		std::expected<const EditableMesh*, std::string> get(const std::shared_ptr<mdx::MDX>& model, const ModelTextureSource& textures) {
			if (!model) {
				return std::unexpected("No model.");
			}
			if (const auto found = meshes.find(model.get()); found != meshes.end()) {
				return found->second.get();
			}
			try {
				auto mesh = std::make_unique<EditableMesh>(model, std::nullopt, textures);
				const EditableMesh* result = mesh.get();
				// The mesh holds the model, so its address stays this model's while the entry lives.
				meshes.emplace(model.get(), std::move(mesh));
				return result;
			} catch (const std::exception& e) {
				return std::unexpected(std::format("The model cannot be displayed: {}", e.what()));
			} catch (...) {
				return std::unexpected("The model cannot be displayed.");
			}
		}

		void release(const mdx::MDX* model) {
			meshes.erase(model);
		}

		void clear() {
			meshes.clear();
		}

		std::size_t size() const {
			return meshes.size();
		}

	  private:
		std::unordered_map<const mdx::MDX*, std::unique_ptr<EditableMesh>> meshes;
	};
} // namespace vfx
