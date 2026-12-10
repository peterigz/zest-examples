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
	zest_shader_handle composite_bloom = zest_CreateShaderFromFile(example->device, ExampleShaderPath(example->device, shader_folder, "composite_bloom.frag", path, sizeof(path)), "composite_bloom_vert.spv", zest_fragment_shader, NULL, 1);

	//Composite pipeline - fullscreen pass that blends base and bloom images together.
	//No vertex input needed; the vertex shader generates a fullscreen triangle.
    example->composite_pipeline = zest_CreatePipelineTemplate(example->device, "pipeline_pass_through");
	zest_SetPipelineVertShader(example->composite_pipeline, fullscreen_vert);
	zest_SetPipelineFragShader(example->composite_pipeline, composite_bloom);
    zest_SetPipelineBlend(example->composite_pipeline, zest_AdditiveBlendState());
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

//Final composite pass - draws a fullscreen triangle that samples both the base (downsampled)
//and bloom (upsampled) images, blending them together with additive blending.
void zest_DrawRenderTarget(zest_command_list command_list, void *user_data) {
    render_target_app_t *example = (render_target_app_t*)user_data;
	zest_resource_node downsampler = zest_GetPassInputResource(command_list, "Downsampler");
	zest_resource_node render_target = zest_GetPassInputResource(command_list, "Upsampler");

	//Get bindless descriptor indices for both render targets to pass to the shader
	zest_uint up_bindless_index = zest_GetTransientSampledImageBindlessIndex(command_list, render_target, zest_texture_2d_binding);
	zest_uint down_bindless_index = zest_GetTransientSampledImageBindlessIndex(command_list, downsampler, zest_texture_2d_binding);

	zest_cmd_SetScreenSizedViewport(command_list, 0.f, 1.f);

	zest_pipeline pipeline = zest_GetPipeline(example->composite_pipeline, command_list);
	zest_cmd_BindPipeline(command_list, pipeline);

	CompositePushConstants push;
	push.base_index = down_bindless_index;
	push.bloom_index = up_bindless_index;
	push.bloom_alpha = example->bloom_settings.threshold;
	push.sampler_index = example->sampler_index;

	zest_cmd_SendPushConstants(command_list, &push, sizeof(CompositePushConstants));

	//Draw fullscreen triangle (3 vertices, no vertex buffer needed)
	zest_cmd_Draw(command_list, 3, 1, 0, 0);

}

//Progressively downsample the image through mip levels.
//Each dispatch reads from the previous mip and writes to the next smaller mip,
//with barriers between each level to ensure the write completes before the next read.
void zest_DownsampleCompute(zest_command_list command_list, void* user_data) {
	render_target_app_t* example = (render_target_app_t*)user_data;
	zest_resource_node downsampler_target = zest_GetPassInputResource(command_list, "Downsampler");

	//Each mip level gets its own bindless index for reading (sampled) and writing (storage)
	zest_uint* sampler_mip_indices = zest_GetTransientSampledMipBindlessIndexes(command_list, downsampler_target, zest_texture_2d_binding);
	zest_uint* storage_mip_indices = zest_GetTransientSampledMipBindlessIndexes(command_list, downsampler_target, zest_storage_image_binding);

	BloomPushConstants push = { 0 };

	zest_uint current_width = zest_GetResourceWidth(downsampler_target);
	zest_uint current_height = zest_GetResourceHeight(downsampler_target);

	const zest_uint local_size_x = 8;
	const zest_uint local_size_y = 8;

	zest_compute downsampler_compute = zest_GetCompute(example->downsampler_compute);

	zest_cmd_BindComputePipeline(command_list, downsampler_compute);
	push.sampler_index = example->sampler_index;

	//Iterate from mip 1 to the smallest mip, halving resolution each step
	zest_uint mip_levels = zest_GetResourceMipLevels(downsampler_target);
	for (zest_uint mip_index = 1; mip_index != mip_levels; ++mip_index) {
		zest_BeginGPUProfile(command_list, "Downsampler Mip %i", mip_index);
		push.src_mip_index = sampler_mip_indices[mip_index - 1];
		push.storage_image_index = storage_mip_indices[mip_index];

		zest_uint group_count_x = (current_width + local_size_x - 1) / local_size_x;
		zest_uint group_count_y = (current_height + local_size_y - 1) / local_size_y;

		current_width = ZEST__MAX(1u, current_width >> 1);
		current_height = ZEST__MAX(1u, current_height >> 1);

		zest_cmd_SendPushConstants(command_list, &push, sizeof(BloomPushConstants));

		zest_cmd_DispatchCompute(command_list, group_count_x, group_count_y, 1);
		if (mip_index < mip_levels - 1) {
			//Barrier ensures this mip write is visible before the next level reads it
			zest_cmd_InsertComputeImageBarrier(command_list, downsampler_target, mip_index);
		}
		zest_EndGPUProfile(command_list);
	}
}

