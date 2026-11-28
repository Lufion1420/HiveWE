#include "model_editor_camera.h"

import std;

void ModelEditorCamera::reset() {
	distance = 20;
	horizontal_angle = default_horizontal_angle;
	vertical_angle = default_vertical_angle;
	orthographic = false;
	update(0);
}

void ModelEditorCamera::update(double delta) {
	// X is the screen's right, Y its up; both follow from the angles, so a view straight down works too.
	const ViewBasis basis = view_basis(horizontal_angle, vertical_angle);
	direction = basis.forward;
	X = basis.right;
	Y = basis.up;

	// The vector that is perpendicular to the up vector, thus points forward
	forward = glm::cross(X, up);

	projection = preview_projection(orthographic, distance, aspect_ratio, draw_distance_close, draw_distance_far);
	view = glm::lookAt(position - direction * distance, position, Y);
	projection_view = projection * view;

	// for billboarded animated mesh
	glm::vec3 opDirection = -direction; // camera->position - this->position;

	const glm::vec3 flat(opDirection.x, opDirection.y, 0);
	glm::vec3 opDirectionZ = glm::length(flat) > 1e-6f ? glm::normalize(flat) : glm::vec3(1, 0, 0);
	float angleZ = glm::atan(opDirectionZ.y, opDirectionZ.x);
	glm::vec3 axisZ = glm::vec3(0, 0, 1);

	glm::vec3 opDirectionY = glm::normalize(opDirection);
	glm::vec3 axisY = glm::vec3(0, -1, 0);

	decomposed_rotation = glm::angleAxis(angleZ, axisZ) * glm::angleAxis(glm::asin(std::clamp(opDirectionY.z, -1.f, 1.f)), axisY);
}

void ModelEditorCamera::orbit(const glm::vec2 diff) {
	orthographic = false;
	horizontal_angle += diff.x * 0.01f;
	vertical_angle -= diff.y * 0.01f;
	vertical_angle = std::max(-glm::pi<float>() / 2.f + 0.001f, std::min(vertical_angle, glm::pi<float>() / 2.f - 0.001f));
	update(0);
}

void ModelEditorCamera::pan(const glm::vec2 diff) {
	if (orthographic) {
		const float units_per_pixel = 2.f * ortho_half_height(distance) / std::max(view_height, 1.f);
		position += (X * -diff.x + Y * diff.y) * units_per_pixel;
	} else {
		position += X * (-diff.x * 0.025f * (distance / 30.f));
		position += forward * (-diff.y * 0.025f * (distance / 30.f));
	}
	update(0);
}

ModelEditorCamera::Change ModelEditorCamera::drag(
	const glm::vec2 diff,
	const Qt::MouseButtons buttons,
	const Qt::KeyboardModifiers modifiers
) {
	if (diff.x == 0.f && diff.y == 0.f) {
		return Change::none;
	}

	// Left drag, middle drag or Ctrl + right drag orbit; plain right drag pans.
	if (rolling || buttons == Qt::LeftButton || (buttons == Qt::RightButton && modifiers & Qt::ControlModifier)) {
		orbit(diff);
		return Change::orbit;
	}
	if (buttons == Qt::RightButton) {
		pan(diff);
		return Change::pan;
	}
	return Change::none;
}

void ModelEditorCamera::scroll(const int angle_delta) {
	distance = std::clamp(distance * std::pow(0.999f, static_cast<float>(angle_delta)), draw_distance_close, draw_distance_far);
	update(0);
}

void ModelEditorCamera::press(const Qt::MouseButton button) {
	switch (button) {
		case Qt::MiddleButton:
			rolling = true;
			break;
		default:
			break;
	}
}

void ModelEditorCamera::release(const Qt::MouseButton button) {
	switch (button) {
		case Qt::MiddleButton:
			rolling = false;
			break;
		default:
			break;
	}
}
