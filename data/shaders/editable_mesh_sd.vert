#version 450 core

layout (location = 0) in vec3 vPosition;
layout (location = 1) in vec2 vUV;
layout (location = 2) in vec3 vNormal;
layout (location = 3) in vec4 vTangent;
layout (location = 4) in uvec4 vSkinIndices; // 8 x u16 node indices, two per component
layout (location = 5) in uvec2 vSkinWeights; // 8 x u8 weights, four per component

layout (location = 0) uniform mat4 MVP;
// Texture animation (TXAN), as WarMash: translate, rotate about (0.5, 0.5) by the quaternion's z and w, scale about (0.5, 0.5).
// Mirrored on the CPU by layer_animation::apply_uv_transform. Affine, so applying it per vertex equals applying it per pixel.
layout (location = 4) uniform vec2 uv_translation = vec2(0.0);
layout (location = 5) uniform vec2 uv_rotation = vec2(0.0, 1.0);
layout (location = 6) uniform vec2 uv_scale = vec2(1.0);
layout (location = 8) uniform vec4 layer_color;
layout (location = 9) uniform int team_color_index;
// SD matrix groups: the plain average of the weighted nodes (weights 1, a repeated node counts twice). HD skin: weights out of 255.
layout (location = 12) uniform bool skin_average;

// Every node's world matrix (EditableMesh::bone_buffer).
layout (std430, binding = 7) readonly buffer Bones {
	mat4 bones[];
};

out vec2 UV;
out vec3 Normal;
out vec4 vertexColor;
out vec3 team_color;

const vec3 team_colors[28] = {
	vec3(1.000, 0.012, 0.012),
	vec3(0.000, 0.259, 1.000),
	vec3(0.106, 0.906, 0.729),
	vec3(0.333, 0.000, 0.506),
	vec3(0.996, 0.988, 0.000),
	vec3(0.996, 0.537, 0.051),
	vec3(0.129, 0.749, 0.000),
	vec3(0.894, 0.361, 0.686),
	vec3(0.576, 0.584, 0.588),
	vec3(0.494, 0.749, 0.945),
	vec3(0.063, 0.384, 0.278),
	vec3(0.310, 0.169, 0.020),
	vec3(0.612, 0.000, 0.000),
	vec3(0.000, 0.000, 0.765),
	vec3(0.000, 0.922, 1.000),
	vec3(0.741, 0.000, 1.000),
	vec3(0.925, 0.808, 0.529),
	vec3(0.969, 0.647, 0.545),
	vec3(0.749, 1.000, 0.506),
	vec3(0.859, 0.722, 0.922),
	vec3(0.310, 0.314, 0.333),
	vec3(0.925, 0.941, 1.000),
	vec3(0.000, 0.471, 0.118),
	vec3(0.647, 0.435, 0.204),
	vec3(0.180, 0.176, 0.180),
	vec3(0.180, 0.176, 0.180),
	vec3(0.180, 0.176, 0.180),
	vec3(0.180, 0.176, 0.180),
};

mat4 skin_matrix() {
	mat4 sum = mat4(0.0);
	float total = 0.0;
	const int last = bones.length() - 1;
	for (int i = 0; i < 8; i++) {
		const float weight = float((vSkinWeights[i / 4] >> (8 * (i % 4))) & 0xFFu);
		if (weight > 0.0) {
			// The CPU refuses indices past the nodes; the clamp only keeps a bad index inside the buffer.
			const int index = min(int((vSkinIndices[i / 2] >> (16 * (i % 2))) & 0xFFFFu), last);
			sum += bones[index] * weight;
			total += weight;
		}
	}
	return skin_average ? (total > 0.0 ? sum / total : sum) : sum / 255.0;
}

void main() {
	const mat4 skinMatrix = skin_matrix();

	gl_Position = MVP * skinMatrix * vec4(vPosition, 1.f);

	vec2 uv = vUV + uv_translation;
	const vec2 v = uv - 0.5;
	const vec2 a = vec2(-uv_rotation.x * v.y, uv_rotation.x * v.x);
	const vec2 b = vec2(-uv_rotation.x * a.y, uv_rotation.x * a.x);
	uv = v + 2.0 * (a * uv_rotation.y + b) + 0.5;
	UV = uv_scale * (uv - 0.5) + 0.5;
	Normal = vNormal;
	vertexColor = layer_color;
	team_color = team_colors[team_color_index];
}