//Progressively upsample from the smallest mip back to full resolution.
//Starts by copying the smallest downsampled mip, then blends each level back up,
//combining with the corresponding downsample mip for detail preservation.
void zest_UpsampleCompute(zest_command_list command_list, void *user_data) {
	render_target_app_t *example = (render_target_app_t *)user_data;
	zest_resource_node upsampler_target = zest_GetPassOutputResource(command_list, "Upsampler");
	zest_resource_node downsampler_target = zest_GetPassInputResource(command_list, "Downsampler");

	zest_uint *sampler_mip_indices = zest_GetTransientSampledMipBindlessIndexes(command_list, upsampler_target, zest_texture_2d_binding);
	zest_uint *storage_mip_indices = zest_GetTransientSampledMipBindlessIndexes(command_list, upsampler_target, zest_storage_image_binding);
	zest_uint *downsampler_mip_indices = zest_GetTransientSampledMipBindlessIndexes(command_list, downsampler_target, zest_texture_2d_binding);

	BloomPushConstants push = { 0 };

	const zest_uint local_size_x = 8;
	const zest_uint local_size_y = 8;

	zest_uint mip_levels = zest_GetResourceMipLevels(upsampler_target);
	zest_uint mip_to_blit = mip_levels - 1;

	//Seed the upsampler with the smallest downsampled mip as the starting point
	zest_cmd_CopyImageMip(command_list, downsampler_target, upsampler_target, mip_to_blit, zest_shader_compute_stage);

	zest_compute upsampler_compute = zest_GetCompute(example->upsampler_compute);

	zest_cmd_BindComputePipeline(command_list, upsampler_compute);

	zest_uint resource_width = zest_GetResourceWidth(upsampler_target);
	zest_uint resource_height = zest_GetResourceHeight(upsampler_target);
	push.sampler_index = example->sampler_index;

	//Walk back up from smallest to largest mip, doubling resolution each step
	for (int mip_index = mip_levels - 2; mip_index >= 0; --mip_index) {
		zest_BeginGPUProfile(command_list, "Upsampler Mip %i", mip_index);
		zest_uint current_width = ZEST__MAX(1u, resource_width >> mip_index);
		zest_uint current_height = ZEST__MAX(1u, resource_height >> mip_index);
		push.src_mip_index = sampler_mip_indices[mip_index + 1];
		push.storage_image_index = storage_mip_indices[mip_index];
		push.downsampler_mip_index = downsampler_mip_indices[mip_index + 1];

		zest_uint group_count_x = (current_width + local_size_x - 1) / local_size_x;
		zest_uint group_count_y = (current_height + local_size_y - 1) / local_size_y;

		zest_cmd_SendPushConstants(command_list, &push, sizeof(BloomPushConstants));

		zest_cmd_DispatchCompute(command_list, group_count_x, group_count_y, 1);
		if (mip_index > 0) {
			zest_cmd_InsertComputeImageBarrier(command_list, upsampler_target, mip_index);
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

			//Mouse X controls bloom threshold, mouse Y controls knee (soft transition width)
			float threshold = (float)example->mouse_x / zest_ScreenWidthf(example->context);
			float knee = (float)example->mouse_y / zest_ScreenHeightf(example->context);
			knee = ZEST__CLAMP(knee, 0.f, 1.f) * .5f;
			threshold = ZEST__CLAMP(threshold, 0.f, 2.f);

			example->bloom_settings.threshold = threshold;
			example->bloom_settings.knee = knee;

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

			//HDR render target with 7 mip levels for the bloom down/up sample chain
			zest_image_resource_info_t image_info = {
				zest_format_r16g16b16a16_sfloat,
				zest_resource_usage_hint_copyable,
				zest_ScreenWidth(example->context),
				zest_ScreenHeight(example->context),
				7
			};

			zest_frame_graph_cache_key_t cache_key = {};
			cache_key = zest_InitialiseCacheKey(example->context, &example->cache_info, sizeof(RenderCacheInfo));

			//Build the frame graph for the bloom pipeline:
			//  Upload font data -> Render text to HDR target -> Downsample -> Upsample -> Composite to swapchain
			zest_SetSwapchainClearColor(example->context, 0.f, .1f, .2f, 1.f);
			ZEST_CPU_PROFILE_BEGIN(example->context, "Get Cached Graph");
			zest_frame_graph frame_graph = zest_GetCachedFrameGraph(example->context, &cache_key);
			ZEST_CPU_PROFILE_END(example->context);
			if (!frame_graph) {
				if (zest_BeginFrameGraph(example->context, "Bloom Example Render Graph", &cache_key)) {

					//Transient resources - created and destroyed within the frame
					zest_resource_node font_layer_resources = zest_AddTransientLayerResource("Font resources", font_layer, false);
					zest_resource_node downsampler = zest_AddTransientImageResource("Downsampler", &image_info);
					zest_resource_node upsampler = zest_AddTransientImageResource("Upsampler", &image_info);
					zest_ImportSwapchainResource();

					//---------------------------------Transfer Pass----------------------------------------------------
					//Upload font vertex/index data to GPU
					zest_BeginTransferPass("Upload Font Data"); {
						zest_ConnectOutput(font_layer_resources);
						zest_SetPassTask(zest_UploadInstanceLayerData, font_layer);
						zest_EndPass();
					}
					//--------------------------------------------------------------------------------------------------

					//---------------------------------Draw Base Pass---------------------------------------------------
					//Render font text into the HDR downsampler target
					zest_BeginRenderPass("Graphics Pass"); {
						zest_ConnectInput(font_layer_resources);
						zest_ConnectOutput(downsampler);
						zest_SetPassTask(zest_DrawInstanceLayer, font_layer);
						zest_EndPass();
					}
					//--------------------------------------------------------------------------------------------------

					//---------------------------------Downsample Pass--------------------------------------------------
					//Progressively blur by downsampling through mip chain
					zest_BeginComputePass("Downsampler Pass"); {
						zest_ConnectInput(downsampler);
						zest_ConnectOutput(downsampler);
						zest_SetPassTask(zest_DownsampleCompute, example);
						zest_EndPass();
					}
					//--------------------------------------------------------------------------------------------------

					//---------------------------------Upsample Pass----------------------------------------------------
					//Reconstruct bloom by upsampling back through mip chain
					zest_BeginComputePass("Upsampler Pass"); {
						zest_ConnectInput(downsampler);
						//Each dispatch samples the mip below the one it writes, so the upsampler is read as well as written
						zest_ConnectInput(upsampler);
						zest_ConnectOutput(upsampler);
						zest_SetPassTask(zest_UpsampleCompute, example);
						zest_EndPass();
					}
					//--------------------------------------------------------------------------------------------------

					//---------------------------------Render Pass------------------------------------------------------
					//Composite base + bloom onto the swapchain with additive blending
					zest_BeginRenderPass("Final Render"); {
						zest_ConnectInput(upsampler);
						zest_ConnectInput(downsampler);
						zest_ConnectSwapChainOutput();
						zest_SetPassTask(zest_DrawRenderTarget, example);
						zest_EndPass();
					}
					//--------------------------------------------------------------------------------------------------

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
