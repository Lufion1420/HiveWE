// QOpenGLContext before the header: the header defines QT_NO_OPENGL, which empties qopenglcontext.h.
#include <glad/glad.h>
#include <QOpenGLContext>

#include "model_editor_glwidget.h"

#include <QTimer>

import std;
import OpenGLUtilities;
import BinaryReader;
import Hierarchy;
import MDX;
import Camera;
import ResourceManager;
import TimelineMath;

namespace fs = std::filesystem;

// 2025/07/30 These aren't in the class due to some compiler issue with modules
InputHandler my_input_handler;

ModelEditorGLWidget::ModelEditorGLWidget(
	QWidget* parent,
	std::shared_ptr<mdx::MDX> mdx,
	const bool compact_preview,
	ModelTextureSource texture_source
) :
	QOpenGLWidget(parent),
	mdx(mdx),
	compact_preview(compact_preview),
	texture_source(std::move(texture_source)) {
	if (!compact_preview) {
		makeCurrent();
	}

	setMouseTracking(true);
	setFocus();
	setFocusPolicy(Qt::WheelFocus);

	connect(this, &QOpenGLWidget::frameSwapped, [&]() { update(); });
}

ModelEditorGLWidget::~ModelEditorGLWidget() {
	if (context()) {
		disconnect(context(), &QOpenGLContext::aboutToBeDestroyed, this, &ModelEditorGLWidget::release_gl);
	}
	release_gl();
}

void ModelEditorGLWidget::release_gl() {
	if (!initialized) {
		return; // nothing was created: mesh and vao are only made in initializeGL and, after it, in set_model
	}
	makeCurrent();
	mesh.reset();
	overlay.release();
	glDeleteVertexArrays(1, &vao);
	vao = 0;
	doneCurrent();
	initialized = false;
}

void ModelEditorGLWidget::initializeGL() {
	connect(context(), &QOpenGLContext::aboutToBeDestroyed, this, &ModelEditorGLWidget::release_gl, Qt::UniqueConnection);

	glEnable(GL_DEPTH_TEST);
	glEnable(GL_CULL_FACE);
	glDepthFunc(GL_LEQUAL);
	glEnable(GL_BLEND);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

	glClearColor(0, 0, 0, 1);

	glGenVertexArrays(1, &vao);
	glBindVertexArray(vao);

	// A dock tab that is re-parented gets a new context and lands here again: build_scene keeps the chosen sequence and playhead.
	build_scene();

	shader_sd = resource_manager.load<Shader>({ "data/shaders/editable_mesh_sd.vert", "data/shaders/editable_mesh_sd.frag" }).value();
	shader_hd = resource_manager.load<Shader>({ "data/shaders/editable_mesh_hd.vert", "data/shaders/editable_mesh_hd.frag" }).value();
	if (!compact_preview) {
		overlay.create();
	}
	initialized = true;
}

void ModelEditorGLWidget::build_scene() {
	if (!mdx) {
		return;
	}

	try {
		mesh = std::make_shared<EditableMesh>(mdx, std::nullopt, texture_source);
	} catch (const std::exception& e) {
		// EditableMesh refuses skin data the renderer cannot hold (a node index past the nodes): show nothing rather than crash.
		std::println("Model Editor: cannot display the model: {}", e.what());
		mesh.reset();
		skeleton = {};
		return;
	}
	apply_geoset_mask();
	skeleton = SkeletalModelInstance(mdx);
	skeleton.freeze_globals_without_sequences = true;

	if (valid_sequence(current_sequence)) {
		skeleton.set_sequence(current_sequence);
		skeleton.current_frame = static_cast<int>(playhead);
		last_skeleton_frame = skeleton.current_frame;
	} else {
		SkeletalModelInstance::pick_preview_sequence(skeleton, *mdx);
		current_sequence = valid_sequence(skeleton.sequence_index) ? skeleton.sequence_index : -1;
		playhead = skeleton.current_frame;
		last_skeleton_frame = skeleton.current_frame;
	}

	recenter_camera();
	frame_signal_timer.start();
	emit sequence_changed(current_sequence);
	emit frame_changed(playhead);
}

