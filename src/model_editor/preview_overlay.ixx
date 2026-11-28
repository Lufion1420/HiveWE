module;

#include <cstddef>
#include <memory>
#include <optional>
#include <vector>

export module PreviewOverlay;

import PreviewView;
import ResourceManager;
import Shader;
import <glad/glad.h>;
import <glm/glm.hpp>;

export struct PreviewOverlayFrame {
	glm::mat4 projection_view;
	float pixel_scale = 1.f; // device pixels per logical pixel
	std::optional<PreviewViewKind> view; // the fixed view, empty when orbited by hand
	glm::vec3 camera_right;
	PreviewBounds bounds;
	PreviewOptions options;
};

/// Draws the ground grid, forward arrow and size figure of one Model Editor view. The vertex array belongs to that view's GL
/// context alone: create() and release() run with it current, release() before the context goes. The destructor does no GL.
export class PreviewOverlay {
  public:
	PreviewOverlay() = default;
	PreviewOverlay(const PreviewOverlay&) = delete;
	PreviewOverlay& operator=(const PreviewOverlay&) = delete;

	void create() {
		shader = resource_manager.load<Shader>({ "data/shaders/preview_overlay.vert", "data/shaders/preview_overlay.frag" }).value();
		figure = figure_triangles();
		glCreateVertexArrays(1, &vao);
		glCreateBuffers(1, &buffer);
		glVertexArrayVertexBuffer(vao, 0, buffer, 0, sizeof(Vertex));
		const auto attribute = [this](const GLuint index, const GLint size, const std::size_t offset) {
			glEnableVertexArrayAttrib(vao, index);
			glVertexArrayAttribFormat(vao, index, size, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offset));
			glVertexArrayAttribBinding(vao, index, 0);
		};
		attribute(0, 3, offsetof(Vertex, position));
		attribute(1, 3, offsetof(Vertex, other));
		attribute(2, 2, offsetof(Vertex, corner));
		attribute(3, 1, offsetof(Vertex, half_width));
		attribute(4, 1, offsetof(Vertex, mode));
		attribute(5, 4, offsetof(Vertex, color));
	}

	void release() {
		glDeleteBuffers(1, &buffer);
		glDeleteVertexArrays(1, &vao);
		buffer = 0;
		vao = 0;
		shader.reset();
	}

	/// Between the opaque and the transparent pass, with the depth test: the grid writes no depth, the arrow and figure do.
	/// Leaves its own vertex array bound; culling, blending and depth writes end up enabled.
	void draw(const PreviewOverlayFrame& frame) {
		if (!vao || !(frame.options.grid || frame.options.arrow || frame.options.figure)) {
			return;
		}
		vertices.clear();

		if (frame.options.grid) {
			for (const GroundLine& line : ground_lines(frame.view)) {
				glm::vec4 color(1.f, 1.f, 1.f, line.kind == GroundLineKind::major ? 0.19f : 0.08f);
				if (line.kind == GroundLineKind::axis) {
					color = rgb(0xd6, 0x8a, 0x3e);
				}
				add_line(line.from, line.to, line.width * frame.pixel_scale, color);
			}
		}
		const std::size_t grid_end = vertices.size();

		if (frame.options.arrow) {
			const glm::vec4 color = rgb(0xff, 0xd2, 0x4a);
			const float length = arrow_length(frame.bounds);
			add_line(glm::vec3(0.f), arrow_shaft_end(length), 2.5f * frame.pixel_scale, color);
			for (const glm::vec3& point : arrow_head(length)) {
				vertices.push_back({ point, point, glm::vec2(0.f), 0.f, 2.f, color });
			}
			if (frame.view == PreviewViewKind::front) { // the arrow points at the viewer: a dot
				add_dot(glm::vec3(0.f), 4.f * frame.pixel_scale, color);
			}
		}

		if (frame.options.figure) {
			const glm::vec4 color = rgb(0x69, 0x96, 0x69);
			const glm::mat4 place = figure_transform(frame.camera_right, figure_offset(frame.bounds, frame.camera_right));
			for (const glm::vec3& local : figure) {
				const glm::vec3 point(place * glm::vec4(local, 1.f));
				vertices.push_back({ point, point, glm::vec2(0.f), 0.f, 2.f, color });
			}
		}

		GLint viewport[4] {};
		glGetIntegerv(GL_VIEWPORT, viewport);

		glNamedBufferData(buffer, vertices.size() * sizeof(Vertex), vertices.data(), GL_STREAM_DRAW);
		shader->use();
		glUniformMatrix4fv(0, 1, GL_FALSE, &frame.projection_view[0][0]);
		glUniform2f(1, static_cast<float>(viewport[2]), static_cast<float>(viewport[3]));
		glBindVertexArray(vao);

		glEnable(GL_DEPTH_TEST);
		glDepthFunc(GL_LEQUAL);
		glDisable(GL_CULL_FACE);
		glEnable(GL_BLEND);
		glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

		glDepthMask(GL_FALSE);
		glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(grid_end));
		glDepthMask(GL_TRUE);
		glDrawArrays(GL_TRIANGLES, static_cast<GLint>(grid_end), static_cast<GLsizei>(vertices.size() - grid_end));

		glEnable(GL_CULL_FACE);
	}

  private:
	struct Vertex {
		glm::vec3 position;
		glm::vec3 other;
		glm::vec2 corner;
		float half_width;
		float mode; // 0 line, 1 dot, 2 plain triangle
		glm::vec4 color;
	};

	static glm::vec4 rgb(const int r, const int g, const int b) {
		return glm::vec4(r / 255.f, g / 255.f, b / 255.f, 1.f);
	}

	void add_line(const glm::vec3& from, const glm::vec3& to, const float width, const glm::vec4& color) {
		const float half = width * 0.5f;
		// "Side" is mirrored in corner.x at the far end, whose direction (towards the near end) is reversed.
		const Vertex a_plus { from, to, { 1.f, 1.f }, half, 0.f, color };
		const Vertex a_minus { from, to, { -1.f, -1.f }, half, 0.f, color };
		const Vertex b_plus { to, from, { -1.f, 1.f }, half, 0.f, color };
		const Vertex b_minus { to, from, { 1.f, -1.f }, half, 0.f, color };
		vertices.insert(vertices.end(), { a_plus, a_minus, b_minus, a_plus, b_minus, b_plus });
	}

	void add_dot(const glm::vec3& centre, const float radius, const glm::vec4& color) {
		const auto corner = [&](const float x, const float y) {
			return Vertex { centre, centre, { x, y }, radius, 1.f, color };
		};
		vertices.insert(
			vertices.end(), { corner(-1, -1), corner(1, -1), corner(1, 1), corner(-1, -1), corner(1, 1), corner(-1, 1) });
	}

	GLuint vao = 0;
	GLuint buffer = 0;
	std::shared_ptr<Shader> shader;
	std::vector<glm::vec3> figure;
	std::vector<Vertex> vertices;
};
