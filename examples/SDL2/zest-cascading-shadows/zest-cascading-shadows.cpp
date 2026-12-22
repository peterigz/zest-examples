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
#include "zest-cascading-shadows.h"
#include "zest.h"
#include "zest_utilities.h"
#include "imgui_internal.h"
#include "examples/Common/sdl_controls.cpp"
#include "examples/Common/sdl_events.cpp"

/*
Cascaded Shadow Mapping Example
Recreated from Sascha Willems "Cascaded shadow mapping for directional light sources"
https://github.com/SaschaWillems/Vulkan/tree/master/examples/shadowmappingcascade

This example demonstrates:
- Cascaded shadow maps for directional lights (splits the view frustum into multiple shadow maps)
- Multi-layer depth pass rendering using zest_SetPipelineViewCount
- Split opaque depth-only and alpha-tested foliage pipelines for Early-Z / fast depth rasterisation
- Hardware comparison sampler PCF shadow filtering
- Loading and rendering GLTF models with instanced mesh layers
- Complex frame graph with transfer, shadow, scene, and optional debug passes
- Transient image resources for depth and shadow buffers
- Resource groups for combining swapchain and depth buffer outputs
- Frame graph caching with custom cache info
- Free-look camera with WASD movement
*/

void InitCascadingShadowsExample(CascadingShadowsExample *app) {
	//Initialise Dear ImGui
	zest_imgui_Initialise(app->context, &app->imgui, zest_implsdl2_DestroyWindow);
	InitImGuiSDL2ForDevice(app->device, (SDL_Window *)zest_Window(app->context));
	zest_imgui_DarkStyle(&app->imgui);

	//Setup a free-look camera
	app->camera = zest_CreateCamera();
	float position[3] = { -0.12f, 1.14f, -2.25f };
	zest_CameraPosition(&app->camera, position);
	zest_CameraSetFoV(&app->camera, 45.f);
	zest_CameraSetYaw(&app->camera, 7.f);
	zest_CameraSetPitch(&app->camera, -17.f);
	zest_CameraUpdateFront(&app->camera);
	app->new_camera_position = app->camera.position;
	app->old_camera_position = app->camera.position;

	app->timer = zest_CreateTimer(60);

	app->vert_buffer = zest_CreateUniformBuffer(app->context, "View", sizeof(uniform_buffer_data_t));
	app->cascade_buffer = zest_CreateUniformBuffer(app->context, "Cascade", sizeof(uniform_cascade_data_t));
	app->fragment_buffer = zest_CreateUniformBuffer(app->context, "Fragment", sizeof(uniform_fragment_data_t));

	//Albedo texture sampler
	zest_sampler_info_t sampler_info = zest_CreateSamplerInfoMirrorRepeat();
	app->sampler_2d = zest_CreateSampler(app->device, &sampler_info);

	//Comparison sampler for hardware 2x2 bilinear PCF in the scene pass
	zest_sampler_info_t shadow_sampler_info = zest_CreateSamplerInfo();
	shadow_sampler_info.mag_filter = zest_filter_linear;
	shadow_sampler_info.min_filter = zest_filter_linear;
	shadow_sampler_info.mipmap_mode = zest_mipmap_mode_nearest;
	shadow_sampler_info.address_mode_u = zest_sampler_address_mode_clamp_to_border;
	shadow_sampler_info.address_mode_v = zest_sampler_address_mode_clamp_to_border;
	shadow_sampler_info.address_mode_w = zest_sampler_address_mode_clamp_to_border;
	shadow_sampler_info.border_color = zest_border_color_float_opaque_white;
	shadow_sampler_info.compare_enable = ZEST_TRUE;
	shadow_sampler_info.compare_op = zest_compare_op_less_or_equal;
	shadow_sampler_info.min_lod = 0.f;
	shadow_sampler_info.max_lod = 0.f;
	app->shadow_sampler_2d = zest_CreateSampler(app->device, &shadow_sampler_info);

	//Non-comparison sampler for raw depth inspection in debug mode (D3D12 forbids SamplerState on compare samplers)
	zest_sampler_info_t debug_sampler_info = zest_CreateSamplerInfo();
	debug_sampler_info.mag_filter = zest_filter_nearest;
	debug_sampler_info.min_filter = zest_filter_nearest;
	debug_sampler_info.mipmap_mode = zest_mipmap_mode_nearest;
	debug_sampler_info.min_lod = 0.f;
	debug_sampler_info.max_lod = 0.f;
	app->debug_shadow_sampler_2d = zest_CreateSampler(app->device, &debug_sampler_info);

	app->scene_push.sampler_index = zest_AcquireSamplerIndex(app->device, zest_GetSampler(app->sampler_2d));
	app->scene_push.shadow_sampler_index = zest_AcquireSamplerIndex(app->device, zest_GetSampler(app->shadow_sampler_2d));
	app->debug_shadow_sampler_index = zest_AcquireSamplerIndex(app->device, zest_GetSampler(app->debug_shadow_sampler_2d));

	//Load shaders (opaque variants skip discard so Early-Z and fast depth-only rasterisation stay active)
	const char *shader_folder = "examples/SDL2/zest-cascading-shadows/shaders";
	char path[256];
	zest_shader_options alpha_options = zest_CreateShaderOptions(app->device);
	zest_AddMacroDefinition(alpha_options, "ALPHA_TEST", "1");

	zest_shader_handle scene_vert = zest_CreateShaderFromFile(app->device, ExampleShaderPath(app->device, shader_folder, "scene.vert", path, sizeof(path)), "scene_vert.spv", zest_vertex_shader, NULL, true);
	zest_shader_handle scene_opaque_frag = zest_CreateShaderFromFile(app->device, ExampleShaderPath(app->device, shader_folder, "scene.frag", path, sizeof(path)), "scene_frag_opaque.spv", zest_fragment_shader, NULL, true);
	zest_shader_handle scene_alpha_frag = zest_CreateShaderFromFile(app->device, ExampleShaderPath(app->device, shader_folder, "scene.frag", path, sizeof(path)), "scene_frag_alpha.spv", zest_fragment_shader, alpha_options, true);
	zest_shader_handle depthpass_opaque_vert = zest_CreateShaderFromFile(app->device, ExampleShaderPath(app->device, shader_folder, "depthpass.vert", path, sizeof(path)), "depthpass_vert_opaque.spv", zest_vertex_shader, NULL, true);
	zest_shader_handle depthpass_alpha_vert = zest_CreateShaderFromFile(app->device, ExampleShaderPath(app->device, shader_folder, "depthpass.vert", path, sizeof(path)), "depthpass_vert_alpha.spv", zest_vertex_shader, alpha_options, true);
	zest_shader_handle depthpass_frag = zest_CreateShaderFromFile(app->device, ExampleShaderPath(app->device, shader_folder, "depthpass.frag", path, sizeof(path)), "depthpass_frag.spv", zest_fragment_shader, NULL, true);
	zest_shader_handle debug_vert = zest_CreateShaderFromFile(app->device, ExampleShaderPath(app->device, shader_folder, "debugshadowmap.vert", path, sizeof(path)), "debugshadowmap_vert.spv", zest_vertex_shader, NULL, true);
	zest_shader_handle debug_frag = zest_CreateShaderFromFile(app->device, ExampleShaderPath(app->device, shader_folder, "debugshadowmap.frag", path, sizeof(path)), "debugshadowmap_frag.spv", zest_fragment_shader, NULL, true);
	zest_FreeShaderOptions(alpha_options);

	//Debug pipeline for visualising shadow map cascades (fullscreen triangle, no vertex input)
	app->debug_pipeline = zest_CreatePipelineTemplate(app->device, "pipeline_debug_shadow_map");
	zest_SetPipelineDisableVertexInput(app->debug_pipeline);
	zest_SetPipelineShaders(app->debug_pipeline, debug_vert, debug_frag);
	zest_SetPipelineCullMode(app->debug_pipeline, zest_cull_mode_back);

	//Opaque scene pipeline (no discard, Early-Z enabled)
	app->mesh_opaque_pipeline = zest_CreatePipelineTemplate(app->device, "pipeline_mesh_opaque");
	zest_AddVertexInputBindingDescription(app->mesh_opaque_pipeline, 0, sizeof(zest_vertex_t), zest_input_rate_vertex);
	zest_AddVertexInputBindingDescription(app->mesh_opaque_pipeline, 1, sizeof(zest_instance_t), zest_input_rate_instance);
	zest_AddVertexAttribute(app->mesh_opaque_pipeline, 0, 0, zest_format_r32g32b32_sfloat, offsetof(zest_vertex_t, pos));
	zest_AddVertexAttribute(app->mesh_opaque_pipeline, 0, 1, zest_format_r32g32b32_sfloat, offsetof(zest_vertex_t, normal));
	zest_AddVertexAttribute(app->mesh_opaque_pipeline, 0, 2, zest_format_r32g32_sfloat, offsetof(zest_vertex_t, uv));
	zest_AddVertexAttribute(app->mesh_opaque_pipeline, 1, 3, zest_format_r32g32b32a32_sfloat, offsetof(zest_instance_t, row0));
	zest_AddVertexAttribute(app->mesh_opaque_pipeline, 1, 4, zest_format_r32g32b32a32_sfloat, offsetof(zest_instance_t, row1));
	zest_AddVertexAttribute(app->mesh_opaque_pipeline, 1, 5, zest_format_r32g32b32a32_sfloat, offsetof(zest_instance_t, row2));
	zest_SetPipelineShaders(app->mesh_opaque_pipeline, scene_vert, scene_opaque_frag);
	zest_SetPipelineCullMode(app->mesh_opaque_pipeline, zest_cull_mode_back);
	zest_SetPipelineFrontFace(app->mesh_opaque_pipeline, zest_front_face_counter_clockwise);
	zest_SetPipelineTopology(app->mesh_opaque_pipeline, zest_topology_triangle_list);
	zest_SetPipelineBlend(app->mesh_opaque_pipeline, zest_BlendStateOpaque());
	zest_SetPipelineDepthTest(app->mesh_opaque_pipeline, true, true);

	//Alpha-tested foliage scene pipeline
	app->mesh_alpha_pipeline = zest_CopyPipelineTemplate("pipeline_mesh_alpha", app->mesh_opaque_pipeline);
	zest_SetPipelineBlend(app->mesh_alpha_pipeline, zest_AlphaBlendState());
	zest_SetPipelineShaders(app->mesh_alpha_pipeline, scene_vert, scene_alpha_frag);

	//Opaque shadow pass pipeline (depth-only, no fragment shader)
	app->shadow_opaque_pipeline = zest_CreatePipelineTemplate(app->device, "pipeline_shadow_opaque");
	zest_AddVertexInputBindingDescription(app->shadow_opaque_pipeline, 0, sizeof(zest_vertex_t), zest_input_rate_vertex);
	zest_AddVertexInputBindingDescription(app->shadow_opaque_pipeline, 1, sizeof(zest_instance_t), zest_input_rate_instance);
	zest_AddVertexAttribute(app->shadow_opaque_pipeline, 0, 0, zest_format_r32g32b32_sfloat, offsetof(zest_vertex_t, pos));
	zest_AddVertexAttribute(app->shadow_opaque_pipeline, 1, 1, zest_format_r32g32b32a32_sfloat, offsetof(zest_instance_t, row0));
	zest_AddVertexAttribute(app->shadow_opaque_pipeline, 1, 2, zest_format_r32g32b32a32_sfloat, offsetof(zest_instance_t, row1));
	zest_AddVertexAttribute(app->shadow_opaque_pipeline, 1, 3, zest_format_r32g32b32a32_sfloat, offsetof(zest_instance_t, row2));
	zest_SetPipelineFrontFace(app->shadow_opaque_pipeline, zest_front_face_counter_clockwise);
	zest_SetPipelineCullMode(app->shadow_opaque_pipeline, zest_cull_mode_back);
	zest_SetPipelineVertShader(app->shadow_opaque_pipeline, depthpass_opaque_vert);
	zest_SetPipelineDepthTest(app->shadow_opaque_pipeline, true, true);
	zest_SetPipelineViewCount(app->shadow_opaque_pipeline, SHADOW_MAP_CASCADE_COUNT);

	//Alpha-tested shadow pass pipeline (foliage only)
	app->shadow_alpha_pipeline = zest_CreatePipelineTemplate(app->device, "pipeline_shadow_alpha");
	zest_AddVertexInputBindingDescription(app->shadow_alpha_pipeline, 0, sizeof(zest_vertex_t), zest_input_rate_vertex);
	zest_AddVertexInputBindingDescription(app->shadow_alpha_pipeline, 1, sizeof(zest_instance_t), zest_input_rate_instance);
	zest_AddVertexAttribute(app->shadow_alpha_pipeline, 0, 0, zest_format_r32g32b32_sfloat, offsetof(zest_vertex_t, pos));
	zest_AddVertexAttribute(app->shadow_alpha_pipeline, 0, 1, zest_format_r32g32_sfloat, offsetof(zest_vertex_t, uv));
	zest_AddVertexAttribute(app->shadow_alpha_pipeline, 1, 2, zest_format_r32g32b32a32_sfloat, offsetof(zest_instance_t, row0));
	zest_AddVertexAttribute(app->shadow_alpha_pipeline, 1, 3, zest_format_r32g32b32a32_sfloat, offsetof(zest_instance_t, row1));
	zest_AddVertexAttribute(app->shadow_alpha_pipeline, 1, 4, zest_format_r32g32b32a32_sfloat, offsetof(zest_instance_t, row2));
	zest_SetPipelineFrontFace(app->shadow_alpha_pipeline, zest_front_face_counter_clockwise);
	zest_SetPipelineCullMode(app->shadow_alpha_pipeline, zest_cull_mode_back);
	zest_SetPipelineShaders(app->shadow_alpha_pipeline, depthpass_alpha_vert, depthpass_frag);
	zest_SetPipelineDepthTest(app->shadow_alpha_pipeline, true, true);
	zest_SetPipelineViewCount(app->shadow_alpha_pipeline, SHADOW_MAP_CASCADE_COUNT);

	//Load GLTF models (tree and terrain)
	zest_gltf_t models[] = {
		LoadGLTF(app->context, "examples/assets/gltf/oaktree.gltf"),
		LoadGLTF(app->context, "examples/assets/gltf/terrain_gridlines.gltf")
	};

	zest_size tree_vertex_capacity, tree_index_capacity;
	zest_size terrain_vertex_capacity, terrain_index_capacity;
	zest_MeshDataSizes(models[0].meshes, models[0].mesh_count, &tree_vertex_capacity, &tree_index_capacity);
	zest_MeshDataSizes(models[1].meshes, models[1].mesh_count, &terrain_vertex_capacity, &terrain_index_capacity);

	app->mesh_layer = zest_CreateInstanceMeshLayer(app->context, "Mesh Layer", sizeof(zest_instance_t), tree_vertex_capacity + terrain_vertex_capacity, tree_index_capacity + terrain_index_capacity);
	zest_layer mesh_layer = zest_GetLayer(app->mesh_layer);

	for (zest_uint mesh_index = 0; mesh_index != models[0].mesh_count; ++mesh_index) {
		zest_mesh mesh = models[0].meshes[mesh_index];
		zest_image image = zest_GetImage(models[0].materials[mesh->material].image);
		zest_uint texture_index = zest_ImageDescriptorIndex(image, zest_texture_2d_binding);
		zest_uint layer_mesh_index = zest_AddMeshToLayer(mesh_layer, mesh, texture_index);
		if (mesh_index == 0) {
			app->tree_bark_mesh_index = layer_mesh_index;
		} else {
			app->tree_leaf_mesh_index = layer_mesh_index;
		}
	}
	for (zest_uint mesh_index = 0; mesh_index != models[1].mesh_count; ++mesh_index) {
		zest_mesh mesh = models[1].meshes[mesh_index];
		zest_image image = zest_GetImage(models[1].materials[mesh->material].image);
		zest_uint texture_index = zest_ImageDescriptorIndex(image, zest_texture_2d_binding);
		app->terrain_mesh_index = zest_AddMeshToLayer(mesh_layer, mesh, texture_index);
	}

	app->light_fov = 45.f;
	app->light_position = { 30.f, 50.f, 25.f };
	app->enable_pcf = true;
	app->scene_push.enable_pcf = 1;

	zest_FreeGLTF(&models[0]);
	zest_FreeGLTF(&models[1]);

	app->cascade_split_lambda = 0.95f;
	app->z_near = 1.f;
	app->z_far = 48.f;
	app->color_cascades = false;
}