void ModelEditorGLWidget::resizeGL(const int w, const int h) {
	glViewport(0, 0, w, h);
	if (h <= 0) {
		return;
	}
	camera.aspect_ratio = double(w) / h;
	camera.view_height = static_cast<float>(h);
	if (auto_framed) {
		frame_view(); // untouched since it was framed: fit the new shape
	}
	camera.update(delta);
	delta = elapsed_timer.nsecsElapsed() / 1'000'000'000.0;
}

void ModelEditorGLWidget::paintGL() {
	makeCurrent();

	delta = elapsed_timer.nsecsElapsed() / 1'000'000'000.0;
	elapsed_timer.start();

	if (!mesh || !mdx) {
		glClearColor(0.18f, 0.18f, 0.18f, 1.f);
		glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
		return;
	}

	// The playhead is owned here (a double, so slow speeds and fast frame rates do not lose time) and handed to the skeleton.
	// Global-sequence tracks follow the wall clock inside SkeletalModelInstance, so pausing or scrubbing does not freeze them
	// (a model without sequences holds them at time 0, see freeze_globals_without_sequences).
	bool wrapped = false;
	if (is_playing) {
		skeleton.global_time_ms.reset();
	}
	if (valid_sequence(current_sequence)) {
		if (is_playing) {
			const auto advanced = advance_frame(playhead, sequence_start(), sequence_end(), is_looping, playback_speed, delta);
			playhead = advanced.frame;
			wrapped = advanced.wrapped;
			if (advanced.finished) {
				is_playing = false;
				emit playing_changed(false);
				emit frame_changed(playhead);
			} else if (frame_signal_timer.elapsed() >= frame_signal_interval_ms) {
				frame_signal_timer.restart();
				emit frame_changed(playhead);
			}
		}
		// The skeleton only sees the frame we hand it, so a wrap (or a backwards scrub) is reported explicitly.
		const int new_frame = static_cast<int>(playhead);
		wrapped = wrapped || new_frame < last_skeleton_frame;
		last_skeleton_frame = new_frame;
		skeleton.current_frame = new_frame;
	}

	// The camera first: camera-facing nodes turn to this view's camera as it is drawn in this frame.
	camera.update(delta);

	skeleton.update_location(glm::vec3(0.f), glm::quat(), glm::vec3(1.f));
	skeleton.camera_basis = camera_basis_from_view(camera.view);
	skeleton.update(is_playing ? delta * playback_speed : 0.0, false, wrapped);

	glBindVertexArray(vao);
	glEnable(GL_DEPTH_TEST);
	glDepthMask(true);
	const glm::vec3 background = compact_preview ? glm::vec3(0.3f) : preview_background_color(options.background);
	glClearColor(background.r, background.g, background.b, 1.f);
	glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
	if (!compact_preview) {
		// Qt blends this widget into the window by its alpha: blended layers must not let the window colour through the background.
		glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_FALSE);
	}

	glPolygonMode(GL_FRONT_AND_BACK, wireframe ? GL_LINE : GL_FILL);

	// Opaque passes — depth test/write on, blend off (state restored per-layer inside render_opaque)
	glEnable(GL_BLEND);
	glDepthMask(true);
	glEnable(GL_DEPTH_TEST);

	shader_sd->use();
	mesh->render_opaque(false, 0, skeleton, camera.projection_view, camera.direction);
	shader_hd->use();
	mesh->render_opaque(true, 0, skeleton, camera.projection_view, camera.direction);

	if (!compact_preview) {
		glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
		overlay.draw({
			.projection_view = camera.projection_view,
			.pixel_scale = static_cast<float>(devicePixelRatioF()),
			.view = fixed_view,
			.camera_right = camera.X,
			.bounds = bounds,
			.options = options,
		});
		glBindVertexArray(vao);
		glPolygonMode(GL_FRONT_AND_BACK, wireframe ? GL_LINE : GL_FILL);
	}

	// Transparent passes — depth write off; depth test/blend func driven per-layer inside render_transparent
	glEnable(GL_BLEND);
	glDepthMask(false);

	shader_sd->use();
	mesh->render_transparent(false, 0, skeleton, camera.projection_view, camera.direction);
	shader_hd->use();
	mesh->render_transparent(true, 0, skeleton, camera.projection_view, camera.direction);

	glDepthMask(true);

	glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);

	mesh->render_particles(skeleton, camera.projection_view, camera.X, camera.Y, camera.direction);

	glEnable(GL_BLEND);
	glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);

	glBindVertexArray(0);

	glEnable(GL_DEPTH_TEST);
	glDepthFunc(GL_LEQUAL);
	glEnable(GL_BLEND);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
}

