#version 450 core

layout (location = 0) uniform mat4 MVP;
// SD matrix groups: the plain average of the weighted nodes. HD skin: weights out of 255.
layout (location = 2) uniform bool skin_average;

layout(std430, binding = 0) buffer layoutName {
    mat4 bones[];
};

layout(std430, binding = 1) buffer layoutName1 {
    uvec2 vertices[];
};

// editor_skin::VertexSkin, 6 uints per vertex: 8 u16 node indices (two per uint), then 8 u8 weights (four per uint).
layout(std430, binding = 2) buffer layoutName6 {
    uint skins[];
};

vec3 unpack_uvec2_to_vec3(const uvec2 v, const float extent) {
	const uint x = v.y >> 11;
	const uint y = ((v.y & 0x7FFu) << 10) + (v.x >> 22);
	const uint z = v.x & 0x3FFFFFu;

	const float xf = (float(x) / float(1u << 21) * 2.f - 1.f) * extent;
	const float yf = (float(y) / float(1u << 21) * 2.f - 1.f) * extent;
	const float zf = (float(z) / float(1u << 22) * 2.f - 1.f) * extent;

	return vec3(xf, yf, zf);
}

// As skinned_mesh_sd.vert, so a click hits what is drawn.
mat4 skin() {
	const uint base = uint(gl_VertexID) * 6u;
	mat4 sum = mat4(0.0);
	float total = 0.0;
	for (uint i = 0u; i < 8u; i++) {
		const float weight = float((skins[base + 4u + i / 4u] >> (8u * (i % 4u))) & 0xFFu);
		// Only weighted influences are within the mesh's bone_count.
		if (weight > 0.0) {
			sum += bones[(skins[base + i / 2u] >> (16u * (i % 2u))) & 0xFFFFu] * weight;
			total += weight;
		}
	}
	return skin_average ? (total > 0.0 ? sum / total : sum) : sum / 255.0;
}

void main() {
	gl_Position = MVP * skin() * vec4(unpack_uvec2_to_vec3(vertices[gl_VertexID], 8192.f), 1.f);
}
