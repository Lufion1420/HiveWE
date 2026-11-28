#pragma once

#include <QMouseEvent>

import <glm/glm.hpp>;
import <glm/gtc/matrix_transform.hpp>;
import <glm/gtc/quaternion.hpp>;
import Camera;
import PreviewView;

struct ModelEditorCamera {
	enum class Change { none, orbit, pan };

	glm::vec3 position = { 0, 0, 0 };

	float distance = 20.f;

	glm::vec3 direction = { 0, 1, 0 };
	glm::vec3 X = { 1, 0, 0 };
	glm::vec3 Y = { 0, 1, 0 };
	glm::vec3 up = { 0, 0, 1 };
	glm::vec3 forward = { 0, 1, 0 };

	float aspect_ratio = 16.f / 9.f;
	float draw_distance_close = 0.1f;
	float draw_distance_far = 20'000.f;
	/// The fixed preview views (Model Editor) are orthographic; orbiting by hand goes back to perspective.
	bool orthographic = false;
	/// Height of the view in logical pixels, for panning an orthographic view with the mouse.
	float view_height = 600.f;

	glm::mat4 projection = preview_projection(false, 20.f, aspect_ratio, draw_distance_close, draw_distance_far);
	glm::mat4 view = glm::lookAt(position - direction * distance, position, up);
	glm::mat4 projection_view;

	glm::vec4 frustum_planes[6];

	// Used for decomposing camera information to get rotation, for camera-centric Billboarded model elements
	glm::vec3 decomposed_scale;
	glm::quat decomposed_rotation;
	glm::vec3 decomposed_translation;
	glm::vec3 decomposed_skew;
	glm::vec4 decomposed_perspective;

	/// WC3 models face +X. The camera sits at position - direction * distance, so a horizontal angle of -pi/2 (direction = -X) puts it on
	/// the +X side, looking at the model's face. (Angle 0 looked along +Y, at the model's left side.)
	static constexpr float default_horizontal_angle = -1.5707964f;
	static constexpr float default_vertical_angle = -0.977f;

	float horizontal_angle = default_horizontal_angle;
	float vertical_angle = default_vertical_angle;

	bool rolling = false;

	void update(double delta);

	/// Turns around the orbit centre by a mouse movement in pixels, in perspective.
	void orbit(glm::vec2 diff);
	/// Moves the orbit centre by a mouse movement in pixels. An orthographic view stays one and the picture follows the mouse.
	void pan(glm::vec2 diff);

	/// The mouse moved by `diff` pixels with these buttons held: orbits, pans or does nothing.
	Change drag(glm::vec2 diff, Qt::MouseButtons buttons, Qt::KeyboardModifiers modifiers);
	/// Zooms by a wheel angle delta (positive: closer).
	void scroll(int angle_delta);
	void press(Qt::MouseButton button);
	void release(Qt::MouseButton button);
	void reset();
};
