// The --qa-model-editor-script steps "fx-view", "fx-check", "fx-repeat" and "fx-folder": they draw a vfx::EffectInstance into a
// framebuffer of their own, in the shown view's GL context. The editor's skeleton and model are only read. Usage: the step list above
// ModelEditor::run_qa_script in model_editor.cpp.

#include <glad/glad.h>

#include <QElapsedTimer>
#include <QFile>
#include <QImage>
#include <QRect>
#include <QString>
#include <QStringList>

#include "model_editor.h"
#include "model_editor_glwidget.h"
#include "browse_models_dialog.h" // qa_working_set_mb

import std;
import EditableMesh;
import MDX;
import ModelCatalog;
import ModelFolder;
import ParticleEmitter2Simulation;
import PreviewView;
import ResourceManager;
import Shader;
import SkeletalModelInstance;
import VfxComposition;
import VfxPlayback;
import VfxEffectInstance;
import VfxEffectRenderer;
import <glm/glm.hpp>;
import <glm/gtc/matrix_transform.hpp>;

namespace {
	using QaLog = std::function<void(const QString&, const QString&)>;

	/// A picture of the QA framebuffer, bottom row first as GL reads it, RGBA with the alpha always 255.
	struct Picture {
		int width = 0;
		int height = 0;
		std::vector<std::uint8_t> pixels;

		bool operator==(const Picture&) const = default;

		bool is_drawn(const std::size_t pixel) const {
			return pixels[pixel * 4] != 0 || pixels[pixel * 4 + 1] != 0 || pixels[pixel * 4 + 2] != 0;
		}

		/// Pixels that are not the black background
		std::size_t drawn() const {
			std::size_t count = 0;
			for (std::size_t i = 0; i < pixels.size() / 4; ++i) {
				count += is_drawn(i);
			}
			return count;
		}

		/// The box around the drawn pixels, empty without any.
		QRect box() const {
			int left = width;
			int right = -1;
			int top = height;
			int bottom = -1;
			for (int y = 0; y < height; ++y) {
				for (int x = 0; x < width; ++x) {
					if (is_drawn(static_cast<std::size_t>(y) * width + x)) {
						left = std::min(left, x);
						right = std::max(right, x);
						const int from_top = height - 1 - y;
						top = std::min(top, from_top);
						bottom = std::max(bottom, from_top);
					}
				}
			}
			return right < 0 ? QRect() : QRect(left, top, right - left + 1, bottom - top + 1);
		}

		bool touches_edge(const QRect& box) const {
			return box.left() <= 0 || box.top() <= 0 || box.right() >= width - 1 || box.bottom() >= height - 1;
		}

		/// Mean of the three channels over the drawn pixels
		double brightness() const {
			std::uint64_t sum = 0;
			std::size_t count = 0;
			for (std::size_t i = 0; i < pixels.size() / 4; ++i) {
				if (is_drawn(i)) {
					sum += pixels[i * 4] + pixels[i * 4 + 1] + pixels[i * 4 + 2];
					++count;
				}
			}
			return count ? static_cast<double>(sum) / (3.0 * static_cast<double>(count)) : 0.0;
		}

		/// FNV-1a
		std::uint64_t hash() const {
			std::uint64_t value = 14695981039346656037ull;
			for (const std::uint8_t byte : pixels) {
				value = (value ^ byte) * 1099511628211ull;
			}
			return value;
		}

		bool save(const QString& path) const {
			const QImage bottom_up(pixels.data(), width, height, width * 4, QImage::Format_RGBA8888);
			QImage top_down(width, height, QImage::Format_RGBA8888);
			if (top_down.isNull()) {
				return false;
			}
			for (int y = 0; y < height; ++y) {
				std::memcpy(top_down.scanLine(y), bottom_up.constScanLine(height - 1 - y), static_cast<std::size_t>(width) * 4);
			}
			return top_down.save(path);
		}
	};

