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
#define ZEST_ALL_UTILITIES_IMPLEMENTATION
#define ZEST_TEST_MODE
#include "zest-shadow-mapping.h"
#include "zest.h"
#include "zest_utilities.h"
#include "imgui_internal.h"
#include "examples/Common/sdl_controls.cpp"
#include "examples/Common/sdl_events.cpp"

/*
Basic Shadow Mapping Example
Recreated from Sascha Willems "Shadow mapping for directional light sources"
https://github.com/SaschaWillems/Vulkan/tree/master/examples/shadowmapping

This example demonstrates:
- Basic shadow mapping with a single depth pass for directional lights
- Depth bias to prevent shadow acne artifacts
- Optional PCF (Percentage Closer Filtering) for soft shadow edges
- Frame graph with transfer, shadow, scene, and ImGui passes
- Transient depth resources for shadow map and scene depth buffer
- Instanced mesh rendering with custom instance data
*/

void InitShadowMappingExample(ShadowMappingExample *app) {
	//Initialise Dear ImGui
	zest_imgui_Initialise(app->context, &app->imgui, zest_implsdl2_DestroyWindow);
	InitImGuiSDL2ForDevice(app->device, (SDL_Window *)zest_Window(app->context));
	zest_imgui_DarkStyle(&app->imgui);

	ImGuiIO& io = ImGui::GetIO();
	io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
	io.Fonts->Clear();
	float font_size = 16.f;
	ImFontConfig config;
	config.PixelSnapH = true;
	io.Fonts->AddFontFromFileTTF("examples/assets/Lato-Regular.ttf", font_size);

	//Setup free-look camera
	app->camera = zest_CreateCamera();
	float position[3] = { 6.f, 6.f, 7.5f };
	zest_CameraPosition(&app->camera, position);
	zest_CameraSetFoV(&app->camera, 60.f);
	zest_CameraSetYaw(&app->camera, -135.f);
	zest_CameraSetPitch(&app->camera, -27.f);
	zest_CameraUpdateFront(&app->camera);
	app->new_camera_position = app->camera.position;
	app->old_camera_position = app->camera.position;

	app->timer = zest_CreateTimer(60);

	//Create uniform buffers:
	//- view_buffer: camera matrices and light info for scene rendering
	//- offscreen_uniform_buffer: light's view-projection matrix for shadow pass
	app->view_buffer = zest_CreateUniformBuffer(app->context, "View", sizeof(uniform_buffer_data_t));
	app->offscreen_uniform_buffer = zest_CreateUniformBuffer(app->context, "Offscreen", sizeof(uniform_data_offscreen_t));

	//Create sampler for shadow map sampling
	zest_sampler_info_t sampler_info = zest_CreateSamplerInfo();
	app->sampler_2d = zest_CreateSampler(app->device, &sampler_info);
	zest_sampler sampler_2d = zest_GetSampler(app->sampler_2d);
	app->scene_push.sampler_index = zest_AcquireSamplerIndex(app->device, sampler_2d);

	//Load shaders for scene rendering and shadow depth pass
	const char *shader_folder = "examples/SDL2/zest-shadow-mapping/shaders";
	char path[256];
	zest_shader_handle scene_vert = zest_CreateShaderFromFile(app->device, ExampleShaderPath(app->device, shader_folder, "scene.vert", path, sizeof(path)), "scene_vert.spv", zest_vertex_shader, NULL, true);
	zest_shader_handle scene_frag = zest_CreateShaderFromFile(app->device, ExampleShaderPath(app->device, shader_folder, "scene.frag", path, sizeof(path)), "scene_frag.spv", zest_fragment_shader, NULL, true);
	zest_shader_handle offscreen_vert = zest_CreateShaderFromFile(app->device, ExampleShaderPath(app->device, shader_folder, "offscreen.vert", path, sizeof(path)), "offscreen_vert.spv", zest_vertex_shader, NULL, true);

	//Main scene pipeline with instanced mesh rendering
	app->mesh_pipeline = zest_CreatePipelineTemplate(app->device, "pipeline_mesh_instance");
	zest_AddVertexInputBindingDescription(app->mesh_pipeline, 0, sizeof(zest_vertex_t), zest_input_rate_vertex);
	zest_AddVertexInputBindingDescription(app->mesh_pipeline, 1, sizeof(mesh_instance_t), zest_input_rate_instance);
	zest_AddVertexAttribute(app->mesh_pipeline, 0, 0, zest_format_r32g32b32_sfloat, 0);
	zest_AddVertexAttribute(app->mesh_pipeline, 0, 1, zest_format_r8g8b8a8_unorm, offsetof(zest_vertex_t, color));
	zest_AddVertexAttribute(app->mesh_pipeline, 0, 2, zest_format_r32g32b32_sfloat, offsetof(zest_vertex_t, normal));
	zest_AddVertexAttribute(app->mesh_pipeline, 0, 3, zest_format_r16g16_unorm, offsetof(zest_vertex_t, uv));
	zest_AddVertexAttribute(app->mesh_pipeline, 1, 4, zest_format_r32g32b32_sfloat, 0);
	zest_AddVertexAttribute(app->mesh_pipeline, 1, 5, zest_format_r8g8b8a8_unorm, offsetof(mesh_instance_t, color));
	zest_AddVertexAttribute(app->mesh_pipeline, 1, 6, zest_format_r32g32b32_sfloat, offsetof(mesh_instance_t, rotation));
	zest_AddVertexAttribute(app->mesh_pipeline, 1, 7, zest_format_r32g32b32_sfloat, offsetof(mesh_instance_t, scale));
	zest_SetPipelineShaders(app->mesh_pipeline, scene_vert, scene_frag);
	zest_SetPipelineCullMode(app->mesh_pipeline, zest_cull_mode_back);
	zest_SetPipelineFrontFace(app->mesh_pipeline, zest_front_face_counter_clockwise);
	zest_SetPipelineTopology(app->mesh_pipeline, zest_topology_triangle_list);
	zest_SetPipelineDepthTest(app->mesh_pipeline, true, true);

	//Shadow pass pipeline - depth-only rendering from light's perspective.
	//Uses depth bias to prevent shadow acne (self-shadowing artifacts).
	//No fragment shader needed since we only write depth.
	app->shadow_pipeline = zest_CreatePipelineTemplate(app->device, "Shadow pipeline");
	zest_AddVertexInputBindingDescription(app->shadow_pipeline, 0, sizeof(zest_vertex_t), zest_input_rate_vertex);
	zest_AddVertexInputBindingDescription(app->shadow_pipeline, 1, sizeof(mesh_instance_t), zest_input_rate_instance);
	zest_AddVertexAttribute(app->shadow_pipeline, 0, 0, zest_format_r32g32b32_sfloat, 0);
	zest_AddVertexAttribute(app->shadow_pipeline, 1, 1, zest_format_r32g32b32_sfloat, 0);
	zest_AddVertexAttribute(app->shadow_pipeline, 1, 2, zest_format_r8g8b8a8_unorm, offsetof(mesh_instance_t, color));
	zest_AddVertexAttribute(app->shadow_pipeline, 1, 3, zest_format_r32g32b32_sfloat, offsetof(mesh_instance_t, rotation));
	zest_AddVertexAttribute(app->shadow_pipeline, 1, 4, zest_format_r32g32b32_sfloat, offsetof(mesh_instance_t, scale));
	zest_SetPipelineFrontFace(app->shadow_pipeline, zest_front_face_counter_clockwise);
	zest_SetPipelineVertShader(app->shadow_pipeline, offscreen_vert);
	zest_SetPipelineDepthBias(app->shadow_pipeline, true);  //Enable dynamic depth bias
	zest_SetPipelineDepthTest(app->shadow_pipeline, true, true);

	//Load GLTF scene and create mesh layer
	zest_mesh vulkan_scene = LoadGLTFScene(app->context, "examples/assets/gltf/vulkanscene_shadow.gltf", 1.f);
	zest_size vertex_capacity = zest_MeshVertexDataSize(vulkan_scene);
	zest_size index_capacity = zest_MeshIndexDataSize(vulkan_scene);

	app->mesh_layer = zest_CreateInstanceMeshLayer(app->context, "Mesh Layer", sizeof(mesh_instance_t), vertex_capacity, index_capacity);
	app->vulkanscene_index = zest_AddMeshToLayer(zest_GetLayer(app->mesh_layer), vulkan_scene, 0);

	//Light parameters
	app->light_fov = 45;
	app->light_position = {30.f, 50.f, 25.f};
	app->scene_push.enable_pcf = 1;  //PCF = Percentage Closer Filtering for soft shadows

	zest_FreeMesh(vulkan_scene);
}