/*
Calculate frustum split depths and matrices for the shadow map cascades.
Based on https://johanmedestrom.wordpress.com/2016/03/18/opengl-cascaded-shadow-maps/

Cascaded shadow mapping works by splitting the view frustum into multiple sections (cascades),
each with its own shadow map. Near cascades cover less world space but with higher resolution,
while far cascades cover more space with lower effective resolution. This provides high-quality
shadows near the camera where detail matters most.
*/
void UpdateCascades(CascadingShadowsExample *app) {
	float cascade_splits[SHADOW_MAP_CASCADE_COUNT];

	float near_clip = app->z_near;
	float far_clip = app->z_far;
	float clip_range = far_clip - near_clip;
	float ratio = far_clip / near_clip;

	for (zest_uint cascade_index = 0; cascade_index != SHADOW_MAP_CASCADE_COUNT; ++cascade_index) {
		float fraction = (float)(cascade_index + 1) / (float)SHADOW_MAP_CASCADE_COUNT;
		float log_split = near_clip * powf(ratio, fraction);
		float uniform_split = near_clip + clip_range * fraction;
		float depth = app->cascade_split_lambda * (log_split - uniform_split) + uniform_split;
		cascade_splits[cascade_index] = (depth - near_clip) / clip_range;
	}

	app->view_matrix = zest_LookAt(app->camera.position, zest_AddVec3(app->camera.position, app->camera.front), app->camera.up);
	zest_matrix4 cascade_proj = zest_Perspective(app->camera.fov, zest_ScreenWidthf(app->context) / zest_ScreenHeightf(app->context), app->z_near, app->z_far);
	cascade_proj.v[1].y *= -1.f;

	zest_matrix4 persp_view = zest_MatrixTransform(&cascade_proj, &app->view_matrix);
	zest_matrix4 inv_cam = zest_Inverse(&persp_view);

	//Unproject the 8 NDC frustum corners once and slice along the near-to-far rays per cascade
	const zest_vec3 ndc_corners[8] = {
		{ -1.0f,  1.0f, 0.0f },
		{  1.0f,  1.0f, 0.0f },
		{  1.0f, -1.0f, 0.0f },
		{ -1.0f, -1.0f, 0.0f },
		{ -1.0f,  1.0f, 1.0f },
		{  1.0f,  1.0f, 1.0f },
		{  1.0f, -1.0f, 1.0f },
		{ -1.0f, -1.0f, 1.0f },
	};
	zest_vec3 base_corners[8];
	for (zest_uint corner_index = 0; corner_index != 8; ++corner_index) {
		zest_vec4 corner = { ndc_corners[corner_index].x, ndc_corners[corner_index].y, ndc_corners[corner_index].z, 1.f };
		zest_vec4 world_corner = zest_MatrixTransformVector(&inv_cam, corner);
		float inv_w = 1.f / world_corner.w;
		base_corners[corner_index] = { world_corner.x * inv_w, world_corner.y * inv_w, world_corner.z * inv_w };
	}

	app->light_direction = zest_NormalizeVec3(app->light_position);
	float last_split_distance = 0.0f;

	for (zest_uint cascade_index = 0; cascade_index != SHADOW_MAP_CASCADE_COUNT; ++cascade_index) {
		float split_distance = cascade_splits[cascade_index];
		zest_vec3 frustum_corners[8];

		for (zest_uint corner_index = 0; corner_index != 4; ++corner_index) {
			zest_vec3 ray = zest_SubVec3(base_corners[corner_index + 4], base_corners[corner_index]);
			frustum_corners[corner_index] = zest_AddVec3(base_corners[corner_index], zest_ScaleVec3(ray, last_split_distance));
			frustum_corners[corner_index + 4] = zest_AddVec3(base_corners[corner_index], zest_ScaleVec3(ray, split_distance));
		}

		zest_vec3 frustum_center = { 0 };
		for (zest_uint corner_index = 0; corner_index != 8; ++corner_index) {
			frustum_center = zest_AddVec3(frustum_center, frustum_corners[corner_index]);
		}
		frustum_center = zest_ScaleVec3(frustum_center, 1.f / 8.0f);

		float radius = 0.0f;
		for (zest_uint corner_index = 0; corner_index != 8; ++corner_index) {
			float distance = zest_LengthVec3(zest_SubVec3(frustum_corners[corner_index], frustum_center));
			radius = ZEST__MAX(radius, distance);
		}
		radius = ceilf(radius * 16.0f) / 16.0f;

		zest_vec3 eye = zest_AddVec3(frustum_center, zest_ScaleVec3(app->light_direction, radius));
		zest_matrix4 light_view = zest_LookAt(eye, frustum_center, { 0.0f, 1.0f, 0.0f });
		zest_matrix4 light_ortho = zest_Ortho(-radius, radius, -radius, radius, 0.0f, radius * 2.0f);
		light_ortho.v[1].y *= -1.f;

		app->cascades[cascade_index].split_depth = (app->z_near + split_distance * clip_range) * -1.0f;
		app->cascades[cascade_index].view_proj_matrix = zest_MatrixTransform(&light_ortho, &light_view);

		last_split_distance = split_distance;
	}
}

