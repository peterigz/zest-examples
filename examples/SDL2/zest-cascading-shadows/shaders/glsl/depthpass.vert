#version 450
#extension GL_EXT_nonuniform_qualifier : enable
#extension GL_EXT_multiview : enable

#define SHADOW_MAP_CASCADE_COUNT 4

layout(location = 0) in vec3 vertex_position;
#ifdef ALPHA_TEST
layout(location = 1) in vec2 uv;
layout(location = 2) in vec4 instance_row0;
layout(location = 3) in vec4 instance_row1;
layout(location = 4) in vec4 instance_row2;
layout(location = 0) out vec2 out_uv;
#else
layout(location = 1) in vec4 instance_row0;
layout(location = 2) in vec4 instance_row1;
layout(location = 3) in vec4 instance_row2;
#endif

layout(binding = 7) uniform UBO {
	mat4 cascade_view_proj[SHADOW_MAP_CASCADE_COUNT];
} ubo[];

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

void main() {
	vec4 local_position = vec4(vertex_position, 1.0);
	vec3 world_position = vec3(
		dot(instance_row0, local_position),
		dot(instance_row1, local_position),
		dot(instance_row2, local_position)
	);

	gl_Position = ubo[pc.cascade_index].cascade_view_proj[gl_ViewIndex] * vec4(world_position, 1.0);
#ifdef ALPHA_TEST
	out_uv = uv;
#endif
}
