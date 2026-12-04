#version 450 core

#extension GL_ARB_shader_draw_parameters : require

layout (location = 0) uniform mat4 VP;
layout (location = 8) uniform uint draw_info_base;

layout(std430, binding = 0) buffer layoutName {
    vec4 layer_colors[];
};

layout(std430, binding = 1) buffer layoutName1 {
    uint uvs[];
};

layout(std430, binding = 2) buffer layoutName2 {
    uvec2 vertices[];
};

layout(std430, binding = 4) buffer layoutName4 {
    uint normals[];
};

layout(std430, binding = 5) buffer layoutName5 {
    mat4 instance_matrices[];
};

// editor_skin::VertexSkin, 6 uints per vertex: 8 u16 node indices (two per uint), then 8 u8 weights (four per uint).
layout(std430, binding = 6) buffer layoutName6 {
	uint skins[];
};

layout(std430, binding = 7) buffer layoutName7 {
	mat4 bone_matrices[];
};

layout(std430, binding = 8) buffer layoutName8 {
	uint team_color_indexes[];
};

struct DrawInfo {
	uint instance_offset;
	uint bone_offset;
	uint bone_count;
	uint layer_color_offset;
	uint layer_skip_count;
	uint layer_index_global;
	uint layer_index_local;
	uint layer_animation_offset;
	uint layer_animation_stride;
	uint skin_average;
};

layout(std430, binding = 12) buffer DrawInfos {
	DrawInfo draw_infos[];
};

out vec2 UV;
out vec3 Normal;
out vec4 vertexColor;
out vec3 team_color;
flat out int layer_index;
flat out int animation_index;

// Per instance and animated layer (SkinnedMesh::LayerAnimationData).
struct LayerAnimationData {
	vec2 uv_translation;
	vec2 uv_rotation;
	vec2 uv_scale;
	uint textures[5];
	uint is_team_color;
};

layout(std430, binding = 13) readonly buffer LayerAnimations {
	LayerAnimationData layer_animations[];
};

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

vec2 sign_not_zero(vec2 v) {
	return vec2((v.x >= 0.f) ? +1.f : -1.f, (v.y >= 0.f) ? +1.f : -1.f);
}

vec3 oct_to_float32x3(vec2 e) {
	vec3 v = vec3(e.xy, 1.f - abs(e.x) - abs(e.y));
	if (v.z < 0.f) {
		v.xy = (1.f - abs(v.yx)) * sign_not_zero(v.xy);
	}
	return normalize(v);
}

/// Needs to match the textent that it was packed with
vec3 unpack_uvec2_to_vec3(const uvec2 v, const float extent) {
	const uint x = v.y >> 11;
	const uint y = ((v.y & 0x7FFu) << 10) + (v.x >> 22);
	const uint z = v.x & 0x3FFFFFu;

	const float xf = (float(x) / float(1u << 21) * 2.f - 1.f) * extent;
	const float yf = (float(y) / float(1u << 21) * 2.f - 1.f) * extent;
	const float zf = (float(z) / float(1u << 22) * 2.f - 1.f) * extent;

	return vec3(xf, yf, zf);
}

// As editable_mesh_sd.vert. SD matrix groups (average): the plain average of the weighted nodes. HD skin: weights out of 255.
mat4 skin(const uint first_bone, const bool average) {
	const uint base = uint(gl_VertexID) * 6u;
	mat4 sum = mat4(0.0);
	float total = 0.0;
	for (uint i = 0u; i < 8u; i++) {
		const float weight = float((skins[base + 4u + i / 4u] >> (8u * (i % 4u))) & 0xFFu);
		// Only weighted influences are within the instance's bone_count.
		if (weight > 0.0) {
			sum += bone_matrices[first_bone + ((skins[base + i / 2u] >> (16u * (i % 2u))) & 0xFFFFu)] * weight;
			total += weight;
		}
	}
	return average ? (total > 0.0 ? sum / total : sum) : sum / 255.0;
}

void main() {
	DrawInfo info = draw_infos[draw_info_base + uint(gl_DrawIDARB)];
	const int instance_id = gl_InstanceID;
	const uint instance_idx = info.instance_offset + uint(instance_id);

	const mat4 skin_matrix = skin(info.bone_offset + uint(instance_id) * info.bone_count, info.skin_average != 0u);

	const vec3 vertex = unpack_uvec2_to_vec3(vertices[gl_VertexID], 8192.f);

	gl_Position = VP * instance_matrices[instance_idx] * skin_matrix * vec4(vertex, 1.f);

	UV = unpackHalf2x16(uvs[gl_VertexID]);
	Normal = oct_to_float32x3(unpackSnorm2x16(normals[gl_VertexID]));
	vertexColor = layer_colors[info.layer_color_offset + uint(instance_id) * info.layer_skip_count + info.layer_index_local];
	team_color = team_colors[team_color_indexes[instance_idx]];
	layer_index = int(info.layer_index_global);
	animation_index = info.layer_animation_offset == 0xFFFFFFFFu
		? -1
		: int(info.layer_animation_offset + uint(instance_id) * info.layer_animation_stride);

	// Texture animation (TXAN), as editable_mesh_sd.vert: translate, rotate about (0.5, 0.5) by the quaternion's z and w, scale about
	// (0.5, 0.5). Mirrored on the CPU by layer_animation::apply_uv_transform.
	if (animation_index >= 0) {
		const LayerAnimationData animation = layer_animations[animation_index];
		vec2 uv = UV + animation.uv_translation;
		const vec2 v = uv - 0.5;
		const vec2 a = vec2(-animation.uv_rotation.x * v.y, animation.uv_rotation.x * v.x);
		const vec2 b = vec2(-animation.uv_rotation.x * a.y, animation.uv_rotation.x * a.x);
		uv = v + 2.0 * (a * animation.uv_rotation.y + b) + 0.5;
		UV = animation.uv_scale * (uv - 0.5) + 0.5;
	}
}
