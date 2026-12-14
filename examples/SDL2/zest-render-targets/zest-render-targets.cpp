#define ZEST_IMPLEMENTATION
#ifdef ZEST_ENABLE_VULKAN
#define ZEST_VULKAN_IMPLEMENTATION
#endif
#ifdef ZEST_ENABLE_D3D12
#define ZEST_D3D12_IMPLEMENTATION
#endif
#ifdef ZEST_ENABLE_METAL
#define ZEST_METAL_IMPLEMENTATION
#endif
#define ZEST_MSDF_IMPLEMENTATION
#include "zest-render-targets.h"
#include <zest.h>
#include <zest_utilities.h>

/*
Example show how to do bloom/blur with down/up sampling in a compute shader rendering and reading from 
multiple render targets before outputting to the swapchain.
*/

void InitExample(render_target_app_t *example) {

	//Create a sampler for texture sampling in shaders
	zest_sampler_info_t sampler_info = zest_CreateSamplerInfo();
	example->sampler = zest_CreateSampler(example->device, &sampler_info);
	zest_sampler sampler = zest_GetSampler(example->sampler);
	example->sampler_index = zest_AcquireSamplerIndex(example->device, sampler);

	//Load compute shaders for bloom down/up sampling and the composite pass-through shaders, in GLSL on Vulkan and HLSL on D3D12
	const char *shader_folder = "examples/SDL2/zest-render-targets/shaders";
	char path[256];
	zest_shader_handle downsampler_shader = zest_CreateShaderFromFile(example->device, ExampleShaderPath(example->device, shader_folder, "downsample.comp", path, sizeof(path)), "downsample_comp.spv", zest_compute_shader, NULL, 1);
	zest_shader_handle upsampler_shader = zest_CreateShaderFromFile(example->device, ExampleShaderPath(example->device, shader_folder, "upsample.comp", path, sizeof(path)), "upsample_comp.spv", zest_compute_shader, NULL, 1);
	zest_shader_handle fullscreen_vert = zest_CreateShaderFromFile(example->device, ExampleShaderPath(example->device, shader_folder, "fullscreen.vert", path, sizeof(path)), "fullscreen_vert.spv", zest_vertex_shader, NULL, 1);
	zest_shader_handle composite_bloom = zest_CreateShaderFromFile(example->device, ExampleShaderPath(example->device, shader_folder, "composite_bloom.frag", path, sizeof(path)), "composite_bloom_frag.spv", zest_fragment_shader, NULL, 1);

	//Composite pipeline - fullscreen opaque pass combining background, scene, and half-resolution bloom
	example->composite_pipeline = zest_CreatePipelineTemplate(example->device, "pipeline_pass_through");
	zest_SetPipelineVertShader(example->composite_pipeline, fullscreen_vert);
	zest_SetPipelineFragShader(example->composite_pipeline, composite_bloom);
	zest_SetPipelineBlend(example->composite_pipeline, zest_BlendStateOpaque());
	zest_SetPipelineDisableVertexInput(example->composite_pipeline);

	//Load or generate an MSDF font for rendering text
	if (!zest__file_exists("examples/assets/Lato-Regular.msdf")) {
		example->font = zest_CreateMSDF(example->context, "examples/assets/Lato-Regular.ttf", example->sampler_index, 64.f, 4.f);
		zest_SaveMSDF(&example->font, "examples/assets/Lato-Regular.msdf");
	} else {
		example->font = zest_LoadMSDF(example->context, "examples/assets/Lato-Regular.msdf", example->sampler_index);
	}

	char vert_path[256];
	char frag_path[256];
	ExampleShaderPath(example->device, "examples/assets/shaders", "font.vert", vert_path, sizeof(vert_path));
	ExampleShaderPath(example->device, "examples/assets/shaders", "font.frag", frag_path, sizeof(frag_path));
	example->font_resources = zest_CreateFontResources(example->context, vert_path, frag_path);
	example->font_layer = zest_CreateFontLayer(example->context, "MSDF Font Example Layer", 500);

	//Create compute pipelines for the bloom down/up sampling passes
	example->downsampler_compute = zest_CreateCompute(example->device, "Downsampler Compute", downsampler_shader);
	example->upsampler_compute = zest_CreateCompute(example->device, "Upsampler Compute", upsampler_shader);
}

