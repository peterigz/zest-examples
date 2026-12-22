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

#define SHADOW_MAP_CASCADE_COUNT 4

struct cascade_view_t {
	float4x4 cascade_view_proj[SHADOW_MAP_CASCADE_COUNT];
};

ConstantBuffer<cascade_view_t> zest_uniforms[] : register(b0, space107);

#ifdef ALPHA_TEST
struct varyings {
	float4 position : SV_Position;
	float2 uv : TEXCOORD0;
};

//One view per cascade, so the view index picks the cascade's matrix
varyings main(float3 vertex_position : POSITION0, float2 uv : TEXCOORD0, float4 instance_row0 : INSTANCE_ROW0, float4 instance_row1 : INSTANCE_ROW1, float4 instance_row2 : INSTANCE_ROW2, uint view_index : SV_ViewID) {
	float4 local_position = float4(vertex_position, 1.0);
	float3 world_position = float3(
		dot(instance_row0, local_position),
		dot(instance_row1, local_position),
		dot(instance_row2, local_position)
	);

	varyings output;
	output.position = mul(zest_uniforms[cascade_index].cascade_view_proj[view_index], float4(world_position, 1.0));
	output.uv = uv;
	return output;
}
#else
//Depth-only opaque path writes SV_Position with no pixel shader
float4 main(float3 vertex_position : POSITION0, float4 instance_row0 : INSTANCE_ROW0, float4 instance_row1 : INSTANCE_ROW1, float4 instance_row2 : INSTANCE_ROW2, uint view_index : SV_ViewID) : SV_Position {
	float4 local_position = float4(vertex_position, 1.0);
	float3 world_position = float3(
		dot(instance_row0, local_position),
		dot(instance_row1, local_position),
		dot(instance_row2, local_position)
	);

	return mul(zest_uniforms[cascade_index].cascade_view_proj[view_index], float4(world_position, 1.0));
}
#endif
