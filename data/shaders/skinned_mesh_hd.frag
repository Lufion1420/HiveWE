#version 450 core

#extension GL_ARB_bindless_texture : require

layout (location = 2) uniform bool render_lighting;
layout (location = 3) uniform vec3 light_direction;

struct LayerTextureIds {
	uint albedo;
	uint normal;
	uint orm;
	uint emissive;
	uint team_color;
	uint environment;
	uint _pad0;
	uint _pad1;
};

struct LayerParams {
	float alpha_test;
	uint  layer_lit;
	uint  is_team_color;
	uint  _pad;
};

layout(std430, binding = 9) buffer TextureHandles {
	sampler2D textures[];
};

layout(std430, binding = 10) buffer LayerTexturesBuf {
	LayerTextureIds layer_textures[];
};

layout(std430, binding = 11) buffer LayerParamsBuf {
	LayerParams layer_params[];
};

in vec2 UV;
in vec3 tangent_light_direction;
in vec4 vertexColor;
in vec3 team_color;
flat in int layer_index;
flat in int animation_index;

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

out vec4 color;

void main() {
	LayerTextureIds ids = layer_textures[layer_index];
	LayerParams p = layer_params[layer_index];

	// Texture flipbooks (KMTF) replace the layer's static textures.
	if (animation_index >= 0) {
		ids.albedo = layer_animations[animation_index].textures[0];
		ids.normal = layer_animations[animation_index].textures[1];
		ids.orm = layer_animations[animation_index].textures[2];
		ids.emissive = layer_animations[animation_index].textures[3];
		ids.team_color = layer_animations[animation_index].textures[4];
	}

	color = texture(textures[ids.albedo], UV) * vertexColor;

	// Alpha 0 marks a layer that is not drawn; a None layer's alpha test is 0 and would let it through.
	if (vertexColor.a == 0.0 || color.a < p.alpha_test) {
		discard;
	}

	if (p.layer_lit != 0u && render_lighting) {
		vec3 emissive_texel = texture(textures[ids.emissive], UV).rgb;
		vec4 orm_texel = texture(textures[ids.orm], UV);
		vec3 tc_texel = texture(textures[ids.team_color], UV).rgb;
		color.rgb = (color.rgb * (1 - orm_texel.w) + color.rgb * tc_texel.r * team_color * orm_texel.w);

		// normal is a 2 channel normal map so we have to deduce the 3rd value
		vec2 normal_texel = texture(textures[ids.normal], UV).xy * 2.0 - 1.0;
		vec3 normal = vec3(normal_texel, sqrt(max(0.0, 1.0 - dot(normal_texel, normal_texel))));

		float lambert = clamp(dot(normal, -tangent_light_direction), 0.f, 1.f);
		color.rgb *= clamp(lambert + 0.1, 0.f, 1.f);
		color.rgb += emissive_texel;
	}
}