void ModelEditorGLWidget::keyPressEvent(QKeyEvent* event) {
	if (event->key() == Qt::Key_Space) {
		// Let the Model Editor window toggle playback.
		event->ignore();
		return;
	}
	my_input_handler.keys_pressed.emplace(event->key());
}

void ModelEditorGLWidget::keyReleaseEvent(QKeyEvent* event) {
	my_input_handler.keys_pressed.erase(event->key());
}

void ModelEditorGLWidget::mouseMoveEvent(QMouseEvent* event) {
	my_input_handler.mouse_move_event(event);
	const glm::vec2 diff = my_input_handler.mouse - my_input_handler.previous_mouse;
	drag_by(event->buttons(), event->modifiers(), diff.x, diff.y);
}

void ModelEditorGLWidget::mousePressEvent(QMouseEvent* event) {
	makeCurrent();

	press_button(event->button());
}

void ModelEditorGLWidget::mouseReleaseEvent(QMouseEvent* event) {
	release_button(event->button());
}

void ModelEditorGLWidget::wheelEvent(QWheelEvent* event) {
	wheel_by(event->angleDelta().y());
}

void ModelEditorGLWidget::drag_by(
	const Qt::MouseButtons buttons,
	const Qt::KeyboardModifiers modifiers,
	const float dx,
	const float dy
) {
	camera.view_height = static_cast<float>(height());
	camera_moved(camera.drag({ dx, dy }, buttons, modifiers));
}

void ModelEditorGLWidget::press_button(const Qt::MouseButton button) {
	camera.press(button);
}

void ModelEditorGLWidget::release_button(const Qt::MouseButton button) {
	camera.release(button);
}

void ModelEditorGLWidget::wheel_by(const int angle_delta) {
	camera.scroll(angle_delta);
	auto_framed = false;
}

void ModelEditorGLWidget::camera_moved(const ModelEditorCamera::Change change) {
	if (change == ModelEditorCamera::Change::none) {
		return;
	}
	auto_framed = false;
	if (change == ModelEditorCamera::Change::orbit && fixed_view) {
		fixed_view.reset();
		emit view_changed();
	}
}

void ModelEditorGLWidget::orbit_by(const float dx, const float dy) {
	camera.orbit({ dx, dy });
	camera_moved(ModelEditorCamera::Change::orbit);
}

void ModelEditorGLWidget::pan_by(const float dx, const float dy) {
	camera.view_height = static_cast<float>(height());
	camera.pan({ dx, dy });
	camera_moved(ModelEditorCamera::Change::pan);
}

void ModelEditorGLWidget::set_orbit_angles(const float horizontal, const float vertical) {
	camera.horizontal_angle = horizontal;
	camera.vertical_angle = vertical;
	camera.orthographic = false;
	camera.update(0);
	camera_moved(ModelEditorCamera::Change::orbit);
}

