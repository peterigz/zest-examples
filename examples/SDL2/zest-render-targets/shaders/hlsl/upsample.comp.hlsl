cbuffer zest_push : register(b0, space0) {
	uint storage_image_index;
	uint source_mip_index;
	uint downsample_mip_index;
	uint sampler_index;
	uint destination_width;
	uint destination_height;
	float destination_texel_size_x;
	float destination_texel_size_y;
	float filter_offset_x;
	float filter_offset_y;
	uint padding0;
	uint padding1;
};

SamplerState zest_samplers[] : register(s0, space100);
Texture2D zest_textures[] : register(t0, space101);
RWTexture2D<float4> zest_images[] : register(u0, space106);

[numthreads(8, 8, 1)]
void main(uint3 thread_id : SV_DispatchThreadID) {
	if (thread_id.x >= destination_width || thread_id.y >= destination_height) {
		return;
	}

	float2 uv = (float2(thread_id.xy) + 0.5) * float2(destination_texel_size_x, destination_texel_size_y);
	float2 offset = float2(filter_offset_x, filter_offset_y);
	Texture2D source_texture = zest_textures[source_mip_index];
	SamplerState linear_sampler = zest_samplers[sampler_index];

	//4-tap bilinear tent upsample with half a source texel offset
	float3 upsample = source_texture.SampleLevel(linear_sampler, uv + float2(-offset.x, -offset.y), 0).rgb;
	upsample += source_texture.SampleLevel(linear_sampler, uv + float2( offset.x, -offset.y), 0).rgb;
	upsample += source_texture.SampleLevel(linear_sampler, uv + float2(-offset.x,  offset.y), 0).rgb;
	upsample += source_texture.SampleLevel(linear_sampler, uv + float2( offset.x,  offset.y), 0).rgb;
	upsample *= 0.25;

	//Exact 1:1 load from the matching-resolution mip in the downsample chain
	float3 downsample_color = zest_textures[downsample_mip_index].Load(int3(thread_id.xy, 0)).rgb;

	zest_images[storage_image_index][int2(thread_id.xy)] = float4(upsample + downsample_color, 1.0);
}