void UpdateLight(CascadingShadowsExample *app) {
	float angle = zest_Radians(app->frame_timer * 360.0f);
	float radius = 1.0f;
	app->light_position = { cosf(angle) * radius - 20.f, 20.f, sinf(angle) * radius - 20.f };
}

void UpdateUniform3d(CascadingShadowsExample *app) {
	zest_uniform_buffer vert_buffer = zest_GetUniformBuffer(app->vert_buffer);
	zest_uniform_buffer frag_buffer = zest_GetUniformBuffer(app->fragment_buffer);
	zest_uniform_buffer cascade_buffer = zest_GetUniformBuffer(app->cascade_buffer);

	uniform_cascade_data_t *cascade_ptr = (uniform_cascade_data_t *)zest_GetUniformBufferData(cascade_buffer);
	for (zest_uint cascade_index = 0; cascade_index != SHADOW_MAP_CASCADE_COUNT; ++cascade_index) {
		cascade_ptr->cascade[cascade_index] = app->cascades[cascade_index].view_proj_matrix;
	}

	uniform_buffer_data_t *vert_ptr = (uniform_buffer_data_t *)zest_GetUniformBufferData(vert_buffer);
	vert_ptr->view = app->view_matrix;
	vert_ptr->proj = zest_Perspective(app->camera.fov, zest_ScreenWidthf(app->context) / zest_ScreenHeightf(app->context), 0.001f, 10000.f);
	vert_ptr->proj.v[1].y *= -1.f;

	uniform_fragment_data_t *frag_ptr = (uniform_fragment_data_t *)zest_GetUniformBufferData(frag_buffer);
	for (zest_uint cascade_index = 0; cascade_index != SHADOW_MAP_CASCADE_COUNT; ++cascade_index) {
		frag_ptr->cascade_splits[cascade_index] = app->cascades[cascade_index].split_depth;
	}
	frag_ptr->light_direction = app->light_direction;
	frag_ptr->shadow_texel_size = 1.0f / (float)SHADOW_MAP_TEXTURE_SIZE;
	frag_ptr->color_cascades = app->color_cascades ? 1 : 0;
}