void UpdateLight(ShadowMappingExample *app) {
	app->light_position.x = cosf(zest_Radians(app->frame_timer * 360.0f)) * 40.0f;
	app->light_position.y = 50.0f + sinf(zest_Radians(app->frame_timer * 360.0f)) * 20.0f;
	app->light_position.z = 25.0f + sinf(zest_Radians(app->frame_timer * 360.0f)) * 5.0f;
}

void UpdateUniform3d(ShadowMappingExample *app) {
	zest_uniform_buffer view_buffer = zest_GetUniformBuffer(app->view_buffer);
	zest_uniform_buffer offscreen_uniform_buffer = zest_GetUniformBuffer(app->offscreen_uniform_buffer);

	//Build the light's view-projection matrix for the shadow pass.
	//This transforms world-space positions into the light's clip space for depth comparison.
	uniform_data_offscreen_t *offscreen_ptr = static_cast<uniform_data_offscreen_t *>(zest_GetUniformBufferData(offscreen_uniform_buffer));
	zest_matrix4 depthProjectionMatrix = zest_Perspective(zest_Radians(app->light_fov), 1.0f, app->z_near, app->z_far);
	zest_matrix4 depthViewMatrix = zest_LookAt(app->light_position, { 0.f }, {0, 1, 0});
	zest_matrix4 depthModelMatrix = zest_M4(1.f);
	offscreen_ptr->depth_mvp = zest_MatrixTransform(&depthProjectionMatrix, &depthViewMatrix);
	offscreen_ptr->depth_mvp = zest_MatrixTransform(&depthModelMatrix, &offscreen_ptr->depth_mvp);

	//Scene rendering uniforms - includes the light_space matrix for shadow sampling
	uniform_buffer_data_t *view_ptr = static_cast<uniform_buffer_data_t *>(zest_GetUniformBufferData(view_buffer));
	view_ptr->view = zest_LookAt(app->camera.position, zest_AddVec3(app->camera.position, app->camera.front), app->camera.up);
	view_ptr->projection = zest_Perspective(app->camera.fov, zest_ScreenWidthf(app->context) / zest_ScreenHeightf(app->context), 0.001f, 10000.f);
	view_ptr->projection.v[1].y *= -1.f;  //Vulkan Y-flip
	view_ptr->model = zest_M4(1.f);
	view_ptr->light_pos = { app->light_position.x, app->light_position.y, app->light_position.z, 1.f };
	view_ptr->light_space = offscreen_ptr->depth_mvp;  //For transforming to light space in fragment shader
	view_ptr->z_near = app->z_near;
	view_ptr->z_far = app->z_far;
}

