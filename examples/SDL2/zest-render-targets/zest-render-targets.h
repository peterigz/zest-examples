#pragma once
#include <SDL.h>
#include <zest.h>
#include <zest_utilities.h>
#include "examples/Common/example_platform.h"

struct BloomPushConstants {
	zest_uint storage_image_index;
	zest_uint src_mip_index;
	zest_uint downsampler_mip_index;
	zest_uint sampler_index;
};

struct CompositePushConstants {
	zest_uint base_index;
	zest_uint bloom_index;
	zest_uint sampler_index;
	float bloom_alpha;
};

struct BloomSettings {
	float threshold;				
	float knee;
};

struct RenderCacheInfo {
	bool draw_imgui;
	zest_image_handle test_texture;
};

struct render_target_app_t {
	zest_device device;
	zest_context context;
	zest_pipeline_template composite_pipeline;		//Handle to the pipeline template we will use to composite the base and blur render targets
	zest_compute_handle downsampler_compute;
	zest_compute_handle upsampler_compute;
	zest_uint render_target_push;
	zest_sampler_handle sampler;
	zest_uint sampler_index;
	zest_layer_handle font_layer;				            //Font layer for drawing some text to the top layer
	zest_msdf_font_t font;					            //Handle to the font
	zest_font_resources_t font_resources;
	BloomSettings bloom_settings;		        //The push constants containing the bloom thresholds
	RenderCacheInfo cache_info;
	zest_timer_t timer;

	double mouse_x, mouse_y;
	double mouse_delta_x, mouse_delta_y;
	example_options_t options;
};

void InitExample(render_target_app_t * example);
