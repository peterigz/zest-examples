#version 450
#extension GL_EXT_nonuniform_qualifier : require

layout(set = 0, binding = 0) uniform sampler u_samplers[];
layout(set = 0, binding = 1) uniform texture2D u_textures[];

layout(location = 0) in vec2 inUV;
layout(location = 0) out vec4 outFragColor;

layout(push_constant) uniform CompositePushConstants {
	uint base_index;
	uint bloom_index;
	uint sampler_index;
	float bloom_strength;
	vec4 background_color;
} pc;

void main(void) {
	vec3 base_color = textureLod(sampler2D(u_textures[pc.base_index], u_samplers[pc.sampler_index]), inUV, 0.0).rgb;
	vec3 bloom_color = textureLod(sampler2D(u_textures[pc.bloom_index], u_samplers[pc.sampler_index]), inUV, 0.0).rgb * pc.bloom_strength;
	outFragColor = vec4(pc.background_color.rgb + base_color + bloom_color, 1.0);
}
