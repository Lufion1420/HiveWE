// The --qa-map-instances hook, see map_instances_qa.h.

#include <glad/glad.h>

#include <QApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QImage>
#include <QStringList>
#include <QTimer>
#include <QWidget>

#define NOMINMAX
#include <windows.h>
#include <psapi.h>

#include "glwidget.h"
#include "map_instances_qa.h"

import std;
import Camera;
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

		camera.horizontal_angle = glm::radians(yaw_degrees);
		camera.vertical_angle = glm::radians(pitch_degrees);
		camera.position = (minimum + maximum) * 0.5f;
		camera.distance = (radius + half) * 2.1f;
		camera.aspect_ratio = 1.f;
		camera.update(0.0);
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
