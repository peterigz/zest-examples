cbuffer zest_push : register(b0, space0) {
	uint sampler_index;
	uint shadow_sampler_index;
	uint shadow_index;
	uint vert_index;
	uint frag_index;
	uint cascade_index;
	uint texture_index;
	int display_cascade_index;
	int enable_pcf;
};

struct scene_view_t {
	float4x4 projection;
	float4x4 view;
};

ConstantBuffer<scene_view_t> zest_uniforms[] : register(b0, space107);

struct varyings {
	float4 position : SV_Position;
	float3 normal : NORMAL0;
	float3 view_position : TEXCOORD0;
	float3 world_position : TEXCOORD1;
	float2 uv : TEXCOORD2;
};

//Every input the pipeline supplies is declared, as attribute location N is the Nth input, read or not
varyings main(float3 vertex_position : POSITION0, float3 vertex_normal : NORMAL0, float2 in_uv : TEXCOORD0,
	float4 instance_row0 : INSTANCE_ROW0, float4 instance_row1 : INSTANCE_ROW1, float4 instance_row2 : INSTANCE_ROW2) {
	scene_view_t ubo = zest_uniforms[vert_index];
	float4 local_position = float4(vertex_position, 1.0);
	float3 world_position = float3(
		dot(instance_row0, local_position),
		dot(instance_row1, local_position),
		dot(instance_row2, local_position)
	);
	float3 world_normal = float3(
		dot(instance_row0.xyz, vertex_normal),
		dot(instance_row1.xyz, vertex_normal),
		dot(instance_row2.xyz, vertex_normal)
	);
	float4 view_position = mul(ubo.view, float4(world_position, 1.0));

	varyings output;
	output.normal = world_normal;
	output.view_position = view_position.xyz;
	output.world_position = world_position;
	output.uv = in_uv;
	output.position = mul(ubo.projection, view_position);
	return output;
}
