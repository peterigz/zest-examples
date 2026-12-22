#version 450
#extension GL_EXT_nonuniform_qualifier : enable

#define SHADOW_MAP_CASCADE_COUNT 4

layout(binding = 0) uniform sampler samplers[];
layout(binding = 0) uniform samplerShadow shadow_samplers[];
layout(binding = 1) uniform texture2D textures[];
layout(binding = 3) uniform texture2DArray texture_arrays[];

layout(location = 0) out vec4 out_frag_color;

layout(location = 0) in vec3 in_normal;
layout(location = 1) in vec3 in_view_position;
layout(location = 2) in vec3 in_world_position;
layout(location = 3) in vec2 in_uv;

const float ambient = 0.3;

layout(binding = 7) uniform UBO {
	vec4 cascade_splits;
	vec3 light_direction;
	float shadow_texel_size;
	int color_cascades;
} ubo[];

layout(binding = 7) uniform CVPM {
	mat4 matrices[SHADOW_MAP_CASCADE_COUNT];
} cascade_view_proj[];

layout(push_constant) uniform push {
	uint sampler_index;
	uint shadow_sampler_index;
	uint shadow_index;
	uint vert_index;
	uint frag_index;
	uint cascade_index;
	uint texture_index;
	int display_cascade_index;
	int enable_pcf;
} pc;

float sampleShadow(vec3 shadow_coord, vec2 offset, uint cascade_index) {
	const float bias = 0.005;
	return texture(
		sampler2DArrayShadow(texture_arrays[pc.shadow_index], shadow_samplers[pc.shadow_sampler_index]),
		vec4(shadow_coord.xy + offset, float(cascade_index), shadow_coord.z - bias)
	);
}

float filterPCF(vec3 shadow_coord, uint cascade_index, float texel_size) {
	float offset = 0.75 * texel_size;
	float visibility = 0.0;
	visibility += sampleShadow(shadow_coord, vec2(-offset, -offset), cascade_index);
	visibility += sampleShadow(shadow_coord, vec2( offset, -offset), cascade_index);
	visibility += sampleShadow(shadow_coord, vec2(-offset,  offset), cascade_index);
	visibility += sampleShadow(shadow_coord, vec2( offset,  offset), cascade_index);
	return visibility * 0.25;
}

void main() {
	vec4 color = texture(sampler2D(textures[pc.texture_index], samplers[pc.sampler_index]), in_uv);
#ifdef ALPHA_TEST
	if (color.a < 0.5) {
		discard;
	}
#endif

	uint cascade_index = uint(dot(vec3(lessThan(in_view_position.zzz, ubo[pc.frag_index].cascade_splits.xyz)), vec3(1.0)));

	vec3 shadow_coord = (cascade_view_proj[pc.cascade_index].matrices[cascade_index] * vec4(in_world_position, 1.0)).xyz;
	shadow_coord.xy = shadow_coord.xy * 0.5 + 0.5;

	float visibility = 1.0;
	if (shadow_coord.z >= 0.0 && shadow_coord.z <= 1.0) {
		if (pc.enable_pcf != 0) {
			visibility = filterPCF(shadow_coord, cascade_index, ubo[pc.frag_index].shadow_texel_size);
		} else {
			visibility = sampleShadow(shadow_coord, vec2(0.0), cascade_index);
		}
	}
	float shadow = mix(ambient, 1.0, visibility);

	vec3 normal = normalize(in_normal);
	float diffuse = max(dot(normal, ubo[pc.frag_index].light_direction), ambient);
	out_frag_color.rgb = (diffuse * color.rgb) * shadow;
	out_frag_color.a = color.a;

	if (ubo[pc.frag_index].color_cascades == 1) {
		switch (cascade_index) {
			case 0:
				out_frag_color.rgb *= vec3(1.0, 0.25, 0.25);
				break;
			case 1:
				out_frag_color.rgb *= vec3(0.25, 1.0, 0.25);
				break;
			case 2:
				out_frag_color.rgb *= vec3(0.25, 0.25, 1.0);
				break;
			case 3:
				out_frag_color.rgb *= vec3(1.0, 1.0, 0.25);
				break;
		}
	}
}
