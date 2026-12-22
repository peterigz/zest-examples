#pragma once

#include <SDL.h>
#include <zest.h>
#include "implementations/impl_imgui.h"
#include "imgui/imgui.h"
#include <imgui/misc/freetype/imgui_freetype.h>
#include <imgui/backends/imgui_impl_sdl2.h>
#include "examples/Common/example_platform.h"

#define SHADOW_MAP_CASCADE_COUNT 4
#define SHADOW_MAP_TEXTURE_SIZE 2048

struct RenderCacheInfo {
	bool draw_imgui;
	bool draw_depth_image;
};

//48 bytes
typedef struct zest_instance_t {
	zest_vec4 row0;		//world transform row 0 (xyz = basis * scale, w = translation x)
	zest_vec4 row1;		//world transform row 1 (xyz = basis * scale, w = translation y)
	zest_vec4 row2;		//world transform row 2 (xyz = basis * scale, w = translation z)
} zest_instance_t;
static_assert(sizeof(zest_instance_t) == 48, "zest_instance_t must match depthpass.vert and scene.vert");

//256 bytes
struct uniform_cascade_data_t {
	zest_matrix4 cascade[SHADOW_MAP_CASCADE_COUNT];
};
static_assert(sizeof(uniform_cascade_data_t) == 256, "uniform_cascade_data_t must match depthpass.vert and scene.frag");

//128 bytes
struct uniform_buffer_data_t {
	zest_matrix4 proj;
	zest_matrix4 view;
};
static_assert(sizeof(uniform_buffer_data_t) == 128, "uniform_buffer_data_t must match scene.vert");

//48 bytes
struct uniform_fragment_data_t {
	float cascade_splits[4];
	zest_vec3 light_direction;	//normalised direction toward light
	float shadow_texel_size;	//1.0 / SHADOW_MAP_TEXTURE_SIZE
	int color_cascades;
	float padding[3];
};
static_assert(sizeof(uniform_fragment_data_t) == 48, "uniform_fragment_data_t must match scene.frag");

//36 bytes
struct scene_push_constants_t {
	zest_uint sampler_index;
	zest_uint shadow_sampler_index;
	zest_uint shadow_index;
	zest_uint vert_index;
	zest_uint frag_index;
	zest_uint cascade_index;
	zest_uint texture_index;
	int display_cascade_index;
	int enable_pcf;
};
static_assert(sizeof(scene_push_constants_t) == 36, "scene_push_constants_t must match cascading shadows shaders");

struct cascade_t {
	float split_depth;
	zest_matrix4 view_proj_matrix;
};

struct mouse_t {
	double mouse_x, mouse_y;
	double mouse_delta_x, mouse_delta_y;
};

struct CascadingShadowsExample {
	zest_context context;
	zest_device device;
	zest_imgui_t imgui;
	zest_uint imgui_draw_routine_index;
	zest_timer_t timer;
	zest_camera_t camera;

	zest_pipeline_template debug_pipeline;
	zest_pipeline_template mesh_opaque_pipeline;
	zest_pipeline_template mesh_alpha_pipeline;
	zest_pipeline_template shadow_opaque_pipeline;
	zest_pipeline_template shadow_alpha_pipeline;
	scene_push_constants_t scene_push;

	float cascade_split_lambda;
	zest_uniform_buffer_handle vert_buffer;
	zest_uniform_buffer_handle cascade_buffer;
	zest_uniform_buffer_handle fragment_buffer;

	zest_layer_handle mesh_layer;

	zest_uint tree_bark_mesh_index;
	zest_uint tree_leaf_mesh_index;
	zest_uint terrain_mesh_index;

	RenderCacheInfo cache_info;

	zest_sampler_handle sampler_2d;
	zest_sampler_handle shadow_sampler_2d;
	zest_sampler_handle debug_shadow_sampler_2d;
	zest_uint debug_shadow_sampler_index;

	zest_matrix4 view_matrix;
	zest_vec3 light_direction;
	zest_vec3 old_camera_position;
	zest_vec3 new_camera_position;
	zest_vec3 light_position;
	float light_fov;
	float z_near;
	float z_far;
	cascade_t cascades[SHADOW_MAP_CASCADE_COUNT];
	bool enable_pcf;
	bool color_cascades;
	bool debug_draw;

	mouse_t mouse;
	zest_uint fps;

	float frame_timer;
	bool sync_refresh;
	bool print_frame_graph;
	example_options_t options;
};

void InitCascadingShadowsExample(CascadingShadowsExample *app);
void UpdateUniform3d(CascadingShadowsExample *app);
void UpdateLight(CascadingShadowsExample *app);
void UpdateImGui(CascadingShadowsExample *app);
void UploadMeshData(const zest_command_list context, void *user_data);
void MainLoop(CascadingShadowsExample *app);