void DrawInstancedMesh(zest_layer layer, const float pos[3], const float rot[3], const float scale[3]) {
	zest_instance_t *instance = (zest_instance_t *)zest_NextInstance(layer);

	float sin_x = sinf(rot[0]), cos_x = cosf(rot[0]);
	float sin_y = sinf(rot[1]), cos_y = cosf(rot[1]);
	float sin_z = sinf(rot[2]), cos_z = cosf(rot[2]);

	float r00 = cos_z * cos_y;
	float r01 = cos_z * sin_y * sin_x - sin_z * cos_x;
	float r02 = cos_z * sin_y * cos_x + sin_z * sin_x;
	float r10 = sin_z * cos_y;
	float r11 = sin_z * sin_y * sin_x + cos_z * cos_x;
	float r12 = sin_z * sin_y * cos_x - cos_z * sin_x;
	float r20 = -sin_y;
	float r21 = cos_y * sin_x;
	float r22 = cos_y * cos_x;

	instance->row0 = { r00 * scale[0], r01 * scale[1], r02 * scale[2], pos[0] };
	instance->row1 = { r10 * scale[0], r11 * scale[1], r12 * scale[2], pos[1] };
	instance->row2 = { r20 * scale[0], r21 * scale[1], r22 * scale[2], pos[2] };
}