	/// The GL state the steps change, put back on destruction.
	class GlStateGuard {
	  public:
		GlStateGuard() {
			glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &draw_framebuffer);
			glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &read_framebuffer);
			glGetIntegerv(GL_VIEWPORT, viewport);
			glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vertex_array);
			glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &array_buffer);
			glGetIntegerv(GL_CURRENT_PROGRAM, &program);
			glGetIntegerv(GL_SHADER_STORAGE_BUFFER_BINDING, &storage_buffer);
			glGetIntegeri_v(GL_SHADER_STORAGE_BUFFER_BINDING, EditableMesh::bone_binding, &bone_buffer);
			glGetIntegerv(GL_DEPTH_FUNC, &depth_func);
			glGetIntegerv(GL_BLEND_SRC_RGB, &blend[0]);
			glGetIntegerv(GL_BLEND_DST_RGB, &blend[1]);
			glGetIntegerv(GL_BLEND_SRC_ALPHA, &blend[2]);
			glGetIntegerv(GL_BLEND_DST_ALPHA, &blend[3]);
			glGetIntegerv(GL_POLYGON_MODE, polygon_mode);
			glGetFloatv(GL_COLOR_CLEAR_VALUE, clear_color);
			glGetBooleanv(GL_DEPTH_WRITEMASK, &depth_mask);
			glGetBooleanv(GL_COLOR_WRITEMASK, color_mask);
			blend_on = glIsEnabled(GL_BLEND);
			depth_on = glIsEnabled(GL_DEPTH_TEST);
			cull_on = glIsEnabled(GL_CULL_FACE);
		}

		~GlStateGuard() {
			glBindFramebuffer(GL_DRAW_FRAMEBUFFER, draw_framebuffer);
			glBindFramebuffer(GL_READ_FRAMEBUFFER, read_framebuffer);
			glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
			glBindVertexArray(vertex_array);
			glBindBuffer(GL_ARRAY_BUFFER, array_buffer);
			glUseProgram(program);
			glBindBufferBase(GL_SHADER_STORAGE_BUFFER, EditableMesh::bone_binding, bone_buffer);
			glBindBuffer(GL_SHADER_STORAGE_BUFFER, storage_buffer);
			glDepthFunc(depth_func);
			glBlendFuncSeparate(blend[0], blend[1], blend[2], blend[3]);
			glPolygonMode(GL_FRONT_AND_BACK, polygon_mode[0]);
			glClearColor(clear_color[0], clear_color[1], clear_color[2], clear_color[3]);
			glDepthMask(depth_mask);
			glColorMask(color_mask[0], color_mask[1], color_mask[2], color_mask[3]);
			blend_on ? glEnable(GL_BLEND) : glDisable(GL_BLEND);
			depth_on ? glEnable(GL_DEPTH_TEST) : glDisable(GL_DEPTH_TEST);
			cull_on ? glEnable(GL_CULL_FACE) : glDisable(GL_CULL_FACE);
		}

		GlStateGuard(const GlStateGuard&) = delete;
		GlStateGuard& operator=(const GlStateGuard&) = delete;

	  private:
		GLint draw_framebuffer = 0;
		GLint read_framebuffer = 0;
		GLint viewport[4] = {};
		GLint vertex_array = 0;
		GLint array_buffer = 0;
		GLint program = 0;
		GLint storage_buffer = 0;
		GLint bone_buffer = 0;
		GLint depth_func = 0;
		GLint blend[4] = {};
		GLint polygon_mode[2] = {};
		GLfloat clear_color[4] = {};
		GLboolean depth_mask = GL_TRUE;
		GLboolean color_mask[4] = {};
		GLboolean blend_on = GL_FALSE;
		GLboolean depth_on = GL_FALSE;
		GLboolean cull_on = GL_FALSE;
	};

	/// The framebuffer the steps draw into, in the current context.
	class Canvas {
	  public:
		Canvas(const int width, const int height) : width(width), height(height) {
			glCreateFramebuffers(1, &framebuffer);
			glCreateRenderbuffers(2, renderbuffers);
			glNamedRenderbufferStorage(renderbuffers[0], GL_RGBA8, width, height);
			glNamedRenderbufferStorage(renderbuffers[1], GL_DEPTH24_STENCIL8, width, height);
			glNamedFramebufferRenderbuffer(framebuffer, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, renderbuffers[0]);
			glNamedFramebufferRenderbuffer(framebuffer, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, renderbuffers[1]);
		}

		~Canvas() {
			glDeleteFramebuffers(1, &framebuffer);
			glDeleteRenderbuffers(2, renderbuffers);
		}

		Canvas(const Canvas&) = delete;
		Canvas& operator=(const Canvas&) = delete;

		bool valid() const {
			return glCheckNamedFramebufferStatus(framebuffer, GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
		}

		/// Clears to black, runs `passes` with the Model Editor's starting state and the alpha kept opaque, and reads the picture.
		Picture draw(const std::function<void()>& passes) const {
			glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
			glViewport(0, 0, width, height);
			glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
			glEnable(GL_DEPTH_TEST);
			glEnable(GL_CULL_FACE);
			glEnable(GL_BLEND);
			glDepthFunc(GL_LEQUAL);
			glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
			glDepthMask(GL_TRUE);
			glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
			glClearColor(0.f, 0.f, 0.f, 1.f);
			glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
			glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_FALSE);
			passes();
			Picture picture { width, height, std::vector<std::uint8_t>(static_cast<std::size_t>(width) * height * 4) };
			glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, picture.pixels.data());
			return picture;
		}

		const int width;
		const int height;

	  private:
		GLuint framebuffer = 0;
		GLuint renderbuffers[2] = {};
	};

	struct Scene {
		const Canvas& canvas;
		const Shader& sd;
		const Shader& hd;
		vfx::DrawCamera camera;
	};

	constexpr std::initializer_list<vfx::DrawPass> mesh_passes = { vfx::DrawPass::opaque, vfx::DrawPass::transparent };
	constexpr std::initializer_list<vfx::DrawPass> particle_passes = { vfx::DrawPass::particles };
	constexpr std::initializer_list<vfx::DrawPass> all_passes = {
		vfx::DrawPass::opaque, vfx::DrawPass::transparent, vfx::DrawPass::particles,
	};

	Picture draw_picture(
		const Scene& scene,
		const EditableMesh& mesh,
		const vfx::EffectInstance& effect,
		const std::initializer_list<vfx::DrawPass> passes
	) {
		return scene.canvas.draw([&] {
			for (const vfx::DrawPass pass : passes) {
				vfx::draw_effect(pass, mesh, effect, scene.camera, scene.sd, scene.hd);
			}
		});
	}

	vfx::DrawCamera draw_camera(const ModelEditorCamera& camera) {
		return { camera.projection_view, camera.X, camera.Y, camera.direction };
	}

	glm::mat3 camera_basis_of(const Scene& scene) {
		// The basis camera_basis_from_view gives for the view matrix: right, up, backward.
		return glm::mat3(scene.camera.right, scene.camera.up, -scene.camera.direction);
	}

	const char* phase_name(const vfx::Phase phase) {
		switch (phase) {
			case vfx::Phase::waiting:
				return "waiting";
			case vfx::Phase::alive:
				return "alive";
			case vfx::Phase::dying:
				return "dying";
			case vfx::Phase::lingering:
				return "lingering";
			case vfx::Phase::gone:
				return "gone";
		}
		return "?";
	}

	QString box_text(const QRect& box) {
		return box.isEmpty() ? QString("none") : QString("%1x%2 at %3,%4").arg(box.width()).arg(box.height()).arg(box.x()).arg(box.y());
	}

	/// Drains the error flags and returns the first one.
	GLenum take_gl_error() {
		const GLenum first = glGetError();
		for (int i = 0; i < 32 && glGetError() != GL_NO_ERROR; ++i) {}
		return first;
	}

	vfx::Effect default_effect() {
		vfx::Effect effect;
		effect.id = 1;
		return effect;
	}

	/// A new instance of `effect`, sought to `time` with the scene's camera.
	std::expected<vfx::EffectInstance, std::string> effect_at(
		const std::shared_ptr<mdx::MDX>& model,
		const Scene& scene,
		const vfx::Effect& effect,
		const std::initializer_list<double> times
	) {
		auto instance = vfx::EffectInstance::create(model, effect);
		if (instance) {
			instance->set_camera_basis(camera_basis_of(scene));
			for (const double time : times) {
				instance->seek(time);
			}
		}
		return instance;
	}

	/// The first `count` entries of both are the same bytes (NaN compares equal to itself).
	template <typename T>
	bool same_bytes(const std::vector<T>& a, const std::vector<T>& b, const std::size_t count) {
		return a.size() >= count && b.size() >= count && (count == 0 || std::memcmp(a.data(), b.data(), count * sizeof(T)) == 0);
	}

	bool same_pools(const SkeletalModelInstance& a, const SkeletalModelInstance& b) {
		if (a.particles.pools.size() != b.particles.pools.size()) {
			return false;
		}
		for (std::size_t i = 0; i < a.particles.pools.size(); ++i) {
			const EmitterPool& left = a.particles.pools[i];
			const EmitterPool& right = b.particles.pools[i];
			const std::size_t alive = left.alive_count;
			if (alive != right.alive_count || left.rng_state != right.rng_state
				|| std::bit_cast<std::uint32_t>(left.emission_accumulator) != std::bit_cast<std::uint32_t>(right.emission_accumulator)
				|| !same_bytes(left.positions, right.positions, alive) || !same_bytes(left.velocities, right.velocities, alive)
				|| !same_bytes(left.ages, right.ages, alive) || !same_bytes(left.key_frames, right.key_frames, alive)) {
				return false;
			}
		}
		return true;
	}

	/// Where the live particles are in the world.
	std::vector<glm::vec3> particle_positions(const SkeletalModelInstance& skeleton) {
		std::vector<glm::vec3> positions;
		for (std::size_t i = 0; i < skeleton.particles.pools.size(); ++i) {
			const EmitterPool& pool = skeleton.particles.pools[i];
			const bool model_space = (skeleton.model->emitters2[i].node.flags & mdx::Node::model_space) != 0;
			const glm::mat4 matrix = model_space ? skeleton.emitter_world_matrix(i) : glm::mat4(1.f);
			for (std::size_t particle = 0; particle < pool.alive_count; ++particle) {
				positions.emplace_back(matrix * glm::vec4(pool.positions[particle], 1.f));
			}
		}
		return positions;
	}

	/// An emitter names a picture cell its texture atlas does not have. The renderer samples outside the texture there, at its clamped
	/// edge, so what shows depends on the size on screen.
	bool has_cell_outside_atlas(const mdx::MDX& model) {
		return std::ranges::any_of(model.emitters2, [](const mdx::ParticleEmitter2& e) {
			const std::uint64_t cells = static_cast<std::uint64_t>(std::max(e.rows, 1u)) * std::max(e.columns, 1u);
			const auto outside = [&](const glm::uvec3& interval) { return interval.x >= cells || interval.y >= cells; };
			const bool head = e.head_or_tail == 0 || e.head_or_tail == 2;
			const bool tail = e.head_or_tail == 1 || e.head_or_tail == 2;
			return (head && (outside(e.head_intervals) || outside(e.head_decay_intervals)))
				|| (tail && (outside(e.tail_intervals) || outside(e.tail_decay_intervals)));
		});
	}

	struct CheckResult {
		char id;
		/// "PASS", "FAIL" or "SKIP"
		const char* kind;
		QString text;
	};

	struct Battery {
		std::vector<CheckResult> results;
		double seek_600_ms = 0.0;
	};

	/// The fx-check checks a) to i) at `t` composition seconds. `model` must be the mesh's model.
	Battery run_battery(const std::shared_ptr<mdx::MDX>& model, const EditableMesh& mesh, const Scene& scene, const double t) {
		Battery battery;
		const auto result = [&](const char id, const bool ok, const QString& text) {
			battery.results.push_back({ id, ok ? "PASS" : "FAIL", text });
		};
		const auto skip = [&](const char id, const QString& text) { battery.results.push_back({ id, "SKIP", text }); };
		take_gl_error();

		const auto at = [&](const vfx::Effect& effect, const std::initializer_list<double> times) {
			auto instance = effect_at(model, scene, effect, times);
			if (!instance) {
				throw std::runtime_error(instance.error());
			}
			return std::move(*instance);
		};

		try {
			vfx::EffectInstance a = at(default_effect(), { t });
			const Picture mesh_a = draw_picture(scene, mesh, a, mesh_passes);
			const Picture particles_a = draw_picture(scene, mesh, a, particle_passes);
			const Picture full_a = draw_picture(scene, mesh, a, all_passes);
			const std::size_t alive = a.alive_particles();
			const bool mesh_drawn = mesh_a.drawn() > 0;
			const bool nothing = !mesh_drawn && alive == 0;
			const QString no_mesh = model->geosets.empty() ? QString("model has no meshes")
				: !a.meshes_visible() ? QString("meshes hidden at t (phase %1)").arg(phase_name(a.phase()))
									  : QString("the meshes draw no pixel at t");
			const QString nothing_at_t = QString("no mesh pixel and no live particle at t (%1)").arg(no_mesh);
			// Without a pixel there is nothing a picture comparison could tell apart.
			const bool blank = !mesh_drawn && particles_a.drawn() == 0;
			const QString blank_at_t = QString("no pixel drawn at t (%1; %2 live particles)").arg(no_mesh).arg(alive);

			{ // a) any way to a time gives the same effect
				vfx::EffectInstance b = at(default_effect(), { t / 2.0, t });
				vfx::EffectInstance c = at(default_effect(), { t + 1.0, t });
				const bool pools_b = same_pools(a.skeleton(), b.skeleton());
				const bool pools_c = same_pools(a.skeleton(), c.skeleton());
				const bool picture_b = draw_picture(scene, mesh, b, all_passes) == full_a;
				const bool picture_c = draw_picture(scene, mesh, c, all_passes) == full_a;
				const QString text = QString("direct against via t/2: pools %1, picture %2; against t+1 then t: pools %3, picture %4; "
											 "%5 particles")
										 .arg(pools_b ? "same" : "DIFFER", picture_b ? "same" : "DIFFERS", pools_c ? "same" : "DIFFER",
											 picture_c ? "same" : "DIFFERS")
										 .arg(alive);
				if (nothing && pools_b && pools_c && picture_b && picture_c) {
					skip('a', nothing_at_t);
				} else {
					result('a', pools_b && pools_c && picture_b && picture_c, text);
				}
			}

			// b) the default tint draws what the calls without a tint argument draw
			if (!mesh_drawn) {
				skip('b', no_mesh);
			} else {
				const Picture plain = scene.canvas.draw([&] {
					const SkeletalModelInstance& skeleton = a.skeleton();
					const glm::mat4& pv = scene.camera.projection_view;
					const glm::vec3& light = scene.camera.direction;
					glDepthMask(GL_TRUE);
					scene.sd.use();
					mesh.render_opaque(false, 0, skeleton, pv, light);
					scene.hd.use();
					mesh.render_opaque(true, 0, skeleton, pv, light);
					glEnable(GL_BLEND);
					glDepthMask(GL_FALSE);
					scene.sd.use();
					mesh.render_transparent(false, 0, skeleton, pv, light);
					scene.hd.use();
					mesh.render_transparent(true, 0, skeleton, pv, light);
					glDepthMask(GL_TRUE);
				});
				result('b', plain == mesh_a, QString("%1 mesh pixels, without a tint argument %2").arg(mesh_a.drawn()).arg(plain.drawn()));
			}

			// Tint and opacity change a sought effect without a restart.
			const auto changed = [&](const vfx::Effect& effect) {
				vfx::EffectInstance instance = at(default_effect(), { t });
				const std::size_t resets = instance.stats().resets;
				instance.set_effect(effect);
				instance.seek(t);
				if (instance.stats().resets != resets) {
					throw std::runtime_error("a tint or opacity change restarted the effect");
				}
				return instance;
			};

			vfx::Effect half = default_effect();
			half.opacity = 0.5f;
			vfx::EffectInstance halved = changed(half);

			// c) opacity 0
			if (blank) {
				skip('c', blank_at_t);
			} else {
				vfx::Effect none = default_effect();
				none.opacity = 0.f;
				const vfx::EffectInstance instance = changed(none);
				const std::size_t mesh_pixels = draw_picture(scene, mesh, instance, mesh_passes).drawn();
				const bool same = draw_picture(scene, mesh, instance, particle_passes) == particles_a;
				result('c', mesh_pixels == 0 && same,
					QString("opacity 0: %1 mesh pixels (opaque %2), particle picture %3 (%4 pixels)")
						.arg(mesh_pixels)
						.arg(mesh_a.drawn())
						.arg(same ? "unchanged" : "CHANGED")
						.arg(particles_a.drawn()));
			}

			// d) opacity 0.5
			if (!mesh_drawn) {
				skip('d', no_mesh);
			} else {
				const Picture picture = draw_picture(scene, mesh, halved, mesh_passes);
				result('d', picture.drawn() > 0 && picture != mesh_a,
					QString("opacity 0.5: %1 mesh pixels, brightness %2 (opaque %3, %4)")
						.arg(picture.drawn())
						.arg(picture.brightness(), 0, 'f', 1)
						.arg(mesh_a.drawn())
						.arg(mesh_a.brightness(), 0, 'f', 1));
			}

			// e) red tint
			const bool has_hd = std::ranges::any_of(mesh.draw_items, [&](const EditableMesh::DrawItem& item) {
				return mesh.mdx->materials[mesh.geosets[item.entry].material_id].layers[item.layer].hd;
			});
			if (blank) {
				skip('e', blank_at_t);
			} else if (has_hd) {
				skip('e', "HD layers add emissive light after the tint");
			} else {
				vfx::Effect red = default_effect();
				red.tint = { 255, 0, 0 };
				const vfx::EffectInstance instance = changed(red);
				const Picture picture = draw_picture(scene, mesh, instance, mesh_passes);
				std::size_t lit = 0;
				std::size_t other = 0;
				for (std::size_t i = 0; i < picture.pixels.size(); i += 4) {
					lit += picture.pixels[i] != 0;
					other += picture.pixels[i + 1] != 0 || picture.pixels[i + 2] != 0;
				}
				const bool same = draw_picture(scene, mesh, instance, particle_passes) == particles_a;
				const QString text = QString("tint 255,0,0: %1 red mesh pixels, %2 with green or blue, particle picture %3")
										 .arg(lit)
										 .arg(other)
										 .arg(same ? "unchanged" : "CHANGED");
				if (other == 0 && same && lit == 0 && particles_a.drawn() == 0) {
					skip('e', "nothing stays lit under a red tint (no red in the meshes)");
				} else {
					result('e', other == 0 && same, text);
				}
			}

			// f) placement, seen by a camera drawn back to a third so there is room to move and grow
			{
				Scene wide = scene;
				const glm::mat4 draw_back = glm::scale(glm::mat4(1.f), glm::vec3(1.f / 3.f, 1.f / 3.f, 1.f));
				wide.camera.projection_view = draw_back * scene.camera.projection_view;
				const vfx::EffectInstance base = at(default_effect(), { t });
				const Picture full = draw_picture(wide, mesh, base, all_passes);
				const QRect box = full.box();

				const float radius = glm::length(model->extent.maximum - model->extent.minimum) * 0.5f;
				const float distance = std::isfinite(radius) ? std::clamp(radius, 64.f, 5000.f) : 64.f;
				const glm::vec4 from = wide.camera.projection_view * glm::vec4(0.f, 0.f, 0.f, 1.f);
				const glm::vec4 to = wide.camera.projection_view * glm::vec4(distance, 0.f, 0.f, 1.f);
				const glm::vec2 moved = (glm::vec2(to) / to.w - glm::vec2(from) / from.w)
					* glm::vec2(static_cast<float>(full.width), static_cast<float>(full.height)) * 0.5f;
				if (box.isEmpty()) {
					skip('f', "nothing drawn at t, so nothing to move, grow or turn");
				} else {
					QStringList notes;
					int tested = 0;
					bool ok = true;
					const auto part = [&](const bool good, const QString& text) {
						++tested;
						ok = ok && good;
						notes << (good ? text : "FAILED " + text);
					};

					if (full.touches_edge(box) || !(glm::length(moved) >= 4.f)) {
						notes << "offset not testable (the picture reaches the edge, or the view looks along x)";
					} else {
						vfx::Effect offset = default_effect();
						offset.offset_x = distance;
						const QRect shifted = draw_picture(wide, mesh, at(offset, { t }), all_passes).box();
						part(shifted != box, QString("x+%1: box %2 -> %3").arg(distance).arg(box_text(box), box_text(shifted)));
					}

					// Where the effect's origin is in the picture: scale 2 puts everything twice as far from it.
					const QPointF origin(
						(from.x / from.w * 0.5f + 0.5f) * static_cast<float>(full.width),
						(0.5f - from.y / from.w * 0.5f) * static_cast<float>(full.height)
					);
					const auto doubled_leaves_picture = [&](const QRect& r) {
						const QPointF first = origin + (QPointF(r.topLeft()) - origin) * 2.0;
						const QPointF last = origin + (QPointF(r.bottomRight()) - origin) * 2.0;
						return first.x() < 0 || first.y() < 0 || last.x() > full.width - 1 || last.y() > full.height - 1;
					};

					vfx::Effect scaled = default_effect();
					scaled.scale = 2.f;
					const vfx::EffectInstance doubled = at(scaled, { t });
					for (const bool particles : { false, true }) {
						const auto passes = particles ? particle_passes : mesh_passes;
						const Picture before = draw_picture(wide, mesh, base, passes);
						const QRect small = before.box();
						const QString name = particles ? "particle" : "mesh";
						if (small.width() < 4 || small.height() < 4 || before.touches_edge(small) || doubled_leaves_picture(small)) {
							notes << name + " growth not testable (box " + box_text(small) + ", too small or too near the edge)";
							continue;
						}
						const QRect large = draw_picture(wide, mesh, doubled, passes).box();
						const auto area = [](const QRect& r) { return static_cast<long long>(r.width()) * r.height(); };
						const QString text = QString("scale 2 %1 box %2 -> %3").arg(name, box_text(small), box_text(large));
						if (particles && area(large) <= area(small) && has_cell_outside_atlas(*model)) {
							notes << text + " not judged (a particle cell outside the texture atlas)";
							continue;
						}
						part(area(large) > area(small), text);
					}

					const auto turn_changes = [&](const float degrees) {
						vfx::Effect turned = default_effect();
						turned.facing = degrees;
						return draw_picture(wide, mesh, at(turned, { t }), all_passes) != full;
					};
					const bool billboards = std::ranges::any_of(base.skeleton().render_nodes, [](const auto& node) {
						return node.node && billboard_mode(node.node->flags) != BillboardMode::none;
					});
					// How far a half turn moves the particle that it moves most, in pixels
					float turn_moves = 0.f;
					for (const glm::vec3& position : particle_positions(base.skeleton())) {
						const glm::vec4 here = wide.camera.projection_view * glm::vec4(position, 1.f);
						const glm::vec4 there = wide.camera.projection_view * glm::vec4(-position.x, -position.y, position.z, 1.f);
						const glm::vec2 apart = (glm::vec2(there) / there.w - glm::vec2(here) / here.w)
							* glm::vec2(static_cast<float>(full.width), static_cast<float>(full.height)) * 0.5f;
						turn_moves = std::max(turn_moves, glm::length(apart));
					}
					if (box.width() < 4 && box.height() < 4) {
						notes << "facing not testable (box " + box_text(box) + ")";
					} else if (turn_changes(180.f)) {
						part(true, "facing 180 changes the picture");
					} else if (turn_changes(37.f)) {
						part(true, "facing 180 looks the same (symmetric), facing 37 changes the picture");
					} else if (billboards) {
						notes << "turning looks the same (camera-facing nodes)";
					} else if (!mesh_drawn && turn_moves < 2.f) {
						notes << "turning looks the same (every particle sits on the turn axis)";
					} else {
						part(false, "facing 180 and 37 leave the picture the same");
					}

					if (tested == 0) {
						skip('f', notes.join("; "));
					} else {
						result('f', ok, notes.join("; "));
					}
				}
			}

			// g) a None or Transparent layer blends below opacity 1; the opaque pass draws exactly those layers
			{
				const Picture opaque = draw_picture(scene, mesh, a, { vfx::DrawPass::opaque });
				if (opaque.drawn() == 0) {
					skip('g', "no None or Transparent layer draws a pixel at t");
				} else {
					const Picture blended = draw_picture(scene, mesh, halved, { vfx::DrawPass::opaque });
					result('g', blended != opaque,
						QString("opaque pass: %1 pixels, brightness %2; opacity 0.5: %3 pixels, brightness %4")
							.arg(opaque.drawn())
							.arg(opaque.brightness(), 0, 'f', 1)
							.arg(blended.drawn())
							.arg(blended.brightness(), 0, 'f', 1));
				}
			}

			{ // h) the longest seek
				vfx::Effect longest = default_effect();
				longest.end = vfx::EndMode::remove_at;
				longest.remove_at = vfx::max_time;
				vfx::EffectInstance instance = at(longest, {});
				QElapsedTimer timer;
				timer.start();
				const bool there = instance.seek(vfx::max_time);
				battery.seek_600_ms = static_cast<double>(timer.nsecsElapsed()) / 1e6;
				result('h', there && battery.seek_600_ms <= 10'000.0,
					QString("seek to 600 s: %1 ms, %2 full and %3 emitter-only steps, %4 particles, phase %5")
						.arg(battery.seek_600_ms, 0, 'f', 1)
						.arg(instance.stats().full_steps)
						.arg(instance.stats().emitter_steps)
						.arg(instance.alive_particles())
						.arg(phase_name(instance.phase())));
				(void)draw_picture(scene, mesh, instance, all_passes);
			}
		} catch (const std::exception& e) {
			result('x', false, QString("stopped: %1").arg(QString::fromStdString(e.what())));
		}

		const GLenum error = take_gl_error(); // i)
		result('i', error == GL_NO_ERROR, QString("GL error 0x%1").arg(error, 4, 16, QChar('0')));
		return battery;
	}

	struct ViewRequest {
		QString png;
		double time = 0.0;
		vfx::Effect effect;
	};

	/// "<png>,t=<s>[,<key>=<value>...]"
	std::expected<ViewRequest, QString> parse_view(const QString& argument) {
		const QStringList parts = argument.split(',');
		ViewRequest request;
		request.png = parts.value(0);
		request.effect = default_effect();
		bool timed = false;
		for (qsizetype i = 1; i < parts.size(); ++i) {
			const QString key = parts[i].section('=', 0, 0).trimmed();
			const QString text = parts[i].section('=', 1).trimmed();
			if (key == "anim") {
				request.effect.animation = text.toStdString();
				continue;
			}
			bool number = false;
			const double value = text.toDouble(&number);
			if (!number) {
				return std::unexpected("needs a number: " + parts[i]);
			}
			const float single = static_cast<float>(value);
			vfx::Effect& e = request.effect;
			if (key == "t") {
				request.time = value;
				timed = true;
			} else if (key == "x") {
				e.offset_x = single;
			} else if (key == "y") {
				e.offset_y = single;
			} else if (key == "z") {
				e.height = single;
			} else if (key == "scale") {
				e.scale = single;
			} else if (key == "facing") {
				e.facing = single;
			} else if (key == "pitch") {
				e.pitch = single;
			} else if (key == "roll") {
				e.roll = single;
			} else if (key == "opacity") {
				e.opacity = single;
			} else if (key == "r" || key == "g" || key == "b") {
				if (!(value >= 0.0 && value <= 255.0)) {
					return std::unexpected("a tint channel is 0 to 255: " + parts[i]);
				}
				e.tint[key == "r" ? 0 : key == "g" ? 1 : 2] = static_cast<std::uint8_t>(value);
			} else if (key == "speed") {
				e.speed = single;
			} else if (key == "delay") {
				e.delay = value;
			} else if (key == "remove") {
				e.end = vfx::EndMode::remove_at;
				e.remove_at = value;
			} else {
				return std::unexpected("unknown key: " + parts[i]);
			}
		}
		if (!timed) {
			return std::unexpected("needs t=<seconds>");
		}
		return request;
	}

	/// Live GL object names below a bound; glIs* answers for one name at a time.
	struct GlObjects {
		int buffers = 0;
		int vertex_arrays = 0;
		int textures = 0;
		int framebuffers = 0;
		int renderbuffers = 0;
		int programs = 0;

		bool operator==(const GlObjects&) const = default;

		QString text() const {
			return QString("%1 buffers, %2 vertex arrays, %3 textures, %4 framebuffers, %5 renderbuffers, %6 programs")
				.arg(buffers)
				.arg(vertex_arrays)
				.arg(textures)
				.arg(framebuffers)
				.arg(renderbuffers)
				.arg(programs);
		}
	};

	GlObjects count_gl_objects() {
		GlObjects count;
		for (GLuint name = 1; name < (1u << 17); ++name) {
			count.buffers += glIsBuffer(name) == GL_TRUE;
			count.vertex_arrays += glIsVertexArray(name) == GL_TRUE;
			count.textures += glIsTexture(name) == GL_TRUE;
			count.framebuffers += glIsFramebuffer(name) == GL_TRUE;
			count.renderbuffers += glIsRenderbuffer(name) == GL_TRUE;
			count.programs += glIsProgram(name) == GL_TRUE;
		}
		return count;
	}

	/// One round of fx-repeat: loads the model and builds, draws and ends instances and meshes in every way there is. Returns what went
	/// wrong. With `held` the GL objects are counted while one mesh lives.
	QString repeat_round(const fs::path& path, const Scene& scene, const double t, const int round, GlObjects* held) {
		const auto loaded = load_browser_model(path);
		if (!loaded) {
			return QString::fromStdString(loaded.error());
		}
		const std::shared_ptr<mdx::MDX>& model = loaded->mdx;
		{
			vfx::EffectMeshes meshes; // way out 1: whatever is left goes with the owner
			std::vector<vfx::EffectInstance> effects;
			for (std::uint32_t id = 1; id <= 3; ++id) {
				vfx::Effect effect = default_effect();
				effect.id = id;
				auto instance = effect_at(model, scene, effect, { t });
				if (!instance) {
					return QString::fromStdString(instance.error());
				}
				effects.push_back(std::move(*instance));
			}
			const auto mesh = meshes.get(model, loaded->textures);
			if (!mesh) {
				return QString::fromStdString(mesh.error());
			}
			const auto again = meshes.get(model, loaded->textures);
			if (!again || *again != *mesh || meshes.size() != 1) {
				return "a second get of one model built another mesh";
			}
			for (const vfx::EffectInstance& effect : effects) {
				(void)draw_picture(scene, **mesh, effect, all_passes);
			}
			if (held) {
				*held = count_gl_objects();
			}
			vfx::Effect moved = effects[0].effect();
			moved.offset_x = 10.f;
			effects[0].set_effect(moved); // starts again: the pools are replaced
			effects[0].seek(t);
			effects.erase(effects.begin() + 1); // removed from a composition
			auto replacement = effect_at(model, scene, default_effect(), { t / 2.0 });
			if (!replacement) {
				return QString::fromStdString(replacement.error());
			}
			effects[0] = std::move(*replacement); // replaced in place

			meshes.release(model.get()); // way out 2: one model released
			if (meshes.size() != 0) {
				return "release left the mesh";
			}
			const auto rebuilt = meshes.get(model, loaded->textures);
			if (!rebuilt) {
				return QString::fromStdString(rebuilt.error());
			}
			(void)draw_picture(scene, **rebuilt, effects[0], all_passes);
			if (round % 2 == 0) {
				meshes.clear(); // way out 3: all released; odd rounds leave it to the owner
			}

			// A model the effects refuse, whose mesh also fails to build after its buffers exist (a replaceable id with no texture).
			auto broken = std::make_shared<mdx::MDX>(*model);
			mdx::Texture texture {};
			texture.replaceable_id = 9999;
			broken->textures.push_back(texture);
			if (vfx::EffectInstance::create(broken, default_effect())) {
				return "a model with an unknown replaceable id was not refused";
			}
			if (meshes.get(broken, loaded->textures)) {
				return "a model with an unknown replaceable id built a mesh";
			}
		}
		// A load that fails
		const vfx::ModelRef missing { vfx::Source::pack, utf8_from_path(path.parent_path() / "no such pack.wmpack" / "none.mdx") };
		if (vfx::load_effect_model(missing)) {
			return "a missing pack loaded";
		}
		return {};
	}

	/// The camera fx-folder pictures a model with: the Game view framing its first sequence's box, else the model's.
	vfx::DrawCamera framing_camera(const mdx::MDX& model) {
		const ViewAngles angles = preview_view_angles(PreviewViewKind::game);
		const PreviewBounds whole { model.extent.minimum, model.extent.maximum };
		const PreviewBounds bounds = model.sequences.empty()
			? choose_bounds({ whole })
			: choose_bounds({ { model.sequences[0].extent.minimum, model.sequences[0].extent.maximum }, whole });
		const PreviewFraming framing = frame_preview(bounds, view_basis(angles.horizontal, angles.vertical), 1.f, false, false);
		ModelEditorCamera camera;
		camera.horizontal_angle = angles.horizontal;
		camera.vertical_angle = angles.vertical;
		camera.orthographic = true;
		camera.aspect_ratio = 1.f;
		camera.position = framing.target;
		camera.distance = framing.distance;
		camera.update(0);
		return draw_camera(camera);
	}

	QString shown(const fs::path& path) {
		return QString::fromStdWString(path.wstring());
	}

	/// fx-folder: every model below `folder` (also those inside effect packs) is loaded, made into an effect, drawn and checked.
	void check_folder(
		const fs::path& folder,
		const double t,
		const Shader& sd,
		const Shader& hd,
		const QString& progress_path,
		const QaLog& log
	) {
		// Written as it goes: the last "begin" line names the model a crash or a hang happened in.
		QFile progress(progress_path);
		const bool tracing = progress.open(QIODevice::WriteOnly | QIODevice::Text | QIODevice::Truncate);
		const auto trace = [&](const QString& line) {
			if (tracing) {
				progress.write(line.toUtf8() + '\n');
				progress.flush();
			}
		};
		const auto report = [&](const QString& kind, const QString& text) {
			log(kind, text);
			trace(kind + " " + text);
		};

		struct Item {
			fs::path path;
			bool packed;
		};
		std::vector<Item> items;
		int packs_refused = 0;
		std::error_code ec;
		for (fs::recursive_directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
			if (!it->is_regular_file(ec)) {
				continue;
			}
			const QString extension = QString::fromStdWString(it->path().extension().wstring()).toLower();
			if (extension == ".mdx" || extension == ".mdl") {
				items.push_back({ it->path(), false });
			} else if (extension == ".wmpack") {
				trace("begin pack " + shown(it->path()));
				const auto names = list_pack_models(it->path());
				if (!names) {
					++packs_refused;
					report("INFO", QString("pack refused: %1: %2 (%3)")
									   .arg(shown(it->path().filename()), QString::fromStdString(names.error().message),
										   QString::fromStdString(names.error().code)));
					continue;
				}
				for (const std::string& name : *names) {
					items.push_back({ it->path() / fs::path(std::u8string(name.begin(), name.end())), true });
				}
			}
		}
		if (ec) {
			report("FAIL", "the folder walk stopped: " + QString::fromStdString(ec.message()));
		}
		std::ranges::sort(items, {}, &Item::path);

		const Canvas canvas(384, 384);
		if (!canvas.valid()) {
			report("FAIL", "no framebuffer");
			return;
		}
		const std::unordered_set<std::string> cached = resource_manager.snapshot_keys();
		int checked = 0;
		int load_refused = 0;
		int effect_refused = 0;
		int mesh_refused = 0;
		int refused_but_draws = 0;
		std::map<char, std::array<int, 3>> tally; // pass, fail, skip
		double slowest_seek = 0.0;
		QString slowest_seek_model;
		QElapsedTimer total;
		total.start();

		for (std::size_t i = 0; i < items.size(); ++i) {
			const QString name = shown(items[i].path.lexically_relative(folder));
			trace("begin " + name);
			try {
				const auto loaded = items[i].packed
					? vfx::load_effect_model({ vfx::Source::pack, utf8_from_path(items[i].path) })
					: load_browser_model(items[i].path);
				if (!loaded) {
					++load_refused; // the Model Editor loads through the same function
					report("INFO", "load refused: " + name + ": " + QString::fromStdString(loaded.error()));
				} else {
					const auto instance = vfx::EffectInstance::create(loaded->mdx, default_effect());
					vfx::EffectMeshes meshes;
					const auto mesh = meshes.get(loaded->mdx, loaded->textures);
					if (!instance) {
						++effect_refused;
						refused_but_draws += mesh.has_value();
						report(mesh ? "FAIL" : "INFO",
							QString("effect refused%1: %2: %3")
								.arg(mesh ? " although the Model Editor draws it" : "", name, QString::fromStdString(instance.error())));
					} else if (!mesh) {
						++mesh_refused;
						report("INFO", "mesh refused (the Model Editor cannot show it either): " + name + ": "
										   + QString::fromStdString(mesh.error()));
					} else {
						const Scene scene { canvas, sd, hd, framing_camera(*loaded->mdx) };
						const Battery battery = run_battery(loaded->mdx, **mesh, scene, t);
						++checked;
						for (const CheckResult& check : battery.results) {
							const bool failed = std::string_view(check.kind) == "FAIL";
							++tally[check.id][failed ? 1 : std::string_view(check.kind) == "PASS" ? 0 : 2];
							if (failed) {
								report("FAIL", QString("%1: %2) %3").arg(name).arg(QChar(check.id)).arg(check.text));
							}
						}
						if (battery.seek_600_ms > slowest_seek) {
							slowest_seek = battery.seek_600_ms;
							slowest_seek_model = name;
						}
					}
				}
			} catch (const std::exception& e) {
				report("FAIL", name + ": exception: " + QString::fromStdString(e.what()));
			}
			// The mesh is gone: its textures are held by the cache alone.
			resource_manager.evict_unused_since(cached);
			if ((i + 1) % 100 == 0 || i + 1 == items.size()) {
				report("INFO", QString("%1 of %2 models, %3 s, private %4 MB, %5 cached resources")
								   .arg(i + 1)
								   .arg(items.size())
								   .arg(total.elapsed() / 1000)
								   .arg(BrowseModelsDialog::qa_working_set_mb(true), 0, 'f', 1)
								   .arg(resource_manager.snapshot_keys().size()));
			}
		}

		for (const auto& [id, counts] : tally) {
			report("INFO", QString("check %1): %2 pass, %3 fail, %4 skip").arg(QChar(id)).arg(counts[0]).arg(counts[1]).arg(counts[2]));
		}
		report("INFO", QString("slowest seek to 600 s: %1 ms (%2)").arg(slowest_seek, 0, 'f', 1).arg(slowest_seek_model));
		report(refused_but_draws == 0 ? "PASS" : "FAIL",
			QString("%1 models: %2 checked, %3 refused at load, %4 refused as effects (%5 of them drawable), %6 without a mesh, "
					"%7 packs refused")
				.arg(items.size())
				.arg(checked)
				.arg(load_refused)
				.arg(effect_refused)
				.arg(refused_but_draws)
				.arg(mesh_refused)
				.arg(packs_refused));
	}
} // namespace

