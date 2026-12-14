#pragma once
#include <SDL.h>
#include <zest.h>
#include <zest_utilities.h>
#include "examples/Common/example_platform.h"

//48 bytes
struct BloomPushConstants {
	zest_uint storage_image_index;
	zest_uint source_mip_index;
	zest_uint downsample_mip_index;
	zest_uint sampler_index;
	zest_uint destination_width;
	zest_uint destination_height;
	float destination_texel_size_x;
	float destination_texel_size_y;
	float filter_offset_x;
	float filter_offset_y;
	zest_uint padding[2];
};
static_assert(sizeof(BloomPushConstants) == 48, "Must match BloomPushConstants in downsample.comp and upsample.comp");

//32 bytes
struct CompositePushConstants {
	zest_uint base_index;
	zest_uint bloom_index;
	zest_uint sampler_index;
	float bloom_strength;
	float background_color[4];
};
static_assert(sizeof(CompositePushConstants) == 32, "Must match CompositePushConstants in composite_bloom.frag");

struct RenderCacheInfo {
	bool draw_imgui;
	zest_image_handle test_texture;
};

struct render_target_app_t {
	zest_device device;
	zest_context context;
	zest_pipeline_template composite_pipeline;	//Fullscreen pipeline compositing scene and bloom
	zest_compute_handle downsampler_compute;
	zest_compute_handle upsampler_compute;
	zest_sampler_handle sampler;
	zest_uint sampler_index;
	zest_layer_handle font_layer;				//Font layer for drawing text into the HDR scene
	zest_msdf_font_t font;
	zest_font_resources_t font_resources;
	float bloom_strength;						//Multiplier applied to the upsampled bloom in the composite pass
	RenderCacheInfo cache_info;
	zest_timer_t timer;

	double mouse_x, mouse_y;
	example_options_t options;
};

void InitExample(render_target_app_t * example);