void UploadMeshData(const zest_command_list context, void *user_data) {
	CascadingShadowsExample *app = (CascadingShadowsExample *)user_data;
	zest_layer layer = zest_GetLayer(app->mesh_layer);
	zest_UploadLayerStagingData(layer, context);
}

void DrawDebugShadowMap(const zest_command_list command_list, void *user_data) {
	CascadingShadowsExample *app = (CascadingShadowsExample *)user_data;

	zest_resource_node shadow_resource = zest_GetPassInputResource(command_list, "Shadow Buffer");
	zest_uint shadow_index = zest_GetTransientSampledImageBindlessIndex(command_list, shadow_resource, zest_texture_array_binding);

	zest_cmd_SetScreenSizedViewport(command_list, 0.f, 1.f);
	zest_pipeline pipeline = zest_GetPipeline(app->debug_pipeline, command_list);
	scene_push_constants_t push = app->scene_push;
	push.shadow_index = shadow_index;
	push.shadow_sampler_index = app->debug_shadow_sampler_index;
	zest_cmd_BindPipeline(command_list, pipeline);
	zest_cmd_SendPushConstants(command_list, &push, sizeof(scene_push_constants_t));
	zest_cmd_Draw(command_list, 3, 1, 0, 0);
}

void DrawSceneDepth(const zest_command_list command_list, void *user_data) {
	CascadingShadowsExample *app = (CascadingShadowsExample *)user_data;
	zest_layer layer = zest_GetLayer(app->mesh_layer);

	zest_uint map_size = SHADOW_MAP_TEXTURE_SIZE;
	zest_SetLayerViewPort(layer, 0, 0, map_size, map_size, (float)map_size, (float)map_size);
	zest_cmd_LayerViewport(command_list, layer);

	zest_cmd_BindMeshVertexBuffer(command_list, layer);
	zest_cmd_BindMeshIndexBuffer(command_list, layer);
	zest_cmd_BindVertexBuffer(command_list, 1, 1, zest_GetLayerResourceBuffer(layer));

	zest_pipeline opaque_pipeline = zest_GetPipeline(app->shadow_opaque_pipeline, command_list);
	zest_pipeline alpha_pipeline = zest_GetPipeline(app->shadow_alpha_pipeline, command_list);
	zest_pipeline current_pipeline = NULL;

	zest_uint instruction_count = zest_GetLayerInstructionCount(layer);
	for (zest_uint instruction_index = 0; instruction_index != instruction_count; ++instruction_index) {
		const zest_layer_instruction_t *current = zest_GetLayerInstruction(layer, instruction_index);
		const zest_mesh_offset_data_t *mesh_offsets = zest_GetLayerMeshOffsets(layer, current->mesh_index);

		zest_pipeline pipeline = current->mesh_index == app->tree_leaf_mesh_index ? alpha_pipeline : opaque_pipeline;
		if (pipeline != current_pipeline) {
			zest_cmd_BindPipeline(command_list, pipeline);
			current_pipeline = pipeline;
		}

		zest_cmd_SendPushConstants(command_list, (void *)current->push_constant, sizeof(scene_push_constants_t));
		zest_cmd_DrawIndexed(command_list, mesh_offsets->index_count, current->total_instances, mesh_offsets->index_offset, mesh_offsets->vertex_offset, current->start_index);
	}
}