void ModelEditorGLWidget::set_preview_options(const PreviewOptions& new_options) {
	// Switching the arrow or figure does not move the camera; the next framing takes them into account.
	options = new_options;
	update();
}

void ModelEditorGLWidget::set_view(const PreviewViewKind view) {
	if (compact_preview) {
		return;
	}
	fixed_view = view;
	bounds = current_bounds();
	frame_view();
	emit view_changed();
	update();
}

PreviewBounds ModelEditorGLWidget::current_bounds() const {
	if (!mdx) {
		return default_preview_bounds;
	}
	const PreviewBounds model { mdx->extent.minimum, mdx->extent.maximum };
	if (!valid_sequence(current_sequence)) {
		return choose_bounds({ model });
	}
	const auto& extent = mdx->sequences[current_sequence].extent;
	return choose_bounds({ { extent.minimum, extent.maximum }, model });
}

void ModelEditorGLWidget::frame_view() {
	if (compact_preview || !fixed_view || !mdx) {
		return;
	}
	const ViewAngles angles = preview_view_angles(*fixed_view);
	camera.horizontal_angle = angles.horizontal;
	camera.vertical_angle = angles.vertical;
	camera.orthographic = true;
	// Before the first resizeGL the camera does not know the view's shape yet.
	if (width() > 0 && height() > 0) {
		camera.aspect_ratio = static_cast<float>(width()) / height();
		camera.view_height = static_cast<float>(height());
	}
	const PreviewFraming framing = frame_preview(
		bounds, view_basis(angles.horizontal, angles.vertical), camera.aspect_ratio, options.arrow, options.figure);
	camera.position = framing.target;
	camera.distance = framing.distance;
	camera.update(0);
	auto_framed = true;
}

void ModelEditorGLWidget::set_model(std::shared_ptr<mdx::MDX> model, ModelTextureSource source) {
	if (mdx == model) {
		return;
	}

	mdx = std::move(model);
	texture_source = std::move(source);
	current_sequence = -1;
	playhead = 0.0;
	hidden_geosets.clear();

	if (!mdx) {
		if (initialized) {
			makeCurrent();
		}
		mesh.reset();
		skeleton = {};
		update();
		return;
	}

	if (!initialized) {
		update();
		return;
	}

	makeCurrent();
	build_scene();
	update();
}

bool ModelEditorGLWidget::valid_sequence(const int index) const {
	return mdx && index >= 0 && index < static_cast<int>(mdx->sequences.size());
}

double ModelEditorGLWidget::sequence_start() const {
	return valid_sequence(current_sequence) ? mdx->sequences[current_sequence].start_frame : 0.0;
}

double ModelEditorGLWidget::sequence_end() const {
	return valid_sequence(current_sequence) ? mdx->sequences[current_sequence].end_frame : 0.0;
}

void ModelEditorGLWidget::set_sequence(const int index) {
	if (!valid_sequence(index)) {
		return;
	}

	current_sequence = index;
	playhead = sequence_start();
	last_skeleton_frame = static_cast<int>(playhead);
	if (initialized && mesh) {
		// set_sequence only recalculates keyframe data and the frame; it needs no GL.
		skeleton.set_sequence(index);
	}
	emit sequence_changed(index);
	emit frame_changed(playhead);
}

void ModelEditorGLWidget::set_frame(const double frame) {
	if (!valid_sequence(current_sequence)) {
		return;
	}
	playhead = clamp_frame(frame, sequence_start(), sequence_end());
	emit frame_changed(playhead);
}

