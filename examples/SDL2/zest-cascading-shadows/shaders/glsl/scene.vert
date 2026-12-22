#version 450
#extension GL_EXT_nonuniform_qualifier : enable

layout(location = 0) in vec3 vertex_position;
layout(location = 1) in vec3 vertex_normal;
layout(location = 2) in vec2 in_uv;
layout(location = 3) in vec4 instance_row0;
layout(location = 4) in vec4 instance_row1;
layout(location = 5) in vec4 instance_row2;

layout(binding = 7) uniform UBO {
	mat4 projection;
	mat4 view;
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

layout(location = 0) out vec3 out_normal;
layout(location = 1) out vec3 out_view_position;
layout(location = 2) out vec3 out_world_position;
layout(location = 3) out vec2 out_uv;

void main() {
	vec4 local_position = vec4(vertex_position, 1.0);
	vec3 world_position = vec3(
		dot(instance_row0, local_position),
		dot(instance_row1, local_position),
		dot(instance_row2, local_position)
	);
	vec3 world_normal = vec3(
		dot(instance_row0.xyz, vertex_normal),
		dot(instance_row1.xyz, vertex_normal),
		dot(instance_row2.xyz, vertex_normal)
	);
	vec4 view_position = ubo[pc.vert_index].view * vec4(world_position, 1.0);

	out_normal = world_normal;
	out_view_position = view_position.xyz;
	out_world_position = world_position;
	out_uv = in_uv;
	gl_Position = ubo[pc.vert_index].projection * view_position;
}