void DrawSceneWithShadows(const zest_command_list command_list, void *user_data) {
	CascadingShadowsExample *app = (CascadingShadowsExample *)user_data;
	zest_layer layer = zest_GetLayer(app->mesh_layer);

	zest_resource_node shadow_resource = zest_GetPassInputResource(command_list, "Shadow Buffer");
	zest_uint shadow_index = zest_GetTransientSampledImageBindlessIndex(command_list, shadow_resource, zest_texture_array_binding);

	zest_SetLayerSizeToSwapchain(layer);
	zest_cmd_LayerViewport(command_list, layer);

	zest_cmd_BindMeshVertexBuffer(command_list, layer);
	zest_cmd_BindMeshIndexBuffer(command_list, layer);
	zest_cmd_BindVertexBuffer(command_list, 1, 1, zest_GetLayerResourceBuffer(layer));

	zest_pipeline opaque_pipeline = zest_GetPipeline(app->mesh_opaque_pipeline, command_list);
	zest_pipeline alpha_pipeline = zest_GetPipeline(app->mesh_alpha_pipeline, command_list);
	zest_pipeline current_pipeline = NULL;

	zest_uint instruction_count = zest_GetLayerInstructionCount(layer);
	for (zest_uint instruction_index = 0; instruction_index != instruction_count; ++instruction_index) {
		const zest_layer_instruction_t *current = zest_GetLayerInstruction(layer, instruction_index);
		const zest_mesh_offset_data_t *mesh_offsets = zest_GetLayerMeshOffsets(layer, current->mesh_index);

		zest_pipeline pipeline = current->mesh_index == app->tree_leaf_mesh_index ? alpha_pipeline : opaque_pipeline;
		if (pipeline != current_pipeline) {
			zest_cmd_BindPipeline(command_list, pipeline);
			current_pipeline = pipeline;
		}

		scene_push_constants_t *push = (scene_push_constants_t *)current->push_constant;
		push->shadow_index = shadow_index;
		zest_cmd_SendPushConstants(command_list, push, sizeof(scene_push_constants_t));

		zest_cmd_DrawIndexed(command_list, mesh_offsets->index_count, current->total_instances, mesh_offsets->index_offset, mesh_offsets->vertex_offset, current->start_index);
	}
}

