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

struct fragment_view_t {
	float4 cascade_splits;
	float3 light_direction;
	float shadow_texel_size;
	int color_cascades;
};

struct cascade_matrices_t {
	float4x4 matrices[SHADOW_MAP_CASCADE_COUNT];
};

SamplerState zest_samplers[] : register(s0, space100);
SamplerComparisonState zest_shadow_samplers[] : register(s0, space200);
Texture2D zest_textures[] : register(t0, space101);
Texture2DArray zest_texture_arrays[] : register(t0, space103);
//Two block types read from the uniform buffer binding, so the second takes space 200 + binding
ConstantBuffer<fragment_view_t> zest_uniforms[] : register(b0, space107);
ConstantBuffer<cascade_matrices_t> zest_cascade_uniforms[] : register(b0, space207);

struct varyings {
	float4 position : SV_Position;
	float3 normal : NORMAL0;
	float3 view_position : TEXCOORD0;
	float3 world_position : TEXCOORD1;
	float2 uv : TEXCOORD2;
};

static const float ambient = 0.3;

float sample_shadow(float3 shadow_coord, float2 offset, uint cascade) {
	static const float bias = 0.005;
	return zest_texture_arrays[shadow_index].SampleCmpLevelZero(
		zest_shadow_samplers[shadow_sampler_index],
		float3(shadow_coord.xy + offset, float(cascade)),
		shadow_coord.z - bias
	);
}

float filter_pcf(float3 shadow_coord, uint cascade, float texel_size) {
	float offset = 0.75 * texel_size;
	float visibility = 0.0;
	visibility += sample_shadow(shadow_coord, float2(-offset, -offset), cascade);
	visibility += sample_shadow(shadow_coord, float2( offset, -offset), cascade);
	visibility += sample_shadow(shadow_coord, float2(-offset,  offset), cascade);
	visibility += sample_shadow(shadow_coord, float2( offset,  offset), cascade);
	return visibility * 0.25;
}

float4 main(varyings input) : SV_Target0 {
	fragment_view_t ubo = zest_uniforms[frag_index];

	float4 color = zest_textures[texture_index].Sample(zest_samplers[sampler_index], input.uv);
#ifdef ALPHA_TEST
	if (color.a < 0.5) {
		discard;
	}
#endif

	uint cascade = (uint)dot(float3(input.view_position.zzz < ubo.cascade_splits.xyz), float3(1.0, 1.0, 1.0));

	float3 shadow_coord = mul(zest_cascade_uniforms[cascade_index].matrices[cascade], float4(input.world_position, 1.0)).xyz;
	shadow_coord.xy = shadow_coord.xy * 0.5 + 0.5;

	float visibility = 1.0;
	if (shadow_coord.z >= 0.0 && shadow_coord.z <= 1.0) {
		if (enable_pcf != 0) {
			visibility = filter_pcf(shadow_coord, cascade, ubo.shadow_texel_size);
		} else {
			visibility = sample_shadow(shadow_coord, float2(0.0, 0.0), cascade);
		}
	}
	float shadow = lerp(ambient, 1.0, visibility);

	float3 normal = normalize(input.normal);
	float diffuse = max(dot(normal, ubo.light_direction), ambient);
	float4 out_color;
	out_color.rgb = (diffuse * color.rgb) * shadow;
	out_color.a = color.a;

	if (ubo.color_cascades == 1) {
		switch (cascade) {
			case 0:
				out_color.rgb *= float3(1.0, 0.25, 0.25);
				break;
			case 1:
				out_color.rgb *= float3(0.25, 1.0, 0.25);
				break;
			case 2:
				out_color.rgb *= float3(0.25, 0.25, 1.0);
				break;
			case 3:
				out_color.rgb *= float3(1.0, 1.0, 0.25);
				break;
		}
	}
	return out_color;
}