//Final composite pass - samples the full-resolution scene and half-resolution bloom mip 0 onto the swapchain
void zest_DrawRenderTarget(zest_command_list command_list, void *user_data) {
	render_target_app_t *example = (render_target_app_t *)user_data;
	zest_resource_node scene_target = zest_GetPassInputResource(command_list, "Scene");
	zest_resource_node bloom_target = zest_GetPassInputResource(command_list, "Bloom Upsample");

	zest_uint base_bindless_index = zest_GetTransientSampledImageBindlessIndex(command_list, scene_target, zest_texture_2d_binding);
	zest_uint bloom_bindless_index = zest_GetTransientSampledImageBindlessIndex(command_list, bloom_target, zest_texture_2d_binding);

	zest_cmd_SetScreenSizedViewport(command_list, 0.f, 1.f);

	zest_pipeline pipeline = zest_GetPipeline(example->composite_pipeline, command_list);
	zest_cmd_BindPipeline(command_list, pipeline);

	CompositePushConstants push = {};
	push.base_index = base_bindless_index;
	push.bloom_index = bloom_bindless_index;
	push.sampler_index = example->sampler_index;
	push.bloom_strength = example->bloom_strength;
	push.background_color[0] = 0.f;
	push.background_color[1] = .1f;
	push.background_color[2] = .2f;
	push.background_color[3] = 1.f;

	zest_cmd_SendPushConstants(command_list, &push, sizeof(CompositePushConstants));

	//Draw fullscreen triangle (3 vertices, no vertex buffer needed)
	zest_cmd_Draw(command_list, 3, 1, 0, 0);
}