void UpdateImGui(CascadingShadowsExample *app) {
	zest_StartTimerLoop(app->timer) {
		ImGui_ImplSDL2_NewFrame();
		ImGui::NewFrame();
		ImGui::Begin("Test Window");
		ImGui::Text("FPS: %u", app->fps);
		ImGui::Checkbox("PCF Filtering", &app->enable_pcf);
		ImGui::Checkbox("Color Cascades", &app->color_cascades);
		ImGui::SliderFloat("Split Lambda", &app->cascade_split_lambda, 0.1f, 1.f, "%.2f");
		ImGui::Checkbox("Display Shadow Map", &app->debug_draw);
		if (app->debug_draw) {
			ImGui::SliderInt("Cascade Index", &app->scene_push.display_cascade_index, 0, SHADOW_MAP_CASCADE_COUNT - 1);
		}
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
		zest_imgui_UpdateTextures(&app->imgui);
		UpdateCameraPosition(&app->timer, &app->new_camera_position, &app->old_camera_position, &app->camera, 5.f);
	} zest_EndTimerLoop(app->timer);
}

void MainLoop(CascadingShadowsExample *app) {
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
			float frame_timer = elapsed / ZEST_MICROSECS_SECOND;
			app->frame_timer += 0.05f * frame_timer;
			if (app->frame_timer > 1.0f) {
				app->frame_timer -= 1.0f;
			}

			UpdateImGui(app);
			app->camera.position = zest_LerpVec3(&app->old_camera_position, &app->new_camera_position, (float)zest_TimerLerp(&app->timer));

			UpdateLight(app);
			UpdateCascades(app);
			UpdateUniform3d(app);

			zest_layer mesh_layer = zest_GetLayer(app->mesh_layer);
			zest_uniform_buffer vert_buffer = zest_GetUniformBuffer(app->vert_buffer);
			zest_uniform_buffer frag_buffer = zest_GetUniformBuffer(app->fragment_buffer);
			zest_uniform_buffer cascade_buffer = zest_GetUniformBuffer(app->cascade_buffer);
			zest_SetLayerColor(mesh_layer, 255, 255, 255, 255);
			app->scene_push.vert_index = zest_GetUniformBufferDescriptorIndex(vert_buffer);
			app->scene_push.frag_index = zest_GetUniformBufferDescriptorIndex(frag_buffer);
			app->scene_push.cascade_index = zest_GetUniformBufferDescriptorIndex(cascade_buffer);
			app->scene_push.enable_pcf = app->enable_pcf ? 1 : 0;

			const float scale[3] = { 1.f, 1.f, 1.f };
			const float zero[3] = { 0.f, 0.f, 0.f };
			const zest_vec3 positions[] = {
				{ 0.0f, 0.0f, 0.0f },
				{ 1.25f, -0.25f, 1.25f },
				{ -1.25f, -0.2f, 1.25f },
				{ 1.25f, -0.25f, -1.25f },
				{ -1.25f, -0.25f, -1.25f }
			};

			//Opaque meshes first so Early-Z rejects foliage hidden behind trunks and terrain
			zest_StartInstanceMeshDrawing(mesh_layer, app->tree_bark_mesh_index, app->shadow_opaque_pipeline);
			app->scene_push.texture_index = zest_GetLayerMeshTextureIndex(mesh_layer, app->tree_bark_mesh_index);
			zest_SetLayerPushConstants(mesh_layer, &app->scene_push, sizeof(scene_push_constants_t));
			for (zest_uint tree_index = 0; tree_index != 5; ++tree_index) {
				DrawInstancedMesh(mesh_layer, &positions[tree_index].x, zero, scale);
			}

			zest_StartInstanceMeshDrawing(mesh_layer, app->terrain_mesh_index, app->shadow_opaque_pipeline);
			app->scene_push.texture_index = zest_GetLayerMeshTextureIndex(mesh_layer, app->terrain_mesh_index);
			zest_SetLayerPushConstants(mesh_layer, &app->scene_push, sizeof(scene_push_constants_t));
			DrawInstancedMesh(mesh_layer, zero, zero, scale);

			zest_StartInstanceMeshDrawing(mesh_layer, app->tree_leaf_mesh_index, app->shadow_alpha_pipeline);
			app->scene_push.texture_index = zest_GetLayerMeshTextureIndex(mesh_layer, app->tree_leaf_mesh_index);
			zest_SetLayerPushConstants(mesh_layer, &app->scene_push, sizeof(scene_push_constants_t));
			for (zest_uint tree_index = 0; tree_index != 5; ++tree_index) {
				DrawInstancedMesh(mesh_layer, &positions[tree_index].x, zero, scale);
			}

			app->cache_info.draw_imgui = zest_imgui_HasGuiToDraw(&app->imgui);
			app->cache_info.draw_depth_image = app->debug_draw;
			zest_frame_graph_cache_key_t cache_key = zest_InitialiseCacheKey(app->context, &app->cache_info, sizeof(RenderCacheInfo));

			zest_frame_graph frame_graph = zest_GetCachedFrameGraph(app->context, &cache_key);

			if (!frame_graph) {
				zest_image_resource_info_t depth_info = {
					zest_format_depth,
					zest_resource_usage_hint_none,
					zest_ScreenWidth(app->context), zest_ScreenHeight(app->context),
					1, 1
				};

				//Orthographic cascades have linear depth, so 16-bit unorm halves shadow bandwidth and VRAM
				zest_image_resource_info_t shadow_info = {
					zest_format_d16_unorm,
					zest_resource_usage_hint_none,
					SHADOW_MAP_TEXTURE_SIZE, SHADOW_MAP_TEXTURE_SIZE,
					1,
					SHADOW_MAP_CASCADE_COUNT
				};

				if (zest_BeginFrameGraph(app->context, "ImGui", &cache_key)) {
					zest_resource_node mesh_layer_resource = zest_AddTransientLayerResource("Mesh Layer", mesh_layer, false);
					zest_resource_node swapchain_node = zest_ImportSwapchainResource();
					zest_resource_node depth_buffer = zest_AddTransientImageResource("Depth Buffer", &depth_info);
					zest_resource_node shadow_buffer = zest_AddTransientImageResource("Shadow Buffer", &shadow_info);

					zest_resource_group group = zest_CreateResourceGroup();
					zest_AddSwapchainToGroup(group);
					zest_AddResourceToGroup(group, depth_buffer);

					zest_BeginTransferPass("Upload Mesh Data"); {
						zest_ConnectOutput(mesh_layer_resource);
						zest_SetPassTask(UploadMeshData, app);
						zest_EndPass();
					}

					zest_BeginRenderPass("Shadow Pass"); {
						zest_ConnectInput(mesh_layer_resource);
						zest_ConnectOutput(shadow_buffer);
						zest_SetPassTask(DrawSceneDepth, app);
						zest_EndPass();
					}

					if (!app->debug_draw) {
						zest_BeginRenderPass("Mesh Layer Pass"); {
							zest_ConnectInput(mesh_layer_resource);
							zest_ConnectInput(shadow_buffer);
							zest_ConnectOutputGroup(group);
							zest_SetPassTask(DrawSceneWithShadows, app);
							zest_EndPass();
						}
					} else {
						zest_BeginRenderPass("Debug Pass"); {
							zest_ConnectInput(shadow_buffer);
							zest_ConnectOutputGroup(group);
							zest_SetPassTask(DrawDebugShadowMap, app);
							zest_EndPass();
						}
					}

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
	CascadingShadowsExample imgui_app = {};
	imgui_app.options = ParseExampleOptions(argc, argv);

	zest_window_data_t window_data = zest_implsdl2_CreateWindow(50, 50, 1280, 768, 0, "Cascading Shadows Example");

	imgui_app.device = CreateExampleDevice(&window_data, &imgui_app.options, 0);
	if (!imgui_app.device) {
		return 1;
	}

	zest_create_context_info_t create_info = zest_CreateContextInfo();
	imgui_app.context = zest_CreateContext(imgui_app.device, &window_data, &create_info);

	InitCascadingShadowsExample(&imgui_app);
	MainLoop(&imgui_app);

	ImGui_ImplSDL2_Shutdown();
	zest_imgui_Destroy(&imgui_app.imgui);

	return FinishExample(imgui_app.device, &imgui_app.options);
}
