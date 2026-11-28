#pragma once

#include <glad/glad.h>
#include <memory>
#include <optional>
#include <vector>
#include <QElapsedTimer>
#define QT_NO_OPENGL
#include <QObject>
#include <QOpenGLWidget>
#include <model_editor/model_editor_camera.h>

import EditableMesh;
import SkeletalModelInstance;
import MDX;
import Shader;
import PreviewView;
import PreviewOverlay;

class ModelEditorGLWidget: public QOpenGLWidget {
	Q_OBJECT

  public:
	/// frame_changed is emitted at most this often while playing. Scrubbing and sequence changes emit at once.
	static constexpr int frame_signal_interval_ms = 250;

	QElapsedTimer elapsed_timer;
	GLuint vao;

	double delta = 0.0;

	ModelEditorGLWidget() = delete;
	/// `texture_source` belongs to `model` alone (a model opened from disk); set_model replaces it with its own.
	explicit ModelEditorGLWidget(
		QWidget* parent,
		std::shared_ptr<mdx::MDX> model,
		bool compact_preview = false,
		ModelTextureSource texture_source = {}
	);
	~ModelEditorGLWidget() override;

	void initializeGL() override;
	void resizeGL(int w, int h) override;
	void paintGL() override;

	void keyPressEvent(QKeyEvent* event) override;
	void keyReleaseEvent(QKeyEvent* event) override;
	void mouseMoveEvent(QMouseEvent* event) override;
	void mousePressEvent(QMouseEvent* event) override;
	void mouseReleaseEvent(QMouseEvent* event) override;
	void wheelEvent(QWheelEvent* event) override;

	/// Shows another model in this widget. `source` is that model's texture source (see the constructor).
	void set_model(std::shared_ptr<mdx::MDX> model, ModelTextureSource source = {});

	/// Playback. These only change view state, never the model. Calls before the GL context exists are kept and applied on init.
	/// Out-of-range sequence indices are ignored.
	void set_sequence(int index);
	/// Moves the playhead inside the current sequence (clamped). Used by the timeline slider; the pose follows on the next paint.
	void set_frame(double frame);
	void set_speed(double new_speed);
	void set_loop(bool new_loop);
	void set_playing(bool new_playing);
	/// Hides or shows one geoset (index into mdx->geosets) in the viewport. The model data is untouched.
	void set_geoset_visible(int index, bool visible);
	bool geoset_visible(int index) const;
	bool wireframe_enabled() const { return wireframe; }
	void set_wireframe(bool enabled);
	/// Frames the model again. In the Model Editor: in the current fixed view, Game after an orbit by hand.
	void reset_camera();

	/// The ground grid, arrow, figure and background of the Model Editor. A compact preview (sidebar, Browse Models) ignores these
	/// and the views: it keeps its perspective camera and grey background.
	void set_preview_options(const PreviewOptions& new_options);
	/// Turns to a fixed orthographic view and frames the model in it.
	void set_view(PreviewViewKind view);
	/// The fixed view, empty once orbited by hand.
	std::optional<PreviewViewKind> current_view() const { return fixed_view; }
	/// Camera moves by a mouse distance in pixels, as a drag does them. Orbiting leaves the fixed view.
	void orbit_by(float dx, float dy);
	void pan_by(float dx, float dy);
	/// What the mouse handlers do, on plain values, so --qa-model-editor-script "mouse-check" drives it without input events.
	/// A drag orbits (leaving the fixed view), pans or does nothing; the wheel zooms.
	void drag_by(Qt::MouseButtons buttons, Qt::KeyboardModifiers modifiers, float dx, float dy);
	void press_button(Qt::MouseButton button);
	void release_button(Qt::MouseButton button);
	void wheel_by(int angle_delta);
	/// Perspective with these orbit angles in radians (--qa-model-editor-script "camera").
	void set_orbit_angles(float horizontal, float vertical);
	/// Pauses `ms` into the current sequence (clamped), with particles and global-sequence tracks rebuilt in fixed steps from the sequence
	/// start, so the same call always shows the same pose. For the --qa-model-editor-script "at" step. False when nothing is shown.
	bool show_exact_time(double ms);

	int sequence() const { return current_sequence; }
	double frame() const { return playhead; }
	bool playing() const { return is_playing; }
	bool loop() const { return is_looping; }
	double speed() const { return playback_speed; }
	/// First and last frame (ms) of the current sequence, 0 and 0 without one.
	double sequence_start() const;
	double sequence_end() const;

	std::shared_ptr<mdx::MDX> mdx;
	std::shared_ptr<EditableMesh> mesh;
	SkeletalModelInstance skeleton;
	std::shared_ptr<Shader> shader_sd;
	std::shared_ptr<Shader> shader_hd;

	int64_t optimization_file_size_reduction = 0;
	float optimization_file_size_reduction_percent = 0.f;

	ModelEditorCamera camera;
	bool compact_preview = false;
	bool initialized = false;

	void recenter_camera();

  signals:
	/// The playhead moved (throttled while playing). `frame` is in ms of the model's timeline, not relative to the sequence start.
	void frame_changed(double frame);
	void sequence_changed(int index);
	/// Emitted when playback stops by itself (a non-looping sequence reached its end) as well as on set_playing.
	void playing_changed(bool playing);
	/// current_view() was set or left.
	void view_changed();

  private:
	bool valid_sequence(int index) const;
	void apply_geoset_mask();
	/// Builds mesh and skeleton for `mdx` (GL context must be current), restoring the requested sequence or picking a preview one.
	void build_scene();
	/// Destroys the mesh and our vertex array with this widget's context current; they are objects of that context alone. Runs before
	/// the context goes (widget destroyed, or a dock tab re-parented, which gives it a new context and a new initializeGL).
	void release_gl();
	/// The box the fixed views, arrow and figure are placed by: the current sequence's extent, else the model's.
	PreviewBounds current_bounds() const;
	/// Puts the camera on the fixed view, framing `bounds`. Does nothing without one.
	void frame_view();
	/// The user moved the camera: it is no longer framed again when the view is resized.
	void camera_moved(ModelEditorCamera::Change change);

	PreviewOverlay overlay;
	PreviewOptions options;
	std::optional<PreviewViewKind> fixed_view = PreviewViewKind::game;
	PreviewBounds bounds = default_preview_bounds;
	/// The camera is exactly as frame_view left it.
	bool auto_framed = false;

	ModelTextureSource texture_source;
	int current_sequence = -1;
	double playhead = 0.0;
	/// The last frame handed to the skeleton; a smaller new frame means the sequence wrapped or was scrubbed back.
	int last_skeleton_frame = 0;
	double playback_speed = 1.0;
	bool is_looping = true;
	bool is_playing = true;
	bool wireframe = false;
	std::vector<bool> hidden_geosets;
	QElapsedTimer frame_signal_timer;
};