//Single-pass bloom compute: downsamples the scene through a half-resolution mip chain, then upsamples back to half resolution
void zest_BloomCompute(zest_command_list command_list, void *user_data) {
	render_target_app_t *example = (render_target_app_t *)user_data;
	zest_resource_node scene_target = zest_GetPassInputResource(command_list, "Scene");
	zest_resource_node downsample_target = zest_GetPassInputResource(command_list, "Bloom Downsample");
	zest_resource_node upsample_target = zest_GetPassOutputResource(command_list, "Bloom Upsample");

	const zest_uint local_size_x = 8;
	const zest_uint local_size_y = 8;

	zest_uint scene_bindless_index = zest_GetTransientSampledImageBindlessIndex(command_list, scene_target, zest_texture_2d_binding);
	zest_uint scene_width = zest_GetResourceWidth(scene_target);
	zest_uint scene_height = zest_GetResourceHeight(scene_target);

	zest_uint bloom_width = zest_GetResourceWidth(downsample_target);
	zest_uint bloom_height = zest_GetResourceHeight(downsample_target);
	zest_uint downsample_mip_levels = zest_GetResourceMipLevels(downsample_target);
	zest_uint upsample_mip_levels = zest_GetResourceMipLevels(upsample_target);

	zest_compute downsample_compute = zest_GetCompute(example->downsampler_compute);
	zest_cmd_BindComputePipeline(command_list, downsample_compute);

	BloomPushConstants push = {};
	push.sampler_index = example->sampler_index;

	if (downsample_mip_levels == 1) {
		//Window is too small for a mip chain, so downsample straight into the upsample output
		push.source_mip_index = scene_bindless_index;
		push.storage_image_index = zest_GetTransientSampledImageBindlessIndex(command_list, upsample_target, zest_storage_image_binding);
		push.destination_width = bloom_width;
		push.destination_height = bloom_height;
		push.destination_texel_size_x = 1.f / (float)bloom_width;
		push.destination_texel_size_y = 1.f / (float)bloom_height;
		push.filter_offset_x = 1.f / (float)scene_width;
		push.filter_offset_y = 1.f / (float)scene_height;
		zest_cmd_SendPushConstants(command_list, &push, sizeof(BloomPushConstants));
		zest_cmd_DispatchCompute(command_list, (bloom_width + local_size_x - 1) / local_size_x, (bloom_height + local_size_y - 1) / local_size_y, 1);
		return;
	}

	zest_uint *downsample_sampler_indices = zest_GetTransientSampledMipBindlessIndexes(command_list, downsample_target, zest_texture_2d_binding);
	zest_uint *downsample_storage_indices = zest_GetTransientSampledMipBindlessIndexes(command_list, downsample_target, zest_storage_image_binding);

	zest_uint upsample_single_storage_index = 0;
	zest_uint *upsample_sampler_indices = NULL;
	zest_uint *upsample_storage_indices = NULL;
	if (upsample_mip_levels > 1) {
		upsample_sampler_indices = zest_GetTransientSampledMipBindlessIndexes(command_list, upsample_target, zest_texture_2d_binding);
		upsample_storage_indices = zest_GetTransientSampledMipBindlessIndexes(command_list, upsample_target, zest_storage_image_binding);
	} else {
		upsample_single_storage_index = zest_GetTransientSampledImageBindlessIndex(command_list, upsample_target, zest_storage_image_binding);
		upsample_storage_indices = &upsample_single_storage_index;
	}

	zest_uint source_width = scene_width;
	zest_uint source_height = scene_height;
	for (zest_uint mip_index = 0; mip_index != downsample_mip_levels; ++mip_index) {
		zest_uint destination_width = ZEST__MAX(1u, bloom_width >> mip_index);
		zest_uint destination_height = ZEST__MAX(1u, bloom_height >> mip_index);

		zest_BeginGPUProfile(command_list, "Downsample Mip %u", mip_index);
		push.source_mip_index = mip_index == 0 ? scene_bindless_index : downsample_sampler_indices[mip_index - 1];
		push.storage_image_index = downsample_storage_indices[mip_index];
		push.destination_width = destination_width;
		push.destination_height = destination_height;
		push.destination_texel_size_x = 1.f / (float)destination_width;
		push.destination_texel_size_y = 1.f / (float)destination_height;
		push.filter_offset_x = 1.f / (float)source_width;
		push.filter_offset_y = 1.f / (float)source_height;

		zest_uint group_count_x = (destination_width + local_size_x - 1) / local_size_x;
		zest_uint group_count_y = (destination_height + local_size_y - 1) / local_size_y;

		zest_cmd_SendPushConstants(command_list, &push, sizeof(BloomPushConstants));
		zest_cmd_DispatchCompute(command_list, group_count_x, group_count_y, 1);
		//Every downsampled mip is sampled later by either the next downsample mip or the upsample chain
		zest_cmd_InsertComputeImageBarrier(command_list, downsample_target, mip_index);
		zest_EndGPUProfile(command_list);

		source_width = destination_width;
		source_height = destination_height;
	}

	zest_compute upsample_compute = zest_GetCompute(example->upsampler_compute);
	zest_cmd_BindComputePipeline(command_list, upsample_compute);

	zest_uint deepest_upsample_mip = downsample_mip_levels - 2;
	for (int mip_index = (int)deepest_upsample_mip; mip_index >= 0; --mip_index) {
		zest_uint destination_width = ZEST__MAX(1u, bloom_width >> mip_index);
		zest_uint destination_height = ZEST__MAX(1u, bloom_height >> mip_index);
		zest_uint upsample_source_width = ZEST__MAX(1u, bloom_width >> (mip_index + 1));
		zest_uint upsample_source_height = ZEST__MAX(1u, bloom_height >> (mip_index + 1));

		zest_BeginGPUProfile(command_list, "Upsample Mip %i", mip_index);
		//The first upsample reads the smallest downsampled mip directly, avoiding a mip copy
		push.source_mip_index = (zest_uint)mip_index == deepest_upsample_mip ? downsample_sampler_indices[mip_index + 1] : upsample_sampler_indices[mip_index + 1];
		push.storage_image_index = upsample_storage_indices[mip_index];
		push.downsample_mip_index = downsample_sampler_indices[mip_index];
		push.destination_width = destination_width;
		push.destination_height = destination_height;
		push.destination_texel_size_x = 1.f / (float)destination_width;
		push.destination_texel_size_y = 1.f / (float)destination_height;
		push.filter_offset_x = .5f / (float)upsample_source_width;
		push.filter_offset_y = .5f / (float)upsample_source_height;

		zest_uint group_count_x = (destination_width + local_size_x - 1) / local_size_x;
		zest_uint group_count_y = (destination_height + local_size_y - 1) / local_size_y;

		zest_cmd_SendPushConstants(command_list, &push, sizeof(BloomPushConstants));
		zest_cmd_DispatchCompute(command_list, group_count_x, group_count_y, 1);
		if (mip_index > 0) {
			zest_cmd_InsertComputeImageBarrier(command_list, upsample_target, (zest_uint)mip_index);
		}
		zest_EndGPUProfile(command_list);
	}
}