//Transfer pass - upload instance data to GPU
void UploadMeshData(const zest_command_list context, void *user_data) {
	ShadowMappingExample *app = (ShadowMappingExample *)user_data;
	zest_layer layer = zest_GetLayer(app->mesh_layer);
	zest_UploadLayerStagingData(layer, context);
}

//Shadow pass - render scene depth from light's perspective
void DrawSceneDepth(const zest_command_list command_list, void *user_data) {
	ShadowMappingExample *app = (ShadowMappingExample *)user_data;
	zest_layer mesh_layer = zest_GetLayer(app->mesh_layer);

	//Set depth bias to prevent shadow acne. Values are: constant factor, clamp, slope factor.
	zest_cmd_SetDepthBias(command_list, 1.25f, 0.f, 1.75f);
	zest_SetLayerViewPort(mesh_layer, 0, 0, SHADOW_MAP_SIZE, SHADOW_MAP_SIZE, SHADOW_MAP_SIZE, SHADOW_MAP_SIZE);
	zest_DrawInstanceMeshLayer(command_list, mesh_layer);
}

//Scene pass - render with shadow sampling
void DrawSceneWithShadows(const zest_command_list command_list, void *user_data) {
	ShadowMappingExample *app = (ShadowMappingExample *)user_data;

	//Get the shadow map from frame graph and acquire its descriptor index for shader sampling
	zest_resource_node shadow_resource = zest_GetPassInputResource(command_list, "Shadow Buffer");
	zest_uint shadow_index = zest_GetTransientSampledImageBindlessIndex(command_list, shadow_resource, zest_texture_2d_binding);
	zest_layer mesh_layer = zest_GetLayer(app->mesh_layer);

	// The push constants from the layer instructions. There's only 1 instruction in the layer.
	scene_push_constants_t *scene_push = (scene_push_constants_t*)zest_GetLayerInstructionPushConstants(mesh_layer, 0);
	scene_push->shadow_index = shadow_index;

	zest_SetLayerSizeToSwapchain(mesh_layer);
	//We set the draw instructions with the shadow pipeline so now we want to specify the mesh pipeline
	//to draw the scene instead.
	zest_DrawInstanceMeshLayerWithPipeline(command_list, mesh_layer, app->mesh_pipeline);
}