bool ModelEditorGLWidget::show_exact_time(const double ms) {
	if (!mesh || !valid_sequence(current_sequence)) {
		return false;
	}
	constexpr int step_ms = 10;
	const int start = static_cast<int>(sequence_start());
	const int target = static_cast<int>(clamp_frame(start + ms, sequence_start(), sequence_end()));
	set_playing(false);

	skeleton = SkeletalModelInstance(mdx);
	skeleton.freeze_globals_without_sequences = true;
	skeleton.set_sequence(current_sequence);
	skeleton.global_time_ms = 0;
	skeleton.update_location(glm::vec3(0.f), glm::quat(), glm::vec3(1.f));
	camera.update(0);
	skeleton.camera_basis = camera_basis_from_view(camera.view);
	// Nodes are posed parents first, so one update poses a fresh skeleton; the extra ones are kept from when they were not.
	for (int i = 0; i < 3; i++) {
		skeleton.update(0.0, false, false);
	}
	skeleton.particles.init(*mdx);
	skeleton.sequence_just_started = true;

	for (int frame = start, previous = start;; previous = frame, frame = std::min(frame + step_ms, target)) {
		skeleton.current_frame = frame;
		skeleton.global_time_ms = frame - start;
		skeleton.update((frame - previous) / 1000.0, false, false);
		if (frame == target) {
			break;
		}
	}

	playhead = target;
	last_skeleton_frame = target;
	emit frame_changed(playhead);
	return true;
}

void ModelEditorGLWidget::set_speed(const double new_speed) {
	playback_speed = std::max(0.0, new_speed);
}

void ModelEditorGLWidget::set_loop(const bool new_loop) {
	is_looping = new_loop;
}

void ModelEditorGLWidget::set_playing(const bool new_playing) {
	if (is_playing == new_playing) {
		return;
	}
	// Playing again from the last frame of a non-looping sequence starts it over.
	if (new_playing && !is_looping && playhead >= sequence_end()) {
		playhead = sequence_start();
		emit frame_changed(playhead);
	}
	is_playing = new_playing;
	emit playing_changed(is_playing);
}

void ModelEditorGLWidget::set_geoset_visible(const int index, const bool visible) {
	if (!mdx || index < 0 || index >= static_cast<int>(mdx->geosets.size())) {
		return;
	}
	if (hidden_geosets.size() < mdx->geosets.size()) {
		hidden_geosets.resize(mdx->geosets.size(), false);
	}
	hidden_geosets[index] = !visible;
	apply_geoset_mask();
}

bool ModelEditorGLWidget::geoset_visible(const int index) const {
	return !(index >= 0 && index < static_cast<int>(hidden_geosets.size()) && hidden_geosets[index]);
}

void ModelEditorGLWidget::apply_geoset_mask() {
	if (mesh) {
		mesh->hidden_geosets = hidden_geosets;
	}
}

void ModelEditorGLWidget::set_wireframe(const bool enabled) {
	wireframe = enabled;
}

void ModelEditorGLWidget::reset_camera() {
	if (!compact_preview) {
		set_view(fixed_view.value_or(PreviewViewKind::game));
		return;
	}
	camera.reset();
	recenter_camera();
}

void ModelEditorGLWidget::recenter_camera() {
	if (!mesh || !mesh->mdx) {
		return;
	}

	if (!compact_preview) {
		bounds = current_bounds();
		if (fixed_view) {
			frame_view();
			return;
		}
	}

	// Perspective framing: the compact previews, and an orbited Model Editor view that got a new GL context.
	// Fit mesh extents AABB into screen. Some assets do not expose a usable sequence extent.
	const bool has_sequence_extent = skeleton.sequence_index >= 0 && skeleton.sequence_index < static_cast<int>(mesh->mdx->sequences.size());
	const auto& extent = has_sequence_extent ? mesh->mdx->sequences[skeleton.sequence_index].extent : mesh->mdx->extent;
	const glm::vec3 size = extent.maximum - extent.minimum;
	const float radius = length(size) * 0.5f * 1.1f;
	// 70 degrees, not the camera's real field of view (preview_fov_y, 50.7): the model is shown about a third larger than an exact
	// fit. Kept so these previews look as they always did.
	const float dist = radius / std::sin(glm::radians(70.f) * 0.5f);
	camera.distance = dist;
	camera.position.z = extent.minimum.z + size.z / 2.f;
}