void ModelEditor::qa_vfx_step(
	const QString& command,
	const QString& argument,
	const std::function<void(const QString&, const QString&)>& log,
	const std::function<QString(const QString&)>& png_path
) {
	if (!active->mesh || !active->shader_sd || !active->shader_hd) {
		log("FAIL", "nothing is shown (wait first)");
		return;
	}
	(void)active->grabFramebuffer(); // the camera as this view draws it
	active->makeCurrent();
	const GlStateGuard state;
	const Shader& sd = *active->shader_sd;
	const Shader& hd = *active->shader_hd;
	const int width = std::max(1, static_cast<int>(active->width() * active->devicePixelRatioF()));
	const int height = std::max(1, static_cast<int>(active->height() * active->devicePixelRatioF()));

	try {
		if (command == "fx-view") {
			const auto request = parse_view(argument);
			if (!request) {
				log("FAIL", request.error());
				return;
			}
			const QString path = png_path(request->png);
			if (path.isEmpty()) {
				return;
			}
			const Canvas canvas(width, height);
			if (!canvas.valid()) {
				log("FAIL", "no framebuffer");
				return;
			}
			const Scene scene { canvas, sd, hd, draw_camera(active->camera) };
			take_gl_error();
			QElapsedTimer timer;
			timer.start();
			auto effect = effect_at(active->mdx, scene, request->effect, { request->time });
			const double milliseconds = static_cast<double>(timer.nsecsElapsed()) / 1e6;
			if (!effect) {
				log("FAIL", QString::fromStdString(effect.error()));
				return;
			}
			const std::size_t mesh_pixels = draw_picture(scene, *active->mesh, *effect, mesh_passes).drawn();
			const std::size_t particle_pixels = draw_picture(scene, *active->mesh, *effect, particle_passes).drawn();
			const Picture picture = draw_picture(scene, *active->mesh, *effect, all_passes);
			const int sequence = effect->skeleton().sequence_index;
			const bool named = sequence >= 0 && static_cast<std::size_t>(sequence) < active->mdx->sequences.size();
			log("INFO", QString("phase %1, sequence %2 '%3'%4")
							.arg(phase_name(effect->phase()))
							.arg(sequence)
							.arg(named ? QString::fromStdString(active->mdx->sequences[sequence].name) : QString())
							.arg(effect->timing().missing_animation ? " (the named animation is missing)" : ""));
			log("INFO", QString("%1 mesh pixels, %2 particle pixels, %3 live particles, picture %4x%5 hash %6")
							.arg(mesh_pixels)
							.arg(particle_pixels)
							.arg(effect->alive_particles())
							.arg(picture.width)
							.arg(picture.height)
							.arg(picture.hash(), 16, 16, QChar('0')));
			log("INFO", QString("%1 full and %2 emitter-only steps, %3 resets, %4 ms")
							.arg(effect->stats().full_steps)
							.arg(effect->stats().emitter_steps)
							.arg(effect->stats().resets)
							.arg(milliseconds, 0, 'f', 1));
			if (effect->alive_particles() > 0) {
				glm::vec3 low(std::numeric_limits<float>::max());
				glm::vec3 high(std::numeric_limits<float>::lowest());
				for (const glm::vec3& position : particle_positions(effect->skeleton())) {
					low = glm::min(low, position);
					high = glm::max(high, position);
				}
				log("INFO", QString("particles in the world: x %1..%2, y %3..%4, z %5..%6")
								.arg(low.x, 0, 'f', 1)
								.arg(high.x, 0, 'f', 1)
								.arg(low.y, 0, 'f', 1)
								.arg(high.y, 0, 'f', 1)
								.arg(low.z, 0, 'f', 1)
								.arg(high.z, 0, 'f', 1));
			}
			const GLenum error = take_gl_error();
			log(error == GL_NO_ERROR ? "PASS" : "FAIL", QString("GL error 0x%1").arg(error, 4, 16, QChar('0')));
			log(picture.save(path) ? "PASS" : "FAIL", "picture saved");
		} else if (command == "fx-check") {
			bool number = false;
			const double t = argument.toDouble(&number);
			if (!number || !(t >= 0.0)) {
				log("FAIL", "needs a time in seconds");
				return;
			}
			const Canvas canvas(width, height);
			if (!canvas.valid()) {
				log("FAIL", "no framebuffer");
				return;
			}
			const Scene scene { canvas, sd, hd, draw_camera(active->camera) };
			for (const CheckResult& check : run_battery(active->mdx, *active->mesh, scene, t).results) {
				log(check.kind, QString("%1) %2").arg(QChar(check.id)).arg(check.text));
			}
		} else if (command == "fx-repeat") {
			bool number = false;
			const int rounds = argument.section(',', 0, 0).toInt(&number);
			if (!number || rounds < 10 || rounds > 10'000) {
				log("FAIL", "needs <10 to 10000 rounds>[,<model>]");
				return;
			}
			// A model other than the shown one has textures nothing else holds, so they are loaded and released every round too.
			const QString other = argument.section(',', 1);
			const fs::path path = fs::path((other.isEmpty() ? shown_model_path() : other).toStdWString());
			const Canvas canvas(256, 256);
			if (!canvas.valid()) {
				log("FAIL", "no framebuffer");
				return;
			}
			const Scene scene { canvas, sd, hd, draw_camera(active->camera) };
			const std::unordered_set<std::string> cached = resource_manager.snapshot_keys();
			const int warm_up = std::min(20, rounds / 5);
			take_gl_error();
			const GlObjects before = count_gl_objects();
			GlObjects held;
			GlObjects warm;
			double warm_private = 0.0;
			std::size_t warm_resources = 0;
			const auto sample = [&](const QString& when, const GlObjects& objects) {
				log("INFO", QString("%1: working set %2 MB, private %3 MB, %4 cached resources, %5")
								.arg(when)
								.arg(BrowseModelsDialog::qa_working_set_mb(false), 0, 'f', 1)
								.arg(BrowseModelsDialog::qa_working_set_mb(true), 0, 'f', 1)
								.arg(resource_manager.snapshot_keys().size())
								.arg(objects.text()));
			};
			sample("before", before);
			for (int round = 0; round < rounds; ++round) {
				const QString problem = repeat_round(path, scene, 1.0, round, round == 0 ? &held : nullptr);
				resource_manager.evict_unused_since(cached);
				if (!problem.isEmpty()) {
					log("FAIL", QString("round %1: %2").arg(round).arg(problem));
					return;
				}
				if (round == 0) {
					sample("one mesh held", held);
				}
				const bool warmed = round + 1 == warm_up;
				if (warmed || (round + 1) % std::max(1, rounds / 10) == 0 || round + 1 == rounds) {
					glFinish();
					const GlObjects objects = count_gl_objects();
					sample(QString("after round %1%2").arg(round + 1).arg(warmed ? " (warm-up)" : ""), objects);
					if (warmed) {
						warm = objects;
						warm_private = BrowseModelsDialog::qa_working_set_mb(true);
						warm_resources = resource_manager.snapshot_keys().size();
					}
				}
			}
			const GlObjects end = count_gl_objects();
			const double growth = BrowseModelsDialog::qa_working_set_mb(true) - warm_private;
			const std::size_t resources = resource_manager.snapshot_keys().size();
			// Without this the counts could stay equal because they count nothing.
			log(held.buffers >= end.buffers + 8 && held.vertex_arrays >= end.vertex_arrays + 2 ? "PASS" : "FAIL",
				QString("the counts see a held mesh: %1 more buffers, %2 more vertex arrays, %3 more textures")
					.arg(held.buffers - end.buffers)
					.arg(held.vertex_arrays - end.vertex_arrays)
					.arg(held.textures - end.textures));
			log(end == warm && end == before ? "PASS" : "FAIL", "GL objects at the end equal those before and after the warm-up");
			log(resources == warm_resources ? "PASS" : "FAIL",
				QString("cached resources %1 after the warm-up, %2 at the end").arg(warm_resources).arg(resources));
			log(growth < 32.0 ? "PASS" : "FAIL",
				QString("private memory grew %1 MB over the %2 rounds after the warm-up (limit 32)")
					.arg(growth, 0, 'f', 1)
					.arg(rounds - warm_up));
			const GLenum error = take_gl_error();
			log(error == GL_NO_ERROR ? "PASS" : "FAIL", QString("GL error 0x%1").arg(error, 4, 16, QChar('0')));
		} else if (command == "fx-folder") {
			const qsizetype comma = argument.lastIndexOf(",t=");
			bool number = true;
			const double t = comma < 0 ? 1.0 : argument.mid(comma + 3).toDouble(&number);
			const fs::path folder((comma < 0 ? argument : argument.left(comma)).toStdWString());
			std::error_code ec;
			if (!number || !(t >= 0.0) || !folder.is_absolute() || !fs::is_directory(folder, ec)) {
				log("FAIL", "needs <absolute folder>[,t=<seconds>]");
				return;
			}
			check_folder(folder, t, sd, hd, qa_out + ".progress", log);
		} else {
			log("FAIL", "unknown step");
		}
	} catch (const std::exception& e) {
		log("FAIL", QString("exception: %1").arg(QString::fromStdString(e.what())));
	}
}