void UpdateMouse(render_target_app_t *app) {
	int mouse_x, mouse_y;
	SDL_GetMouseState(&mouse_x, &mouse_y);
	app->mouse_x = (float)mouse_x;
	app->mouse_y = (float)mouse_y;

	int global_x, global_y;
	SDL_GetGlobalMouseState(&global_x, &global_y);

	int window_x, window_y;
	SDL_GetWindowPosition((SDL_Window*)zest_Window(app->context), &window_x, &window_y);

	app->mouse_x = global_x - window_x;
	app->mouse_y = global_y - window_y;
}

int PollSDLEvents(zest_context context, SDL_Event *event) {
	int running = 1;
	while (SDL_PollEvent(event)) {
		if (event->type == SDL_QUIT) {
			running = 0;
		}
		if (event->type == SDL_WINDOWEVENT && event->window.event == SDL_WINDOWEVENT_CLOSE && event->window.windowID == SDL_GetWindowID((SDL_Window*)zest_Window(context))) {
			running = 0;
		}
	}
	return running;
}

void Mainloop(render_target_app_t *example) {
	zest_microsecs running_time = zest_Microsecs();
	zest_microsecs frame_time = 0;
	zest_uint frame_count = 0;
	zest_uint fps = 0;
	int running = 1;
	int frame = 0;
	SDL_Event event;

	while (running && !ExampleFrameLimitReached(&example->options, frame)) {
		++frame;
		running = PollSDLEvents(example->context, &event);
		zest_microsecs current_frame_time = zest_Microsecs() - running_time;
		running_time = zest_Microsecs();
		frame_time += current_frame_time;
		frame_count += 1;
		if (frame_time >= ZEST_MICROSECS_SECOND) {
			frame_time -= ZEST_MICROSECS_SECOND;
			fps = frame_count;
			frame_count = 0;
		}

		zest_UpdateDevice(example->device);

		UpdateMouse(example);
		
		zest_layer font_layer = zest_GetLayer(example->font_layer);

		if (zest_BeginFrame(example->context)) {

			//Mouse X controls bloom strength
			float bloom_strength = (float)example->mouse_x / zest_ScreenWidthf(example->context);
			example->bloom_strength = ZEST__CLAMP(bloom_strength, 0.f, 2.f);

			//Draw some colored text lines to demonstrate the bloom effect on rendered content
			zest_SetMSDFFontDrawing(font_layer, &example->font, &example->font_resources);
			zest_SetLayerColor(font_layer, 255, 100, 255, 255);
			zest_DrawMSDFText(font_layer,  zest_ScreenWidth(example->context) * .5f, zest_ScreenHeightf(example->context) * .15f, .5f, .5f, 1.f, 0.f, "Basic Bloom Effect ...");
			zest_SetLayerColor(font_layer, 50, 255, 50, 255);
			zest_DrawMSDFText(font_layer,  zest_ScreenWidth(example->context) * .5f, zest_ScreenHeightf(example->context) * .35f, .5f, .5f, 1.f, 0.f, "Using down/up sampling");
			zest_SetLayerColor(font_layer, 50, 50, 255, 255);
			zest_DrawMSDFText(font_layer,  zest_ScreenWidth(example->context) * .5f, zest_ScreenHeightf(example->context) * .55f, .5f, .5f, 1.f, 0.f, "No thresholding just as is");
			zest_SetLayerColor(font_layer, 255, 50, 50, 255);
			zest_DrawMSDFText(font_layer, zest_ScreenWidth(example->context) * .5f, zest_ScreenHeightf(example->context) * .75f, .5f, .5f, 1.f, 0.f, "FPS: %u", fps);

			zest_uint screen_width = zest_ScreenWidth(example->context);
			zest_uint screen_height = zest_ScreenHeight(example->context);
			zest_uint bloom_width = ZEST__MAX(1u, screen_width >> 1);
			zest_uint bloom_height = ZEST__MAX(1u, screen_height >> 1);
			zest_uint max_mip_levels = 1;
			zest_uint max_dimension = ZEST__MAX(bloom_width, bloom_height);
			while (max_dimension > 1) {
				max_dimension >>= 1;
				++max_mip_levels;
			}
			zest_uint bloom_mip_levels = ZEST__MIN(6u, max_mip_levels);
			zest_uint bloom_upsample_mip_levels = ZEST__MAX(1u, bloom_mip_levels - 1);

			//1-mip HDR scene target plus half-resolution bloom mip pyramids
			zest_image_resource_info_t scene_info = {
				zest_format_r16g16b16a16_sfloat,
				zest_resource_usage_hint_none,
				screen_width,
				screen_height,
				1
			};
			zest_image_resource_info_t bloom_downsample_info = {
				zest_format_r16g16b16a16_sfloat,
				zest_resource_usage_hint_none,
				bloom_width,
				bloom_height,
				bloom_mip_levels
			};
			zest_image_resource_info_t bloom_upsample_info = {
				zest_format_r16g16b16a16_sfloat,
				zest_resource_usage_hint_none,
				bloom_width,
				bloom_height,
				bloom_upsample_mip_levels
			};

			zest_frame_graph_cache_key_t cache_key = {};
			cache_key = zest_InitialiseCacheKey(example->context, &example->cache_info, sizeof(RenderCacheInfo));

			//Build the frame graph: Upload font data -> Render text to HDR scene -> Bloom downsample/upsample -> Composite
			zest_SetSwapchainClearColor(example->context, 0.f, .1f, .2f, 1.f);
			ZEST_CPU_PROFILE_BEGIN(example->context, "Get Cached Graph");
			zest_frame_graph frame_graph = zest_GetCachedFrameGraph(example->context, &cache_key);
			ZEST_CPU_PROFILE_END(example->context);
			if (!frame_graph) {
				if (zest_BeginFrameGraph(example->context, "Bloom Example Render Graph", &cache_key)) {

					zest_resource_node font_layer_resources = zest_AddTransientLayerResource("Font resources", font_layer, false);
					zest_resource_node scene = zest_AddTransientImageResource("Scene", &scene_info);
					zest_resource_node bloom_downsample = zest_AddTransientImageResource("Bloom Downsample", &bloom_downsample_info);
					zest_resource_node bloom_upsample = zest_AddTransientImageResource("Bloom Upsample", &bloom_upsample_info);
					zest_ImportSwapchainResource();

					zest_BeginTransferPass("Upload Font Data"); {
						zest_ConnectOutput(font_layer_resources);
						zest_SetPassTask(zest_UploadInstanceLayerData, font_layer);
						zest_EndPass();
					}

					zest_BeginRenderPass("Graphics Pass"); {
						zest_ConnectInput(font_layer_resources);
						zest_ConnectOutput(scene);
						zest_SetPassTask(zest_DrawInstanceLayer, font_layer);
						zest_EndPass();
					}

					zest_BeginComputePass("Bloom Pass"); {
						zest_ConnectInput(scene);
						zest_ConnectInput(bloom_downsample);
						zest_ConnectOutput(bloom_downsample);
						zest_ConnectInput(bloom_upsample);
						zest_ConnectOutput(bloom_upsample);
						zest_SetPassTask(zest_BloomCompute, example);
						zest_EndPass();
					}

					zest_BeginRenderPass("Final Render"); {
						zest_ConnectInput(scene);
						zest_ConnectInput(bloom_upsample);
						zest_ConnectSwapChainOutput();
						zest_SetPassTask(zest_DrawRenderTarget, example);
						zest_EndPass();
					}

					frame_graph = zest_EndFrameGraph();
				}
			}
			zest_EndFrame(example->context, frame_graph);
		}
		//Resize layers and update font projection when the window is resized
		if (zest_SwapchainWasRecreated(example->context)) {
			zest_SetLayerSizeToSwapchain(font_layer);
			zest_UpdateFontTransform(&example->font);
		}
	}

}

int main(int argc, char *argv[]) {
	render_target_app_t app = {};
	//--vulkan, --d3d12, --validate, --validate-sync and --frames N, see examples/Common/example_platform.h
	app.options = ParseExampleOptions(argc, argv);

	zest_create_context_info_t create_info = zest_CreateContextInfo();
	/*
	ZEST__FLAG(create_info.flags, zest_context_init_flag_debug_overlay);
	ZEST__FLAG(create_info.flags, zest_context_init_flag_gpu_profiling);
	ZEST__FLAG(create_info.flags, zest_context_init_flag_cpu_profiling);
	*/

	//Create a window using SDL2 before device creation (needed for Vulkan extensions)
	zest_window_data_t window_data = zest_implsdl2_CreateWindow(50, 50, 1280, 768, 0, "Render Targets");

	//Create the device for the chosen backend, and the context
	app.device = CreateExampleDevice(&window_data, &app.options, 0);
	if (!app.device) {
		return 1;
	}
	app.context = zest_CreateContext(app.device, &window_data, &create_info);

	InitExample(&app);

	Mainloop(&app);

	//Cleanup
	zest_FreeFont(&app.font);

	return FinishExample(app.device, &app.options);
}
