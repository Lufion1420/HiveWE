// The --qa-map-instances hook, see map_instances_qa.h.

#include <glad/glad.h>

#include <QApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QImage>
#include <QStringList>
#include <QThread>
#include <QTimer>
#include <QWidget>

#define NOMINMAX
#include <windows.h>
#include <psapi.h>

#include "glwidget.h"
#include "map_instances_qa.h"
#include "map_instances_qa_brush.h"

import std;
import Camera;
import Doodad;
import Doodads;
import Globals;
import MapGlobal;
import MDX;
import ResourceManager;
import SkeletalModelInstance;
import SkinnedMesh;
import <glm/glm.hpp>;
import <glm/gtc/quaternion.hpp>;

namespace {
	constexpr int picture_size = 900;
	/// The scale of a placed object on the map: model units to terrain tiles.
	constexpr float map_scale = 1.f / 128.f;

	double median(std::vector<double> values) {
		if (values.empty()) {
			return 0.0;
		}
		std::ranges::sort(values);
		return values[values.size() / 2];
	}

	double private_mb() {
		PROCESS_MEMORY_COUNTERS_EX counters {};
		GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters), sizeof(counters));
		return static_cast<double>(counters.PrivateUsage) / (1024.0 * 1024.0);
	}

	std::shared_ptr<SkinnedMesh> load_mesh(const QString& path) {
		auto mesh = resource_manager.load<SkinnedMesh>(path.toStdString(), "", std::nullopt);
		if (!mesh) {
			throw std::runtime_error(mesh.error());
		}
		if (!(*mesh)->has_mesh || (*mesh)->mdx->sequences.empty()) {
			throw std::runtime_error("the model has no mesh or no sequence");
		}
		return *mesh;
	}

	/// `count` instances on a square grid around the origin, the camera looking at all of them.
	std::vector<SkeletalModelInstance> place(
		const SkinnedMesh& mesh,
		const int sequence,
		const int ms,
		const int count,
		const int step,
		const float yaw_degrees,
		const float pitch_degrees
	) {
		const int sequence_index = std::clamp(sequence, 0, static_cast<int>(mesh.mdx->sequences.size()) - 1);
		const mdx::Sequence& chosen = mesh.mdx->sequences[sequence_index];
		const glm::vec3 minimum = chosen.extent.minimum * map_scale;
		const glm::vec3 maximum = chosen.extent.maximum * map_scale;
		const float radius = std::max(glm::length(maximum - minimum) * 0.5f, 0.25f);
		const int columns = std::max(1, static_cast<int>(std::ceil(std::sqrt(static_cast<double>(count)))));
		const float spacing = radius * 1.8f;
		const float half = spacing * static_cast<float>(columns - 1) * 0.5f;

		// Before the instances are posed: camera-facing nodes turn to the camera as it is during update().
		camera.horizontal_angle = glm::radians(yaw_degrees);
		camera.vertical_angle = glm::radians(pitch_degrees);
		camera.position = (minimum + maximum) * 0.5f;
		camera.distance = (radius + half) * 2.1f;
		camera.aspect_ratio = 1.f;
		camera.update(0.0);

		std::vector<SkeletalModelInstance> instances;
		instances.reserve(count);
		for (int i = 0; i < count; ++i) {
			SkeletalModelInstance& instance = instances.emplace_back(mesh.mdx);
			instance.set_sequence(sequence_index);
			instance.update_location(
				glm::vec3(static_cast<float>(i % columns) * spacing - half, half - static_cast<float>(i / columns) * spacing, 0.f),
				0.f,
				glm::vec3(map_scale)
			);
			const int time = ms + i * step;
			instance.global_time_ms = time;
			const int length = std::max(0, static_cast<int>(chosen.end_frame) - static_cast<int>(chosen.start_frame));
			instance.current_frame = static_cast<int>(chosen.start_frame) + std::clamp(time, 0, length);
			instance.update(0.0, false);
		}
		return instances;
	}

	void draw(SkinnedMesh& mesh, const std::vector<SkeletalModelInstance>& instances) {
		glViewport(0, 0, picture_size, picture_size);
		glEnable(GL_DEPTH_TEST);
		glEnable(GL_CULL_FACE);
		glDepthFunc(GL_LEQUAL);
		glDepthMask(true);
		glEnable(GL_BLEND);
		glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
		glClearColor(0.18f, 0.18f, 0.18f, 1.f);
		glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
		for (const SkeletalModelInstance& instance : instances) {
			map->render_manager.queue_render(mesh, instance, glm::vec3(1.f), 0);
		}
		map->render_manager.render(false, glm::normalize(glm::vec3(1.f, 1.f, -3.f)));
		map->render_manager.render_particles();
	}

	struct Framebuffer {
		GLuint fbo = 0;
		GLuint color = 0;
		GLuint depth = 0;

		Framebuffer() {
			glCreateFramebuffers(1, &fbo);
			glCreateRenderbuffers(1, &color);
			glNamedRenderbufferStorage(color, GL_RGBA8, picture_size, picture_size);
			glNamedFramebufferRenderbuffer(fbo, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, color);
			glCreateRenderbuffers(1, &depth);
			glNamedRenderbufferStorage(depth, GL_DEPTH24_STENCIL8, picture_size, picture_size);
			glNamedFramebufferRenderbuffer(fbo, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, depth);
		}

		~Framebuffer() {
			glDeleteRenderbuffers(1, &color);
			glDeleteRenderbuffers(1, &depth);
			glDeleteFramebuffers(1, &fbo);
		}

		Framebuffer(const Framebuffer&) = delete;
		Framebuffer& operator=(const Framebuffer&) = delete;

		void save(const QString& path) const {
			QImage image(picture_size, picture_size, QImage::Format_RGBX8888);
			glReadPixels(0, 0, picture_size, picture_size, GL_RGBA, GL_UNSIGNED_BYTE, image.bits());
			if (!image.flipped(Qt::Vertical).save(path)) {
				throw std::runtime_error("could not write " + path.toStdString());
			}
		}
	};

	/// Draws the map viewport again and again for `ms`: an offscreen viewport has no repaint loop of its own.
	void pump(GLWidget& viewport, const int ms) {
		QElapsedTimer timer;
		timer.start();
		while (timer.elapsed() < ms) {
			viewport.grabFramebuffer();
			QThread::msleep(15);
		}
	}

	int differing_pixels(const QImage& a, const QImage& b) {
		int count = 0;
		for (int y = 0; y < std::min(a.height(), b.height()); ++y) {
			for (int x = 0; x < std::min(a.width(), b.width()); ++x) {
				const QRgb p = a.pixel(x, y);
				const QRgb q = b.pixel(x, y);
				count += std::abs(qRed(p) - qRed(q)) + std::abs(qGreen(p) - qGreen(q)) + std::abs(qBlue(p) - qBlue(q)) > 12;
			}
		}
		return count;
	}

	/// A doodad (not a destructible) that adds nothing of its own to the picture: no click helper, no pathing, default scale 1.
	std::string plain_doodad_id() {
		for (std::size_t row = 0; row < doodads_slk.index_to_row.size(); ++row) {
			const std::string& id = doodads_slk.index_to_row.at(row);
			if (!doodads_slk.data<bool>("useclickhelper", id) && doodads_slk.data<std::string_view>("pathtex", id).size() <= 1
				&& doodads_slk.data<float>("defscale", id) == 1.f) {
				return id;
			}
		}
		throw std::runtime_error("no plain doodad in the doodad table");
	}

	/// The `particles` command: see map_instances_qa.h. Objects are added to the open map in memory and removed again.
	QString run_particles(GLWidget& viewport, const QStringList& fields, const QDir& out) {
		const QString name = fields.value(1);
		const int count = std::clamp(fields.value(2).toInt(), 1, 5000);
		const int first_ms = std::clamp(fields.value(3).toInt(), 100, 20'000);
		const int second_ms = std::clamp(fields.value(4).toInt(), first_ms + 100, 40'000);
		const QStringList models = fields.mid(5);
		if (name.isEmpty() || QFileInfo(name).fileName() != name || models.isEmpty()) {
			throw std::runtime_error("particles needs a plain name and at least one model");
		}

		const QStringList known_kinds = { "destructible", "unit", "unitbrush", "doodadbrush", "selected" };
		std::vector<QString> kinds;
		std::vector<std::shared_ptr<SkinnedMesh>> meshes;
		viewport.makeCurrent();
		for (const QString& entry : models) {
			// A drive letter holds no '=', so the first one ends the kind.
			const qsizetype split = entry.indexOf('=');
			const QString kind = split < 0 ? QString("destructible") : entry.left(split);
			const QString path = entry.mid(split + 1);
			if (!known_kinds.contains(kind)) {
				throw std::runtime_error("unknown kind of object");
			}
			kinds.push_back(kind);
			auto mesh = resource_manager.load<SkinnedMesh>(path.toStdString(), "", std::nullopt);
			if (!mesh) {
				throw std::runtime_error(mesh.error());
			}
			meshes.push_back(*mesh);
		}

		const auto capture = [&](const QString& suffix) {
			const QImage image = viewport.grabFramebuffer().convertToFormat(QImage::Format_RGB32);
			if (!image.save(out.filePath(name + suffix))) {
				throw std::runtime_error("could not write a picture");
			}
			return image;
		};

		const auto has = [&](const char* kind) {
			return std::ranges::contains(kinds, QString(kind));
		};
		const int brushes = static_cast<int>(std::ranges::count(kinds, QString("unitbrush")) + std::ranges::count(kinds, QString("doodadbrush")));
		if (brushes > 1 || (brushes == 1 && has("selected"))) {
			throw std::runtime_error("the map has one brush: at most one unitbrush or doodadbrush, and not with selected");
		}

		// Water and units animate by themselves, which would count as changed pixels.
		const bool saved_water = map->render_water;
		const bool saved_units = map->render_units;
		map->render_water = false;
		map->render_units = has("unit");
		// The map's own units and items are taken off meanwhile, for the same reason.
		decltype(map->units.units) own_units;
		decltype(map->units.items) own_items;
		if (has("unit")) {
			own_units.swap(map->units.units);
			own_items.swap(map->units.items);
		}
		camera.horizontal_angle = 0.f;
		camera.vertical_angle = glm::radians(-35.f);
		camera.distance = 22.f;

		QaMapBrush brush;
		pump(viewport, 300);
		const QImage before = capture("-before.png");
		pump(viewport, 300);
		const int still = differing_pixels(before, viewport.grabFramebuffer().convertToFormat(QImage::Format_RGB32));

		const std::size_t old_size = map->doodads.doodads.size();
		const int columns = std::max(1, static_cast<int>(std::ceil(std::sqrt(static_cast<double>(count)))));
		const float spacing = std::min(4.f, 24.f / static_cast<float>(columns));
		std::vector<std::size_t> selected;
		QStringList radii;
		viewport.makeCurrent();
		for (std::size_t m = 0; m < meshes.size(); ++m) {
			const QString& kind = kinds[m];
			const float entry_x = camera.position.x + (static_cast<float>(m) - static_cast<float>(meshes.size() - 1) * 0.5f) * 8.f;
			if (kind == "unitbrush" || kind == "doodadbrush") {
				input_handler.mouse_world = glm::vec3(entry_x, camera.position.y, 0.f);
				if (kind == "unitbrush") {
					brush.unit_preview(models[m].mid(models[m].indexOf('=') + 1).toStdString());
				} else {
					brush.doodad_preview(plain_doodad_id(), models[m].mid(models[m].indexOf('=') + 1).toStdString());
				}
				continue;
			}
			for (int i = 0; i < count; ++i) {
				const float x = entry_x + (static_cast<float>(i % columns) - static_cast<float>(columns - 1) * 0.5f) * spacing;
				const float y = camera.position.y + (static_cast<float>(i / columns) - static_cast<float>(columns - 1) * 0.5f) * spacing;
				if (kind == "unit") {
					Unit& unit = map->units.add_unit("hfoo", glm::vec3(x, y, map->terrain.interpolated_height(x, y, false)));
					unit.mesh = meshes[m];
					unit.skeleton = SkeletalModelInstance(meshes[m]->mdx);
					unit.update();
					continue;
				}
				// LTlt is a destructible.
				const std::string id = kind == "selected" ? plain_doodad_id() : "LTlt";
				const float z = map->terrain.interpolated_height(x, y, false);
				Doodad& doodad = map->doodads.add_doodad(id, 0, glm::vec3(x, y, z), map->terrain);
				doodad.mesh = meshes[m];
				doodad.skeleton = SkeletalModelInstance(meshes[m]->mdx);
				doodad.update(map->terrain);
				if (kind == "selected") {
					selected.push_back(map->doodads.doodads.size() - 1);
				}
			}
			if (kind == "selected") {
				radii << QString("selection radius %1, bounds radius %2")
							 .arg(meshes[m]->selection_radius(0))
							 .arg(meshes[m]->mdx->sequences.front().extent.bounds_radius);
			}
		}
		// Only now: adding doodads moves them.
		if (!selected.empty()) {
			brush.select(selected);
		}

		pump(viewport, first_ms);
		const QImage first = capture("-t1.png");
		pump(viewport, second_ms - first_ms);
		const QImage second = capture("-t2.png");

		std::size_t alive = 0;
		for (std::size_t i = old_size; i < map->doodads.doodads.size(); ++i) {
			for (const auto& pool : map->doodads.doodads[i].skeleton.particles.pools) {
				alive += pool.alive_count;
			}
		}
		// The particles of a brush preview are the brush's own, so only the pixels show them.
		if (has("unit")) {
			for (const auto& unit : map->units.units) {
				for (const auto& pool : unit.skeleton.particles.pools) {
					alive += pool.alive_count;
				}
			}
		}

		const auto frame_ms = [&]() {
			std::vector<double> times;
			for (int i = 0; i < 30; ++i) {
				QElapsedTimer timer;
				timer.start();
				viewport.grabFramebuffer();
				times.push_back(timer.nsecsElapsed() / 1'000'000.0);
			}
			return median(times);
		};
		const double with_models = frame_ms();
		brush.clear();
		map->doodads.doodads.erase(map->doodads.doodads.begin() + old_size, map->doodads.doodads.end());
		if (has("unit")) {
			own_units.swap(map->units.units);
			own_items.swap(map->units.items);
		}
		const double without_models = frame_ms();
		map->render_water = saved_water;
		map->render_units = saved_units;

		const int appeared = differing_pixels(before, first);
		const int changed = differing_pixels(first, second);
		const QString result = QString(
								   "particles %1: %2 x %3 model(s), %4 live placed particles, pixels: unchanged scene %5, appeared %6, changed %7; "
								   "median frame %8 ms with, %9 ms without"
		)
								   .arg(name)
								   .arg(count)
								   .arg(models.size())
								   .arg(alive)
								   .arg(still)
								   .arg(appeared)
								   .arg(changed)
								   .arg(with_models, 0, 'f', 2)
								   .arg(without_models, 0, 'f', 2);
		const QString full = radii.isEmpty() ? result : result + "; " + radii.join("; ");
		if ((alive == 0 && brushes == 0) || appeared <= 2 * still + 50 || changed <= 2 * still + 50) {
			throw std::runtime_error(full.toStdString());
		}
		return full;
	}

	/// Runs one spec line and returns the text of its log line.
	QString run_line(GLWidget& viewport, const QStringList& fields, const QDir& out) {
		const auto number = [&](const int index, const double fallback) {
			return index < fields.size() ? fields[index].toDouble() : fallback;
		};
		const auto picture = [&](const int index) {
			const QString name = fields.value(index);
			if (!name.endsWith(".png") || QFileInfo(name).fileName() != name) {
				throw std::runtime_error("a picture needs a plain .png name");
			}
			return out.filePath(name);
		};
		const QString command = fields.value(0);

		if (command == "viewport") {
			const QString path = picture(1);
			std::vector<double> times;
			QImage image;
			for (int i = 0; i < std::max(1, static_cast<int>(number(2, 100))); ++i) {
				QElapsedTimer timer;
				timer.start();
				image = viewport.grabFramebuffer();
				times.push_back(timer.nsecsElapsed() / 1'000'000.0);
			}
			if (!image.save(path)) {
				throw std::runtime_error("could not write " + path.toStdString());
			}
			return QString("viewport %1 frames, median %2 ms").arg(times.size()).arg(median(times), 0, 'f', 3);
		}

		if (command == "particles") {
			return run_particles(viewport, fields, out);
		}

		if (command == "facing") {
			viewport.makeCurrent();
			const auto mesh = load_mesh(fields.value(1));
			auto instances = place(
				*mesh,
				static_cast<int>(number(2, 0)),
				static_cast<int>(number(3, 0)),
				1,
				0,
				static_cast<float>(number(4, -90)),
				static_cast<float>(number(5, -56))
			);
			// Placed as a turned object on the map is, so the object's rotation takes part.
			SkeletalModelInstance& instance = instances.front();
			instance.update_map_location(glm::vec3(0.f), glm::radians(37.f), glm::vec3(map_scale));
			instance.update(0.0, false);

			int checked = 0;
			int skipped = 0;
			float minimum = 1.f;
			for (std::size_t i = 0; i < instance.render_nodes.size(); ++i) {
				const mdx::Node* node = instance.render_nodes[i].node;
				if (!node || billboard_mode(node->flags) == BillboardMode::none) {
					continue;
				}
				if (const std::optional<float> facing = instance.billboard_facing(i)) {
					++checked;
					minimum = std::min(minimum, *facing);
				} else {
					++skipped;
				}
			}
			const QString result = QString("facing %1: %2 camera-facing nodes checked, %3 not measurable, minimum facing %4")
									   .arg(fields.value(1))
									   .arg(checked)
									   .arg(skipped)
									   .arg(minimum, 0, 'f', 6);
			// Written so that a NaN fails too.
			if (checked == 0 || !(minimum >= 0.999f)) {
				throw std::runtime_error(result.toStdString());
			}
			return result;
		}

		viewport.makeCurrent();
		const Framebuffer framebuffer;
		glBindFramebuffer(GL_FRAMEBUFFER, framebuffer.fbo);

		if (command == "shot") {
			const auto mesh = load_mesh(fields.value(2));
			const auto instances = place(
				*mesh,
				static_cast<int>(number(3, 0)),
				static_cast<int>(number(4, 0)),
				std::clamp(static_cast<int>(number(5, 1)), 1, 4096),
				static_cast<int>(number(6, 0)),
				static_cast<float>(number(7, -90)),
				static_cast<float>(number(8, -56))
			);
			draw(*mesh, instances);
			framebuffer.save(picture(1));
			return QString("shot %1 of %2").arg(fields.value(1), fields.value(2));
		}

		if (command == "bench") {
			const auto mesh = load_mesh(fields.value(1));
			const int count = std::clamp(static_cast<int>(number(2, 1000)), 1, 100'000);
			const int frames = std::max(1, static_cast<int>(number(3, 100)));
			const auto instances = place(*mesh, 0, 100, count, 7, -90.f, -56.f);
			std::vector<double> cpu;
			std::vector<double> total;
			for (int i = 0; i < frames; ++i) {
				glFinish();
				QElapsedTimer timer;
				timer.start();
				draw(*mesh, instances);
				cpu.push_back(timer.nsecsElapsed() / 1'000'000.0);
				glFinish();
				total.push_back(timer.nsecsElapsed() / 1'000'000.0);
			}
			return QString("bench %1 x %2: cpu %3 ms, with glFinish %4 ms (median of %5)")
				.arg(fields.value(1))
				.arg(count)
				.arg(median(cpu), 0, 'f', 3)
				.arg(median(total), 0, 'f', 3)
				.arg(frames);
		}

		if (command == "cycles") {
			const QString path = fields.value(1);
			const int cycles = std::clamp(static_cast<int>(number(2, 20)), 1, 1000);
			const int warm_up = std::min(5, cycles / 2);
			double start = 0.0;
			for (int i = 0; i < cycles; ++i) {
				if (i == warm_up) {
					glFinish();
					start = private_mb();
				}
				// Not through the resource manager, so the mesh is destroyed at the end of each round.
				const auto mesh = std::make_shared<SkinnedMesh>(path.toStdString(), std::nullopt);
				const auto instances = place(*mesh, 0, 100, 4, 50, -90.f, -56.f);
				draw(*mesh, instances);
			}
			glFinish();
			return QString("cycles %1 x %2: private memory %3 MB after %4 rounds, %5 MB at the end")
				.arg(path)
				.arg(cycles)
				.arg(start, 0, 'f', 1)
				.arg(warm_up)
				.arg(private_mb(), 0, 'f', 1);
		}

		throw std::runtime_error("unknown command");
	}
}

void run_map_instances_qa(QWidget& window, const QString& spec_file, const QString& log_file) {
	// From the event loop, after the viewport has drawn the startup map, so QApplication::exit works.
	QTimer::singleShot(1500, &window, [&window, spec_file, log_file]() {
		QStringList log;
		bool all_passed = true;

		GLWidget* viewport = window.findChild<GLWidget*>();
		QFile spec(spec_file);
		if (!viewport || !spec.open(QIODevice::ReadOnly | QIODevice::Text)) {
			log << (viewport ? "FAIL the spec file cannot be read" : "FAIL no map viewport");
			all_passed = false;
		} else {
			const QDir out = QFileInfo(log_file).absoluteDir();
			const Camera saved_camera = camera;
			for (const QString& line : QString::fromUtf8(spec.readAll()).split('\n')) {
				const QString text = line.trimmed();
				if (text.isEmpty() || text.startsWith('#')) {
					continue;
				}
				try {
					const QString result = run_line(*viewport, text.split(';'), out);
					viewport->makeCurrent();
					const GLenum error = glGetError();
					all_passed = all_passed && error == GL_NO_ERROR;
					log << (error == GL_NO_ERROR ? "PASS " : "FAIL ") + result + (error == GL_NO_ERROR ? "" : QString(" (GL error %1)").arg(error));
				} catch (const std::exception& e) {
					all_passed = false;
					log << "FAIL " + text + ": " + QString::fromLocal8Bit(e.what());
				}
				camera = saved_camera;
				// Kept up to date, so a crash leaves the lines that ran.
				QFile file(log_file);
				if (file.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
					file.write(log.join('\n').toUtf8() + "\n");
				}
			}
		}

		QFile file(log_file);
		if (file.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
			file.write(log.join('\n').toUtf8() + "\nDONE\n");
		}
		QApplication::exit(all_passed ? 0 : 1);
	});
}
