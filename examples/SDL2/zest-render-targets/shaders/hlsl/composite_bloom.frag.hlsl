cbuffer zest_push : register(b0, space0) {
	uint base_index;
	uint bloom_index;
	uint sampler_index;
	float bloom_strength;
	float4 background_color;
};

SamplerState zest_samplers[] : register(s0, space100);
Texture2D zest_textures[] : register(t0, space101);

struct varyings {
	float4 position : SV_Position;
	float2 uv : TEXCOORD0;
};

float4 main(varyings input) : SV_Target0 {
	SamplerState linear_sampler = zest_samplers[sampler_index];
	float3 base_color = zest_textures[base_index].SampleLevel(linear_sampler, input.uv, 0).rgb;
	float3 bloom_color = zest_textures[bloom_index].SampleLevel(linear_sampler, input.uv, 0).rgb * bloom_strength;
	return float4(background_color.rgb + base_color + bloom_color, 1.0);
}