void DrawInstancedMesh(zest_layer layer, float pos[3], float rot[3], float scale[3]) {
    mesh_instance_t* instance = (mesh_instance_t*)zest_NextInstance(layer);
	instance->pos = { pos[0], pos[1], pos[2] };
	instance->rotation = { rot[0], rot[1], rot[2] };
	instance->scale = { scale[0], scale[1], scale[2] };
    instance->color = layer->current_color;
}

void UpdateImGui(ShadowMappingExample *app) {
	//We can use a timer to only update the gui every 60 times a second (or whatever you decide) for a little less
	//cpu usage.
	zest_StartTimerLoop(app->timer) {
		//Must call the imgui SDL2 implementation function
		ImGui_ImplSDL2_NewFrame();
		//Draw our imgui stuff
		ImGui::NewFrame();
		ImGui::Begin("Test Window");
		ImGui::Text("FPS: %u", app->fps);
		ImGui::Checkbox("PCF Filtering", &app->scene_push.enable_pcf);
		//ImGui::DragFloat3("Light Position", &app->light_position.x, 0.25f);
		ImGui::Separator();
		if (ImGui::Button("Toggle Refresh Rate Sync")) {
			if (app->sync_refresh) {
				zest_DisableVSync(app->context);
				app->sync_refresh = false;
			} else {
				zest_EnableVSync(app->context);
				app->sync_refresh = true;
			}
		}
		if (ImGui::Button("Print Frame Graph")) {
			app->print_frame_graph = true;
		}
		ImGui::End();
		ImGui::Render();
		//This function must be called after ImGui::Render to honor imguis lazily loaded atlas textures
		//for fonts. If this function is not called then you will hit an assert in imgui about no texture
		//being found.
		zest_imgui_UpdateTextures(&app->imgui);
		UpdateCameraPosition(&app->timer, &app->new_camera_position, &app->old_camera_position, &app->camera, 5.f);
	} zest_EndTimerLoop(app->timer);
}

void MainLoop(ShadowMappingExample *app) {
	zest_microsecs running_time = zest_Microsecs();
	zest_microsecs frame_time = 0;
	zest_uint frame_count = 0;
	int running = 1;
	int frame = 0;
	SDL_Event event;

	while (running && !ExampleFrameLimitReached(&app->options, frame)) {
		++frame;
		running = PollSDLEvents(app->context, &event);
		zest_microsecs current_frame_time = zest_Microsecs() - running_time;
		running_time = zest_Microsecs();
		frame_time += current_frame_time;
		frame_count += 1;
		if (frame_time >= ZEST_MICROSECS_SECOND) {
			frame_time -= ZEST_MICROSECS_SECOND;
			app->fps = frame_count;
			frame_count = 0;
		}

		zest_UpdateDevice(app->device);

		if (zest_BeginFrame(app->context)) {

			UpdateMouse(app->context, &app->mouse, &app->camera);

			float elapsed = (float)current_frame_time;
			float frame_timer = (float)elapsed / ZEST_MICROSECS_SECOND;
			app->frame_timer += 0.25f * frame_timer;
			if (app->frame_timer > 1.0)
			{
				app->frame_timer -= 1.0f;
			}

			UpdateLight(app);

			UpdateImGui(app);

			UpdateUniform3d(app);

			app->camera.position = zest_LerpVec3(&app->old_camera_position, &app->new_camera_position, (float)zest_TimerLerp(&app->timer));

			zest_layer mesh_layer = zest_GetLayer(app->mesh_layer);
			zest_uniform_buffer view_buffer = zest_GetUniformBuffer(app->view_buffer);
			zest_uniform_buffer offscreen_buffer = zest_GetUniformBuffer(app->offscreen_uniform_buffer);
			zest_StartInstanceMeshDrawing(mesh_layer, 0, app->shadow_pipeline);
			zest_SetLayerColor(mesh_layer, 255, 255, 255, 255);
			app->scene_push.view_index = zest_GetUniformBufferDescriptorIndex(view_buffer);
			app->scene_push.offscreen_index = zest_GetUniformBufferDescriptorIndex(offscreen_buffer);
			zest_SetLayerPushConstants(mesh_layer, &app->scene_push, sizeof(scene_push_constants_t));
			zest_vec3 position = { 0.f };
			zest_vec3 scale = { 1.f, 1.f, 1.f };
			float zero[3] = { 0.f, 0.f, 0.f };
			DrawInstancedMesh(mesh_layer, &position.x, zero, &scale.x);

			//Frame graph caching - cache key changes when ImGui presence changes
			app->cache_info.draw_imgui = zest_imgui_HasGuiToDraw(&app->imgui);
			zest_frame_graph_cache_key_t cache_key = {};
			cache_key = zest_InitialiseCacheKey(app->context, &app->cache_info, sizeof(RenderCacheInfo));

			zest_frame_graph frame_graph = zest_GetCachedFrameGraph(app->context, &cache_key);

			if (!frame_graph) {
				//Define transient resources
				zest_image_resource_info_t depth_info = {
					zest_format_depth,
					zest_resource_usage_hint_none,
					zest_ScreenWidth(app->context), zest_ScreenHeight(app->context),
					1, 1
				};

				//Shadow map: 16-bit depth is sufficient and uses less memory
				zest_image_resource_info_t shadow_info = {
					zest_format_d16_unorm,
					zest_resource_usage_hint_none,
					SHADOW_MAP_SIZE, SHADOW_MAP_SIZE,
					1, 1
				};

				zest_uniform_buffer view_buffer = zest_GetUniformBuffer(app->view_buffer);
				if (zest_BeginFrameGraph(app->context, "ImGui", &cache_key)) {
					zest_resource_node mesh_layer_resource = zest_AddTransientLayerResource("Mesh Layer", mesh_layer, false);
					zest_resource_node swapchain_node = zest_ImportSwapchainResource();
					zest_resource_node depth_buffer = zest_AddTransientImageResource("Depth Buffer", &depth_info);
					zest_resource_node shadow_buffer = zest_AddTransientImageResource("Shadow Buffer", &shadow_info);

					//Group swapchain and depth buffer for combined output
					zest_resource_group group = zest_CreateResourceGroup();
					zest_AddSwapchainToGroup(group);
					zest_AddResourceToGroup(group, depth_buffer);

					//-------------------------Transfer Pass------------------------------------------------
					zest_BeginTransferPass("Upload Mesh Data"); {
						zest_ConnectOutput(mesh_layer_resource);
						zest_SetPassTask(UploadMeshData, app);
						zest_EndPass();
					}

					//-------------------------Shadow Pass--------------------------------------------------
					zest_BeginRenderPass("Shadow Pass"); {
						zest_ConnectInput(mesh_layer_resource);
						zest_ConnectOutput(shadow_buffer);
						zest_SetPassTask(DrawSceneDepth, app);
						zest_EndPass();
					}

					//-------------------------Scene Pass---------------------------------------------------
					zest_BeginRenderPass("Mesh Layer Pass"); {
						zest_ConnectInput(mesh_layer_resource);
						zest_ConnectInput(shadow_buffer);  //Sample shadow map
						zest_ConnectOutputGroup(group);
						zest_SetPassTask(DrawSceneWithShadows, app);
						zest_EndPass();
					}

					//-------------------------ImGui Pass---------------------------------------------------
					zest_pass_node imgui_pass = zest_imgui_BeginPass(&app->imgui, app->imgui.main_viewport); {
						if (imgui_pass) {
							zest_ConnectOutputGroup(group);
						} else {
							zest_BeginRenderPass("Draw Nothing");
							zest_ConnectOutputGroup(group);
							zest_SetPassTask(zest_EmptyRenderPass, 0);
						}
						zest_EndPass();
					}

					frame_graph = zest_EndFrameGraph();
				}
			}

			zest_EndFrame(app->context, frame_graph);

			if (app->print_frame_graph) {
				zest_PrintCompiledFrameGraph(frame_graph);
				app->print_frame_graph = false;
			}
		}

		if (zest_SwapchainWasRecreated(app->context)) {
		}
	}
}

int main(int argc, char *argv[]) {

	ShadowMappingExample imgui_app = {};
	//--vulkan, --d3d12, --validate, --validate-sync and --frames N, see examples/Common/example_platform.h
	imgui_app.options = ParseExampleOptions(argc, argv);

	//Create a window using SDL2. We must do this before setting up the device as it's needed to get
	//the extensions info.
	zest_window_data_t window_data = zest_implsdl2_CreateWindow(50, 50, 1280, 768, 0, "Shadow Mapping");

	//Create the device for the chosen backend
	imgui_app.device = CreateExampleDevice(&window_data, &imgui_app.options, 0);
	if (!imgui_app.device) {
		return 1;
	}

	//Create window and context
	zest_create_context_info_t create_info = zest_CreateContextInfo();
	imgui_app.context = zest_CreateContext(imgui_app.device, &window_data, &create_info);

	InitShadowMappingExample(&imgui_app);
	MainLoop(&imgui_app);

	//Cleanup
	ImGui_ImplSDL2_Shutdown();
	zest_imgui_Destroy(&imgui_app.imgui);

	return FinishExample(imgui_app.device, &imgui_app.options);
}
