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
#define ZEST_MAX_FIF 2
#include <SDL.h>
#include <zest.h>
#include <zest_utilities.h>
#include "implementations/impl_imgui.h"
#include "imgui/imgui.h"
#include <imgui/misc/freetype/imgui_freetype.h>
#include <imgui/backends/imgui_impl_sdl2.h>
#include "impl_timelinefx.h"
#include "timelinefx.h"
#include "examples/Common/timelinefx_shaders.h"
#include "examples/Common/sdl_events.cpp"
#include "examples/Common/example_platform.h"

/*
	Simple Space Invaders clone showing how to use Zest to render billboards and particle effects (using timelinefx)
*/

#define x_distance 0.078f
#define y_distance 0.158f
#define x_spacing 0.040f
#define y_spacing 0.058f

#define Rad90 1.5708f
#define Rad270 4.71239f

#define UpdateFrequency 0.016666666666f
#define FrameLength 16.66666666667f

typedef unsigned int u32;

struct billboard_instance_t {         //56 bytes
	zest_vec3 position;                            //The position of the sprite
	zest_uint alignment;                           //Alignment x, y and z packed into a uint as 8bit floats
	zest_vec4 rotations_stretch;                   //Pitch, yaw, roll and stretch 
	zest_u64 uv;                                   //The UV coords of the image in the texture packed into a u64 snorm (4 16bit floats)
	zest_u64 scale_handle;                         //The scale and handle of the billboard packed into u64 (4 16bit floats)
	zest_uint intensity_texture_array;             //reference for the texture array (8bits) and intensity (24bits)
	zest_color_t color;                            //The color tint of the sprite
	zest_u64 padding;
};

struct RenderCacheInfo {
	bool draw_imgui;
	bool draw_ribbons;
};

struct Player {
	zest_vec3 position;
	float rate_of_fire;
	float fire_count = 1.f;
};

struct PlayerBullet {
	zest_vec3 position;
	float speed = 20.f;
	tfxSpawnLocationID location_id;
	bool remove = false;
};

struct PowerUp {
	zest_vec3 position;
	tfxSpawnLocationID location_id;
};

struct VaderBullet {
	zest_vec3 captured;
	zest_vec3 position;
	zest_vec3 velocity;
	float speed = 2.f;
	float frame;
	bool remove = false;
};

enum VaderFlags {
	VaderFlags_none = 0,
	VaderFlags_charging_up = 1 << 0,
	VaderFlags_firing_laser = 1 << 1,
	VaderFlags_in_position = 1 << 2,
};

struct Vader {
	zest_vec3 captured;
	zest_vec3 position;
	zest_vec3 start_position;
	zest_vec3 end_position;
	zest_vec3 velocity;
	float time = 0.f;
	float speed = 1.f;
	float direction;
	zest_atlas_region_t *image;
	int turning = 0;
	int health = 5;
	float chance_to_shoot;
	float start_angle;
	float end_angle;
	float angle = 0.f;
	tfxU32 flags = 0;
	tfxEffectID laser;
};

enum GameState {
	GameState_title,
	GameState_game,
	GameState_game_over,
};

struct billboard_push_constant_t {
	tfxU32 texture_index;
	tfxU32 sampler_index;
	tfxU32 uniform_index;
};

// Minimal dynamic array to hold the game's per-frame object lists. This used to
// be tfx_vector_t which is no longer part of the public timelinefx API.
template <typename T>
struct simple_vector_t {
	T *data = nullptr;
	int count = 0;
	int capacity = 0;

	void push_back(const T &value) {
		if (count == capacity) {
			capacity = capacity ? capacity * 2 : 8;
			data = (T *)realloc(data, capacity * sizeof(T));
		}
		data[count++] = value;
	}
	void clear() { count = 0; }
	int size() const { return count; }
	void free() { ::free(data); data = nullptr; count = 0; capacity = 0; }
	T *begin() { return data; }
	T *end() { return data + count; }
};

struct VadersGame {
	tfx_random_t random;
	zest_image_handle sprite_texture;
	zest_image_handle imgui_font_texture;
	zest_uint sprite_texture_index;

	bool paused = false;
	Player player;
	simple_vector_t<PlayerBullet> player_bullets[2];
	simple_vector_t<Vader> vaders[2];
	simple_vector_t<Vader> big_vaders[2];
	simple_vector_t<VaderBullet> vader_bullets[2];
	simple_vector_t<PowerUp> power_ups[2];
	simple_vector_t<tfxSpawnLocationID> got_power_ups[2];
	int current_buffer = 0;
	float noise_offset = 0.f;

	zest_atlas_region_t *player_image;
	zest_atlas_region_t *vader_image1;
	zest_atlas_region_t *vader_image2;
	zest_atlas_region_t *vader_image3;
	zest_atlas_region_t *big_vader_image;
	zest_atlas_region_t *vader_bullet_image;
	zest_atlas_region_t *vader_bullet_glow_image;

	float margin_x;
	float margin_y;
	float spacing_x;
	float spacing_y;

	int score;
	int high_score;
	float current_wave;
	float countdown_to_big_vader;

	tfxU32 index_offset[ZEST_MAX_FIF];

	zest_vec3 top_left_bound;
	zest_vec3 bottom_right_bound;

	tfx_library library;
	tfx_stage game_pm;
	tfx_stage background_pm;
	tfx_stage title_pm;

	tfx_effect_template player_bullet_effect;
	tfx_effect_template vader_explosion_effect;
	tfx_effect_template vader_explosion_effect_2;
	tfx_effect_template player_explosion;
	tfx_effect_template big_explosion;
	tfx_effect_template background;
	tfx_effect_template title;
	tfx_effect_template laser;
	tfx_effect_template charge_up;
	tfx_effect_template weapon_power_up;
	tfx_effect_template got_power_up;
	tfx_effect_template damage;

	tfxEffectID background_index;
	tfxEffectID title_index;
	tfxEffectID player_bullet_index;
	tfxEffectID vader_explosion_index;
	tfxEffectID vader_explosion_2_index;
	tfxEffectID big_explosion_index;
	tfxEffectID player_explosion_index;
	tfxEffectID power_up_index;
	tfxEffectID got_power_up_index;
	tfxEffectID damage_index;
	zest_context context;
	zest_device device;
	zest_msdf_font_t font;
	zest_imgui_t imgui;
	zest_layer_handle font_layer_handle;
	zest_font_resources_t font_resources;
	zest_layer_handle billboard_layer_handle;
	zest_uint particle_ds_index;
	zest_pipeline_template billboard_pipeline;
	zest_slang_session shader_session;
	tfx_library_render_resources_t tfx_rendering;
	tfx_global_library_buffers_t global_buffers;
	tfx_ribbon_renderer_t ribbon_renderer;
	billboard_push_constant_t billboard_push;
	zest_image_collection_t game_sprites;
	zest_sampler_handle sampler_handle;
	zest_uint sampler_index;

	RenderCacheInfo cache_info;

	zest_shader_handle billboard_frag_shader;
	zest_shader_handle billboard_vert_shader;

	int particle_option = 2;

	GameState state = GameState_title;
	bool wait_for_mouse_release = false;
	int request_graph_print = 0;

	double mouse_x, mouse_y;
	double mouse_delta_x, mouse_delta_y;
	zest_uint last_fps;
	example_options_t options;

	void Init();
	void Update(float ellapsed);
};

float LengthVec3NoSqr(zest_vec3 const *v) {
	return v->x * v->x + v->y * v->y + v->z * v->z;
}

float LengthVec3(zest_vec3 const *v) {
	return sqrtf(LengthVec3NoSqr(v));
}

zest_vec3 NormalizeVec3(zest_vec3 const *v) {
	float length = LengthVec3(v);
	zest_vec3 out = { v->x / length, v->y / length, v->z / length };
	return length > 0.f ? out : *v;
}

//Allows us to cast a ray into the screen from the mouse position to place an effect where we click
zest_vec3 ScreenRay(zest_context context, float x, float y, float depth_offset, zest_vec3 &camera_position, zest_uniform_buffer_handle buffer) {
	zest_uniform_buffer uniform_buffer = zest_GetUniformBuffer(buffer);
	tfx_uniform_buffer_data_t *data = (tfx_uniform_buffer_data_t *)zest_GetUniformBufferData(uniform_buffer);
	zest_vec3 camera_last_ray = zest_ScreenRay(x, y, zest_ScreenWidthf(context), zest_ScreenHeightf(context), &data->proj, &data->view);
	zest_vec3 pos = zest_AddVec3(zest_ScaleVec3(camera_last_ray, depth_offset), camera_position);
	return { pos.x, pos.y, pos.z };
}

void UpdateMouse(VadersGame *app) {
	int mouse_x, mouse_y;
	SDL_GetMouseState(&mouse_x, &mouse_y);
	app->mouse_x = (float)mouse_x;
	app->mouse_y = (float)mouse_y;
}

//Helper function to load and add an image to an image collection
zest_atlas_region_t *AddGameSprite(zest_image_collection_t *collection, const char *path, int frames, int frame_width, int frame_height) {
	int width, height, channels;
	stbi_uc *pixels = stbi_load(path, &width, &height, &channels, 0);
	int size = width * height * channels;
	zest_atlas_region_t *region = nullptr;
	if (frames <= 1) {
		region = zest_AddImageAtlasPixels(collection, pixels, size, width, height, zest_format_r8g8b8a8_unorm);
	} else {
		region = zest_AddImageAtlasAnimationPixels(collection, pixels, size, width, height, (tfxU32)frame_width, frame_height, frames, zest_format_r8g8b8a8_unorm);
	}
	STBI_FREE(pixels);
	return region;
}

void DrawBillboard(zest_layer layer, zest_atlas_region_t *image, float position[3], float angle, float sx, float sy) {
    ZEST_ASSERT_HANDLE(layer);	//Not a valid handle!
    ZEST_ASSERT(layer->current_instruction.draw_mode == zest_draw_mode_instance);        //Call zest_StartSpriteDrawing before calling this function

    billboard_instance_t* billboard = (billboard_instance_t*)zest_NextInstance(layer);

    billboard->scale_handle = zest_Pack16bit4SScaled(sx, sy, 0.5f, 0.5f, 256.f, 128.f);
    billboard->position = zest_Vec3Set(position[0], position[1], position[2]);
    billboard->rotations_stretch = zest_Vec4Set( 0.f, 0.f, angle, 0.f );
    billboard->uv = image->uv_packed;
    billboard->alignment = 16711680;        //x = 0.f, y = 1.f, z = 0.f;
    billboard->color = layer->current_color;
    billboard->intensity_texture_array = (image->layer_index << 24) + (zest_uint)(layer->intensity * 0.125f * 4194303.f);
}

//We need a custom viewport window for sdl viewports because the imgui implementation stores the window id in the platform handle
//rather then the window pointer.
void CreateSDLViewport(ImGuiViewport *viewport) {
	zest_imgui_viewport_t *app_viewport = (zest_imgui_viewport_t *)viewport->RendererUserData;
	ImGuiIO &io = ImGui::GetIO();
	zest_imgui_t *imgui = (zest_imgui_t *)io.UserData;
	zest_device device = zest_GetContextDevice(imgui->context);
	if (!app_viewport) {
		app_viewport = zest_imgui_AcquireViewport(zest_GetContextDevice(imgui->context));
		viewport->RendererUserData = app_viewport;
	}

	// Create Zest context
	zest_create_context_info_t create_info = zest_CreateContextInfo();
	zest_window_data_t window_handles = { };
	// SDL2 stores window ID, not window pointer
	SDL_Window *sdl_window = SDL_GetWindowFromID((Uint32)(uintptr_t)viewport->PlatformHandle);
	window_handles.window_handle = sdl_window;
	window_handles.native_handle = viewport->PlatformHandleRaw;
	window_handles.width = (int)viewport->Size.x;
	window_handles.height = (int)viewport->Size.y;
	window_handles.window_sizes_callback = zest_imgui_GetWindowSizeCallback;
	window_handles.user_data = viewport;
	app_viewport->context = zest_CreateContext(device, &window_handles, &create_info);
	app_viewport->imgui = imgui;
	app_viewport->imgui_viewport = viewport;
}

//Initialise the game and set up the renderer
void VadersGame::Init() {
	//Compile the shaders from timelinefx.slang in the timelinefxlib submodule
	shader_session = CreateTimelineFXShaderSession(device);
	zest_shader_handle particles_frag_shader = CreateTimelineFXShader(shader_session, "tfx_billboard_fragment", zest_fragment_shader);
	zest_shader_handle particles_vert_shader = CreateTimelineFXShader(shader_session, "tfx_billboard_vertex", zest_vertex_shader);
	zest_shader_handle ribbon_rendering_frag_shader = CreateTimelineFXShader(shader_session, "tfx_ribbon_fragment", zest_fragment_shader);
	zest_shader_handle ribbon_rendering_vert_shader = CreateTimelineFXShader(shader_session, "tfx_ribbon_vertex", zest_vertex_shader);
	zest_shader_handle ribbon_rendering_comp_shader = CreateTimelineFXShader(shader_session, "tfx_ribbon_compute", zest_compute_shader);
	zest_tfx_InitTimelineFXRenderResources(context, &tfx_rendering, particles_vert_shader, particles_frag_shader, ribbon_rendering_vert_shader, ribbon_rendering_frag_shader, ribbon_rendering_comp_shader);
	//Draws the library's layers that write depth and lit layers as the editor does
	zest_tfx_layer_shaders_t layer_shaders = CreateTimelineFXLayerShaders(shader_session);
	zest_tfx_InitLayerPipelines(&tfx_rendering, &layer_shaders);
	//The scene is laid out for a camera at the origin looking down +X rather than the editor's default camera
	tfx_rendering.camera = zest_CreateCamera();
	zest_CameraSetFoV(&tfx_rendering.camera, 60.f);
	zest_tfx_UpdateUniformBuffer(context, &tfx_rendering, NULL);

	//Load game sprites into their own texture atlas
	game_sprites = zest_CreateImageAtlasCollection(zest_format_r8g8b8a8_unorm, 100);
	player_image = AddGameSprite(&game_sprites, "examples/assets/vaders/player.png", 1, 0, 0);
	vader_image1 = AddGameSprite(&game_sprites, "examples/assets/vaders/vader.png", 1, 0, 0);
	vader_image2 = AddGameSprite(&game_sprites, "examples/assets/vaders/vader2.png", 1, 0, 0);
	vader_image3 = AddGameSprite(&game_sprites, "examples/assets/vaders/vader3.png", 1, 0, 0);
	big_vader_image = AddGameSprite(&game_sprites, "examples/assets/vaders/big_vader.png", 1, 0, 0);
	vader_bullet_image = AddGameSprite(&game_sprites, "examples/assets/vaders/vader_bullet_64_64_16.png", 64, 16, 16);
	vader_bullet_glow_image = AddGameSprite(&game_sprites, "examples/assets/vaders/Flare4.png", 1, 0, 0);

	sprite_texture = zest_CreateImageAtlas(context, &game_sprites, 1024, 1024, 0);
	zest_image sprite_image = zest_GetImage(sprite_texture);
	sprite_texture_index = zest_AcquireSampledImageIndex(device, sprite_image, zest_texture_array_binding);

	particle_ds_index = 0;

	zest_sampler_info_t sampler_info = zest_CreateSamplerInfo();
	sampler_handle = zest_CreateSampler(device, &sampler_info);
	zest_sampler sampler = zest_GetSampler(sampler_handle);
	sampler_index = zest_AcquireSamplerIndex(device, sampler);

	billboard_push.texture_index = sprite_texture_index;
	billboard_push.sampler_index = sampler_index;

	tfx_RandomReseedTime(&random);

	//Load the effects library and create the particle image atlas
	library = zest_tfx_LoadLibrary(context, &tfx_rendering, "examples/assets/vaders/vadereffects");

	//Prepare all the Effect templates we need from the library - must be done before FinaliseLibrary
	player_bullet_effect = tfx_CreateEffectTemplate(library, "Player Bullet");
	vader_explosion_effect = tfx_CreateEffectTemplate(library, "Vader Explosion");
	vader_explosion_effect_2 = tfx_CreateEffectTemplate(library, "Vader Explosion 2");
	big_explosion = tfx_CreateEffectTemplate(library, "Big Explosion");
	player_explosion = tfx_CreateEffectTemplate(library, "Player Explosion");
	background = tfx_CreateEffectTemplate(library, "Background");
	title = tfx_CreateEffectTemplate(library, "Title");
	laser = tfx_CreateEffectTemplate(library, "Laser");
	charge_up = tfx_CreateEffectTemplate(library, "Charge Up");
	got_power_up = tfx_CreateEffectTemplate(library, "Got Power Up");
	weapon_power_up = tfx_CreateEffectTemplate(library, "Power Up");
	damage = tfx_CreateEffectTemplate(library, "Damage");

	//Finalise the library - uploads color ramps and GPU image data
	zest_tfx_FinaliseLibrary(context, &tfx_rendering, library);

	//Initialise effect managers
	tfx_stage_info_t background_pm_info = tfx_CreateStageInfo(tfxStageSetup_auto_order_effects);
	background_pm = tfx_CreateStage(background_pm_info);
	tfx_stage_info_t game_pm_info = tfx_CreateStageInfo(tfxStageSetup_auto_order_effects);
	game_pm = tfx_CreateStage(game_pm_info);
	game_pm_info.max_effects = 10;
	title_pm = tfx_CreateStage(game_pm_info);

	//Load a font we can draw text with
	if (!zest__file_exists("examples/assets/vaders/Anta-Regular.msdf")) {
		font = zest_CreateMSDF(context, "examples/assets/vaders/Anta-Regular.ttf", sampler_index, 64.f, 4.f);
		zest_SaveMSDF(&font, "examples/assets/vaders/Anta-Regular.msdf");
	} else {
		font = zest_LoadMSDF(context, "examples/assets/vaders/Anta-Regular.msdf", sampler_index);
	}

	//font.settings.gamma = .25f;
	//font.settings.smoothness = 1.f;
	font.settings.shadow_color.a = 0;

	//Player setup
	player.rate_of_fire = 4.f * UpdateFrequency;
	high_score = 0;

	//Initialise imgui
	zest_imgui_Initialise(context, &imgui, zest_implsdl2_DestroyWindow);
	InitImGuiSDL2ForDevice(device, (SDL_Window *)zest_Window(context));
	//SDL requires a different viewport creation function
	ImGuiPlatformIO& platform_io = ImGui::GetPlatformIO();
	platform_io.Renderer_CreateWindow = CreateSDLViewport;

	//Set up the font in imgui
	ImGuiIO& io = ImGui::GetIO();
	io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
	io.BackendFlags |= ImGuiBackendFlags_RendererHasViewports;

	io.Fonts->Clear();
	float font_size = 15.f;
	ImFontConfig config;
	config.PixelSnapH = true;
	io.Fonts->AddFontFromFileTTF("examples/assets/Lato-Regular.ttf", font_size);


	//Update the uniform buffer so that the projection and view matrices are set for the screen ray functions below
	zest_tfx_UpdateUniformBuffer(context, &tfx_rendering, NULL);

	//Get the top left and bottom right screen positions in 3d space so we know when things leave the screen
	top_left_bound = ScreenRay(context, 0.f, 0.f, 10.f, tfx_rendering.camera.position, tfx_rendering.uniform_buffer);
	bottom_right_bound = ScreenRay(context, zest_ScreenWidthf(context), zest_ScreenHeightf(context), 10.f, tfx_rendering.camera.position, tfx_rendering.uniform_buffer);

	//Add the background effect and title effect to the particle manager and set their positions
	background_index = tfx_AddEffectTemplateToStage(background_pm, background);
	if (tfx_EffectIDIsValid(background_index)) {
		zest_vec3 position = zest_AddVec3(zest_ScaleVec3(tfx_rendering.camera.front, 12.f), tfx_rendering.camera.position);
		tfx_SetEffectPositionVec3(background_pm, background_index, &position.x);
	}
	title_index = tfx_AddEffectTemplateToStage(title_pm, title);
	if (tfx_EffectIDIsValid(title_index)) {
		zest_vec3 title_position = ScreenRay(context, zest_ScreenWidthf(context) * .5f, zest_ScreenHeightf(context) * .25f, 4.f, tfx_rendering.camera.position, tfx_rendering.uniform_buffer);
		tfx_SetEffectPositionVec3(title_pm, title_index, &title_position.x);
	}

	//Create and compile the shaders for our custom sprite pipeline, in GLSL on Vulkan and HLSL on D3D12
	char vert_path[256];
	char frag_path[256];
	billboard_frag_shader = zest_CreateShaderFromFile(device, ExampleShaderPath(device, "examples/assets/shaders", "billboard.frag", frag_path, sizeof(frag_path)), "billboard_frag.spv", zest_fragment_shader, NULL, true);
	billboard_vert_shader = zest_CreateShaderFromFile(device, ExampleShaderPath(device, "examples/assets/shaders", "billboard.vert", vert_path, sizeof(vert_path)), "billboard_vert.spv", zest_vertex_shader, NULL, true);

	//Create a pipeline that we can use to draw billboards
	billboard_pipeline = zest_CreatePipelineTemplate(device, "pipeline_billboard");
	zest_AddVertexInputBindingDescription(billboard_pipeline, 0, sizeof(billboard_instance_t), zest_input_rate_instance);

	zest_AddVertexAttribute(billboard_pipeline, 0, 0, zest_format_r32g32b32_sfloat, offsetof(billboard_instance_t, position));			    // Location 0: Position
	zest_AddVertexAttribute(billboard_pipeline, 0, 1, zest_format_r8g8b8a8_snorm, offsetof(billboard_instance_t, alignment));		         	// Location 9: Alignment X, Y and Z
	zest_AddVertexAttribute(billboard_pipeline, 0, 2, zest_format_r32g32b32a32_sfloat, offsetof(billboard_instance_t, rotations_stretch));	// Location 2: Rotations + stretch
	zest_AddVertexAttribute(billboard_pipeline, 0, 3, zest_format_r16g16b16a16_snorm, offsetof(billboard_instance_t, uv));		    		// Location 1: uv_packed
	zest_AddVertexAttribute(billboard_pipeline, 0, 4, zest_format_r16g16b16a16_sint, offsetof(billboard_instance_t, scale_handle));		// Location 4: Scale + Handle
	zest_AddVertexAttribute(billboard_pipeline, 0, 5, zest_format_r32_uint, offsetof(billboard_instance_t, intensity_texture_array));		// Location 6: texture array index * intensity
	zest_AddVertexAttribute(billboard_pipeline, 0, 6, zest_format_r8g8b8a8_unorm, offsetof(billboard_instance_t, color));			        // Location 7: Instance Color

	zest_SetPipelineVertShader(billboard_pipeline, billboard_vert_shader);
	zest_SetPipelineFragShader(billboard_pipeline, billboard_frag_shader);
	zest_SetPipelineDepthTest(billboard_pipeline, false, true);

	billboard_layer_handle = zest_CreateInstanceLayer(context, "billboards", sizeof(billboard_instance_t), 10000);

	ExampleShaderPath(device, "examples/assets/shaders", "font.vert", vert_path, sizeof(vert_path));
	ExampleShaderPath(device, "examples/assets/shaders", "font.frag", frag_path, sizeof(frag_path));
	font_resources = zest_CreateFontResources(context, vert_path, frag_path);
	font_layer_handle = zest_CreateFontLayer(context, "MSDF Font", 500);

	zest_ForEachFrameInFlight(fif) {
		index_offset[fif] = 0;
	}

	zest_tfx_CreateGlobalBuffers(context, &global_buffers);
	zest_tfx_InitialiseGlobalData(context, &global_buffers);
	zest_tfx_CreateRibbonRenderer(context, &ribbon_renderer, &tfx_rendering, &global_buffers);
}

//Some helper functions
float EaseOutQuad(float t) {
	return t * (2 - t);
}

float EaseInOutQuad(float t) {
	return t < 0.5f ? 2 * t * t : t * (4 - 2 * t) - 1;
}

zest_vec3 RotatePoint(zest_vec3 p, zest_vec3 center, float angle) {
	float radians = tfx_DegreesToRadians(angle);  // convert angle to radians
	float cosa = cosf(radians);
	float sina = sinf(radians);
	float newz = center.z + (p.z - center.z) * cosa - (p.y - center.y) * sina;
	float newy = center.y + (p.z - center.z) * sina + (p.y - center.y) * cosa;
	return { center.x, newz, newy };
}

bool IsLineCircleCollision(zest_vec3 line_start, zest_vec3 line_end, zest_vec3 circleCenter, float radius) {
	float dx = line_end.z - line_start.z;
	float dy = line_end.y - line_start.y;
	float a = dx * dx + dy * dy;
	float b = 2.f * (dx * (line_start.z - circleCenter.z) + dy * (line_start.y - circleCenter.y));
	float c = circleCenter.z * circleCenter.z + circleCenter.y * circleCenter.y + line_start.z * line_start.z + line_start.y * line_start.y - 2.f * (circleCenter.z * line_start.z + circleCenter.y * line_start.y) - radius * radius;
	float discriminant = b * b - 4.f * a * c;
	if (discriminant < 0) {
		// no intersection
		return false;
	}
	else {
		// compute the two possible intersection points
		float t1 = (-b + sqrtf(discriminant)) / (2.f * a);
		float t2 = (-b - sqrtf(discriminant)) / (2.f * a);
		if ((t1 >= 0 && t1 <= 1) || (t2 >= 0 && t2 <= 1)) {
			// intersection
			return true;
		}
		else {
			// no intersection
			return false;
		}
	}
}

//Spawn a new invader wave
void SpawnInvaderWave(VadersGame *game) {
	float cols = 11;
	float rows = 5;

	float width = zest_ScreenWidthf(game->context);
	float height = zest_ScreenHeightf(game->context);
	game->margin_x = width * x_distance;
	game->margin_y = height * y_distance;
	game->spacing_x = width * x_spacing;
	game->spacing_y = height * y_spacing;

	for (float x = 0; x < cols; ++x) {
		for (float y = 0; y < rows; ++y) {
			Vader vader{};
			vader.position = vader.captured = ScreenRay(game->context, game->spacing_x * x + game->margin_x, game->spacing_y * y + game->margin_y, 10.f, game->tfx_rendering.camera.position, game->tfx_rendering.uniform_buffer);
			if (y == 0) {
				vader.image = game->vader_image1;
			}
			else if (y < 3) {
				vader.image = game->vader_image2;
			}
			else {
				vader.image = game->vader_image3;
			}
			vader.velocity.z = 1.f;
			vader.direction = Rad90;
			float wave = game->current_wave - 1;
			vader.speed = 1.f + (wave * .1f);
			vader.chance_to_shoot = 0.001f + (wave * 0.001f);
			game->vaders[game->current_buffer].push_back(vader);
		}
	}
}

void SpawnBigVader(VadersGame *game) {
	float width = zest_ScreenWidthf(game->context);
	float height = zest_ScreenHeightf(game->context);
	game->margin_x = width * x_distance;
	game->margin_y = height * y_distance;

	Vader vader{};
	vader.end_position = ScreenRay(game->context, zest_ScreenWidthf(game->context) * .5f, game->margin_y * .45f, 10.f, game->tfx_rendering.camera.position, game->tfx_rendering.uniform_buffer);
	vader.position = vader.captured = vader.start_position = ScreenRay(game->context, zest_ScreenWidthf(game->context) * .5f, -game->margin_y, 10.f, game->tfx_rendering.camera.position, game->tfx_rendering.uniform_buffer);;
	vader.image = game->big_vader_image;
	float wave = game->current_wave - 1;
	vader.health = 5 + (int)(wave * 1);
	vader.start_angle = 135.f;
	vader.end_angle = 225.f;
	vader.angle = 135.f;
	game->big_vaders[game->current_buffer].push_back(vader);
}

void UpdateVaders(VadersGame *game) {
	int next_buffer = !game->current_buffer;
	game->vaders[next_buffer].clear();
	game->big_vaders[next_buffer].clear();

	//Update the grid of smaller invaders
	for (auto &vader : game->vaders[game->current_buffer]) {
		//Naive bullet collision
		bool hit = false;
		for (auto &bullet : game->player_bullets[game->current_buffer]) {
			if (tfx_GetDistance(bullet.position.z, bullet.position.y, vader.position.z, vader.position.y) < 0.3f) {
				hit = true;
				bullet.remove = true;
				//Blow up the vader
				float explosion_chance = tfx_GenerateRandom(&game->random);
				if (explosion_chance <= .2) {
					tfx_AddSpawnLocation(game->game_pm, game->vader_explosion_2_index, &vader.position.x, tfxSpawnLocationAdd_none);
				} else {
					tfx_AddSpawnLocation(game->game_pm, game->vader_explosion_index, &vader.position.x, tfxSpawnLocationAdd_none);
				}
				game->score += 150;
				game->high_score = ZEST__MAX(game->score, game->high_score);
				break;
			}
		}
		if (hit) continue;
		if (vader.position.y < game->bottom_right_bound.y) continue;
		float wave = game->current_wave - 1.f;
		if (vader.turning == 1) {
			vader.direction += tfx_DegreesToRadians(180.f + (wave * 10.f)) * UpdateFrequency;
			if (vader.direction >= Rad270) {
				vader.direction = Rad270;
				vader.turning = 0;
			}
		}
		else if (vader.turning == 2) {
			vader.direction -= tfx_DegreesToRadians(180.f + (wave * 10.f)) * UpdateFrequency;
			if (vader.direction <= Rad90) {
				vader.direction = Rad90;
				vader.turning = 0;
			}
		}
		vader.velocity.z = vader.speed * sinf(vader.direction);
		vader.velocity.y = vader.speed * cosf(vader.direction);
		vader.captured = vader.position;
		vader.position = zest_AddVec3(vader.position, zest_ScaleVec3(vader.velocity, UpdateFrequency));
		if (vader.position.z < -8.f && vader.direction == Rad270) {
			vader.turning = 2;
		}
		else if (vader.position.z > 8.f && vader.direction == Rad90) {
			vader.turning = 1;
		}
		if (game->state != GameState_game_over && tfx_RandomRangeZeroToMax(&game->random, 1.f) <= vader.chance_to_shoot) {
			VaderBullet bullet{};
			bullet.position = bullet.captured = vader.position;
			bullet.velocity.y = (-4.f + (wave * 0.1f)) * UpdateFrequency;
			bullet.frame = 0;
			game->vader_bullets[game->current_buffer].push_back(bullet);
		}
		//push the vader to the next buffer
		game->vaders[next_buffer].push_back(vader);
	}

	//Udpate the bigger vader that floats down from the top
	for (auto &vader : game->big_vaders[game->current_buffer]) {
		bool dead = false;
		for (auto &bullet : game->player_bullets[game->current_buffer]) {
			if (tfx_GetDistance(bullet.position.z, bullet.position.y, vader.position.z, vader.position.y) < 0.3f) {
				bullet.remove = true;
				vader.health--;
				tfx_AddSpawnLocation(game->game_pm, game->damage_index, &bullet.position.x, tfxSpawnLocationAdd_none);
				if (vader.health == 0) {
					dead = true;
					//blow up the big vader
					tfx_AddSpawnLocation(game->game_pm, game->big_explosion_index, &vader.position.x, tfxSpawnLocationAdd_none);
					game->score += 500;
					game->high_score = ZEST__MAX(game->score, game->high_score);
					if (vader.flags & VaderFlags_firing_laser) {
						tfx_SoftExpireEffect(game->game_pm, vader.laser);
					}
					//Add the power up effect that floats downward to the particle manager and set its position and scale
					PowerUp power_up;
					power_up.position = vader.position;
					power_up.location_id = tfx_AddSpawnLocation(game->game_pm, game->power_up_index, &power_up.position.x, tfxSpawnLocationAdd_none);
					if (power_up.location_id != tfxINVALID_SPAWN_LOCATION) {
						game->power_ups[game->current_buffer].push_back(power_up);
					}
					break;
				}
			}
		}
		if (dead) continue;
		vader.time += UpdateFrequency;
		vader.captured = vader.position;
		if (!(vader.flags & VaderFlags_in_position)) {
			vader.position.y = EaseOutQuad(ZEST__MIN(vader.time * .5f, 1.f)) * (vader.end_position.y - vader.start_position.y) + vader.start_position.y;
		}
		if (vader.time > 2.f && !(vader.flags & VaderFlags_charging_up) && !(vader.flags & VaderFlags_firing_laser)) {
			//The big vader has started to power up it's laser, add the charge up effect to the particle manager
			//Position at the tip of the vader
			tfxEffectID effect_index = tfx_AddEffectTemplateToStage(game->game_pm, game->charge_up);
			if (tfx_EffectIDIsValid(effect_index)) {
				zest_vec3 laser_offset = RotatePoint({ 0.f, .4f, 0.f }, { 0.f, 0.f, 0.f }, vader.angle - 90.f);
				zest_vec3 position = zest_AddVec3(vader.position, laser_offset);
				tfx_SetEffectPositionVec3(game->game_pm, effect_index, &position.x);
			}
			vader.flags |= VaderFlags_charging_up;
			vader.flags |= VaderFlags_in_position;
		}
		else if (vader.time > 3.f && vader.flags & VaderFlags_charging_up) {
			//Big vader has finished charging up so shoot the laser
			//Add the laser effect to the particle manager and set the position
			vader.laser = tfx_AddEffectTemplateToStage(game->game_pm, game->laser);
			zest_vec3 laser_offset = RotatePoint({ 0.f, .4f, 0.f }, { 0.f, 0.f, 0.f }, vader.angle - 90.f);
			zest_vec3 position = zest_AddVec3(vader.position, laser_offset);
			tfx_SetEffectPositionVec3(game->game_pm, vader.laser, &position.x);
			tfx_SetEffectRoll(game->game_pm, vader.laser, -tfx_DegreesToRadians(vader.angle));
			tfx_SetEffectOverallScale(game->game_pm, vader.laser, 2.f);
			//Set the height of the laser which will change the length of it. We want it to extend off of the screen
			tfx_SetEffectHeightMultiplier(game->game_pm, vader.laser, 3.f);
			vader.flags |= VaderFlags_firing_laser;
			vader.flags &= ~VaderFlags_charging_up;
		}
		else if (vader.flags & VaderFlags_firing_laser) {
			//While the laser is firing, rotate the laser effect and update it's position to keep it at the tip of the vader
			float time = (vader.time - 3.f) * .25f;
			vader.angle = EaseInOutQuad(ZEST__MIN(time * .5f, 1.f)) * (vader.end_angle - vader.start_angle) + vader.start_angle;
			zest_vec3 laser_offset = RotatePoint({ 0.f, .4f, 0.f }, { 0.f, 0.f, 0.f }, vader.angle - 90.f);
			zest_vec3 position = zest_AddVec3(vader.position, laser_offset);
			tfx_SetEffectPositionVec3(game->game_pm, vader.laser, &position.x);
			//Rotate the laser
			tfx_SetEffectRoll(game->game_pm, vader.laser, -tfx_DegreesToRadians(vader.angle));
			if (vader.angle == vader.end_angle) {
				vader.time = 0;
				vader.end_angle = vader.start_angle;
				vader.start_angle = vader.angle;
				//Now that we've reached the final angle of the laser, soft expire the effect so that the effect stops spawning particles 
				//and any remaining particles expire naturally
				tfx_SoftExpireEffect(game->game_pm, vader.laser);
				vader.flags &= ~VaderFlags_firing_laser;
			} else {
				zest_vec3 laser_normal = NormalizeVec3(&laser_offset);
				//Check to see if the laser is colliding with the player
				zest_vec3 offsetted_laser = zest_AddVec3(vader.position, laser_offset);
				if (game->state != GameState_game_over && IsLineCircleCollision(offsetted_laser, zest_AddVec3(offsetted_laser, zest_ScaleVec3(laser_normal, 20.f)), game->player.position, .3f)) {
					//Destroy the player
					tfx_AddSpawnLocation(game->game_pm, game->player_explosion_index, &game->player.position.x, tfxSpawnLocationAdd_none);
					game->state = GameState_game_over;
				}
			}
		}
		//push the big vader to the next buffer
		game->big_vaders[next_buffer].push_back(vader);
	}
	if (game->big_vaders[next_buffer].size()) {
		game->countdown_to_big_vader = tfx_RandomRangeFromTo(&game->random, 15.f, 35.f);
	}
}

void AddGotPowerUp(VadersGame *game) {
	tfxSpawnLocationID location_id = tfx_AddSpawnLocation(game->game_pm, game->got_power_up_index, &game->player.position.x, tfxSpawnLocationAdd_none);
	if (location_id != tfxINVALID_SPAWN_LOCATION) {
		game->got_power_ups[game->current_buffer].push_back(location_id);
	}
}

//The effect is finite so its locations remove themselves once it has played out, until then they follow the player
void UpdateGotPowerUps(VadersGame *game) {
	int next_buffer = !game->current_buffer;
	game->got_power_ups[next_buffer].clear();
	for (auto location_id : game->got_power_ups[game->current_buffer]) {
		if (tfx_SpawnLocationIsValid(game->game_pm, location_id)) {
			tfx_UpdateSpawnLocation(game->game_pm, location_id, &game->player.position.x);
			game->got_power_ups[next_buffer].push_back(location_id);
		}
	}
}

void UpdatePowerUps(VadersGame *game) {
	int next_buffer = !game->current_buffer;
	game->power_ups[next_buffer].clear();
	for (auto &power_up : game->power_ups[game->current_buffer]) {
		if (tfx_GetDistance(power_up.position.z, power_up.position.y, game->player.position.z, game->player.position.y) < 0.3f) {
			AddGotPowerUp(game);
			tfx_RemoveSpawnLocation(game->game_pm, power_up.location_id);
			game->player.rate_of_fire += 1 * UpdateFrequency;
			continue;
		}
		power_up.position.y -= UpdateFrequency;
		if (power_up.position.y < game->bottom_right_bound.y - 1.f) {
			tfx_RemoveSpawnLocation(game->game_pm, power_up.location_id);
			continue;
		}
		tfx_UpdateSpawnLocation(game->game_pm, power_up.location_id, &power_up.position.x);
		game->power_ups[next_buffer].push_back(power_up);
	}
}

//Each of these effects serves every instance of its kind, so they're added to the stage once and each instance gets a spawn location
//within them. The overall scale is set on the effect because it's shared by all of its locations
void AddSharedEffects(VadersGame *game) {
	game->player_bullet_index = tfx_AddEffectTemplateToStage(game->game_pm, game->player_bullet_effect);
	if (tfx_EffectIDIsValid(game->player_bullet_index)) {
		tfx_SetEffectBaseNoiseOffset(game->game_pm, game->player_bullet_index, game->noise_offset);
	}
	for (auto &bullet : game->player_bullets[game->current_buffer]) {
		bullet.location_id = tfx_AddSpawnLocation(game->game_pm, game->player_bullet_index, &bullet.position.x, tfxSpawnLocationAdd_none);
	}
	game->vader_explosion_index = tfx_AddEffectTemplateToStage(game->game_pm, game->vader_explosion_effect);
	if (tfx_EffectIDIsValid(game->vader_explosion_index)) {
		tfx_SetEffectOverallScale(game->game_pm, game->vader_explosion_index, 3.5f);
	}
	game->vader_explosion_2_index = tfx_AddEffectTemplateToStage(game->game_pm, game->vader_explosion_effect_2);
	if (tfx_EffectIDIsValid(game->vader_explosion_2_index)) {
		tfx_SetEffectOverallScale(game->game_pm, game->vader_explosion_2_index, 3.5f);
	}
	game->big_explosion_index = tfx_AddEffectTemplateToStage(game->game_pm, game->big_explosion);
	if (tfx_EffectIDIsValid(game->big_explosion_index)) {
		tfx_SetEffectOverallScale(game->game_pm, game->big_explosion_index, 2.5f);
	}
	game->player_explosion_index = tfx_AddEffectTemplateToStage(game->game_pm, game->player_explosion);
	if (tfx_EffectIDIsValid(game->player_explosion_index)) {
		tfx_SetEffectOverallScale(game->game_pm, game->player_explosion_index, 2.5f);
	}
	game->power_up_index = tfx_AddEffectTemplateToStage(game->game_pm, game->weapon_power_up);
	if (tfx_EffectIDIsValid(game->power_up_index)) {
		tfx_SetEffectOverallScale(game->game_pm, game->power_up_index, 3.f);
	}
	for (auto &power_up : game->power_ups[game->current_buffer]) {
		power_up.location_id = tfx_AddSpawnLocation(game->game_pm, game->power_up_index, &power_up.position.x, tfxSpawnLocationAdd_none);
	}
	game->damage_index = tfx_AddEffectTemplateToStage(game->game_pm, game->damage);
	game->got_power_up_index = tfx_AddEffectTemplateToStage(game->game_pm, game->got_power_up);
	if (tfx_EffectIDIsValid(game->got_power_up_index)) {
		tfx_SetEffectOverallScale(game->game_pm, game->got_power_up_index, 2.5f);
	}
	//Collect bursts are short so they're dropped rather than restarted in the new effect
	game->got_power_ups[game->current_buffer].clear();
}

void UpdatePlayerPosition(VadersGame *game, Player *player) {
	player->position = ScreenRay(game->context, (float)game->mouse_x, (float)game->mouse_y, 10.f, game->tfx_rendering.camera.position, game->tfx_rendering.uniform_buffer);
}

void UpdatePlayer(VadersGame *game, Player *player) {
	if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
		player->fire_count += player->rate_of_fire;
		if (player->fire_count >= 1.f) {
			player->fire_count = 0;
			PlayerBullet new_bullet{};
			new_bullet.position = player->position;
			new_bullet.location_id = tfx_AddSpawnLocation(game->game_pm, game->player_bullet_index, &new_bullet.position.x, tfxSpawnLocationAdd_none);
			if (new_bullet.location_id != tfxINVALID_SPAWN_LOCATION) {
				game->player_bullets[game->current_buffer].push_back(new_bullet);
			}
		}
	} else {
		player->fire_count = 1.f;
	}
	if (ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
		AddGotPowerUp(game);
	}
}

void UpdatePlayerBullets(VadersGame *game) {
	int next_buffer = !game->current_buffer;
	game->player_bullets[next_buffer].clear();
	zest_vec3 top_left = ScreenRay(game->context, 0.f, 0.f, 10.f, game->tfx_rendering.camera.position, game->tfx_rendering.uniform_buffer);
	tfx_SetEffectBaseNoiseOffset(game->game_pm, game->player_bullet_index, game->noise_offset);
	for (auto &bullet : game->player_bullets[game->current_buffer]) {
		if (bullet.remove) {
			//Soft expire so that the trail fades out rather than disappearing with the location
			tfx_SoftExpireSpawnLocation(game->game_pm, bullet.location_id, 0.f);
			continue;
		}
		bullet.position.y += bullet.speed * UpdateFrequency;
		if (bullet.position.y > top_left.y + 1.f) {
			tfx_SoftExpireSpawnLocation(game->game_pm, bullet.location_id, 0.f);
		}
		else {
			tfx_UpdateSpawnLocation(game->game_pm, bullet.location_id, &bullet.position.x);
			game->player_bullets[next_buffer].push_back(bullet);
		}
	}
}

void UpdateVaderBullets(VadersGame *game) {
	int next_buffer = !game->current_buffer;
	game->vader_bullets[next_buffer].clear();
	for (auto &bullet : game->vader_bullets[game->current_buffer]) {
		//Does the vader bullet collide with the player?
		if (game->state != GameState_game_over && tfx_GetDistance(bullet.position.z, bullet.position.y, game->player.position.z, game->player.position.y) < 0.3f) {
			//Blow up the player
			tfx_AddSpawnLocation(game->game_pm, game->player_explosion_index, &bullet.position.x, tfxSpawnLocationAdd_none);
			game->state = GameState_game_over;
			continue;
		}
		if (bullet.remove) {
			continue;
		}
		bullet.captured = bullet.position;
		bullet.position = zest_AddVec3(bullet.position, bullet.velocity);
		bullet.frame += 60.f * UpdateFrequency;
		if (bullet.position.y < game->top_left_bound.y + 1.f &&
			bullet.position.z > game->top_left_bound.z - 1.f &&
			bullet.position.y > game->bottom_right_bound.y - 1.f &&
			bullet.position.z < game->bottom_right_bound.z + 1.f) {
			//Push the bullet to the next buffer
			game->vader_bullets[next_buffer].push_back(bullet);
		}
	}
}

void SetParticleOption(VadersGame *game) {
	//Here we can alter the particle effects so that on slower PCs the particles can be toned down
	if (game->particle_option == 0) {
		tfx_ScaleTemplateGlobalMultiplier(game->background, tfxEffect_global_amount_index, .25f);
		//Restart the title/background effects
		tfx_SoftExpireEffect(game->background_pm, game->background_index);
		tfx_HardExpireEffect(game->title_pm, game->title_index);
		tfx_DisableTemplateEmitter(game->player_bullet_effect, "Player Bullet/Flare");
		//Disable the flare emitter in the title effect
		tfx_DisableTemplateEmitter(game->title, "Title/Flare");
		//Set the single spawn amount of the emitters with the big explosion effect
		tfx_SetTemplateSingleSpawnAmount(game->big_explosion, "Big Explosion/Ring Stretch", 100);
		tfx_SetTemplateSingleSpawnAmount(game->big_explosion, "Big Explosion/Ring Stretch.1", 100);
		//Scale the base amount of the cloud burst expand emitter
		tfx_ScaleTemplateEmitterGraph(game->big_explosion, "Big Explosion/Cloud Burst Expand", tfxEmitter_base_amount_index, 0.25f);
		//Tone down the player explosion as well
		tfx_SetTemplateSingleSpawnAmount(game->player_explosion, "Player Explosion/Ring Stretch", 100);
		tfx_SetTemplateSingleSpawnAmount(game->player_explosion, "Player Explosion/Ring Stretch.1", 100);
		tfx_ScaleTemplateEmitterGraph(game->player_explosion, "Player Explosion/Cloud Burst", tfxEmitter_base_amount_index, 0.25f);
		tfx_SetTemplateSingleSpawnAmount(game->got_power_up, "Got Power Up/Delayed Ellipse", 100);
		tfx_ScaleTemplateGlobalMultiplier(game->vader_explosion_effect, tfxEffect_global_amount_index, .25f);
		//For the laser scale the global amount to adjust the amount of all emitters within the effect
		tfx_ScaleTemplateGlobalMultiplier(game->laser, tfxEffect_global_amount_index, .5f);
		tfx_DisableTemplateEmitter(game->laser, "Laser/Flare");

		game->background_index = tfx_AddEffectTemplateToStage(game->background_pm, game->background);
		if (tfx_EffectIDIsValid(game->background_index)) {
			zest_vec3 position = zest_AddVec3(zest_ScaleVec3(game->tfx_rendering.camera.front, 12.f), game->tfx_rendering.camera.position);
			tfx_SetEffectPositionVec3(game->background_pm, game->background_index, &position.x);
		}
		game->title_index = tfx_AddEffectTemplateToStage(game->title_pm, game->title);
		if (tfx_EffectIDIsValid(game->title_index)) {
			zest_vec3 title_position = ScreenRay(game->context, zest_ScreenWidthf(game->context) * .5f, zest_ScreenHeightf(game->context) * .25f, 4.f, game->tfx_rendering.camera.position, game->tfx_rendering.uniform_buffer);
			tfx_SetEffectPositionVec3(game->title_pm, game->title_index, &title_position.x);
		}
	}
	else if (game->particle_option == 1) {
		tfx_ScaleTemplateGlobalMultiplier(game->background, tfxEffect_global_amount_index, .65f);
		tfx_SoftExpireEffect(game->background_pm, game->background_index);
		tfx_HardExpireEffect(game->title_pm, game->title_index);
		tfx_EnableTemplateEmitter(game->player_bullet_effect, "Player Bullet/Flare");
		tfx_ScaleTemplateEmitterGraph(game->player_bullet_effect, "Player Bullet/Flare", tfxEmitter_base_amount_index, 0.5f);
		tfx_DisableTemplateEmitter(game->title, "Title/Flare");
		tfx_SetTemplateSingleSpawnAmount(game->big_explosion, "Big Explosion/Ring Stretch", 200);
		tfx_SetTemplateSingleSpawnAmount(game->big_explosion, "Big Explosion/Ring Stretch.1", 250);
		tfx_ScaleTemplateEmitterGraph(game->big_explosion, "Big Explosion/Cloud Burst Expand", tfxEmitter_base_amount_index, 0.65f);
		tfx_SetTemplateSingleSpawnAmount(game->player_explosion, "Player Explosion/Ring Stretch", 200);
		tfx_SetTemplateSingleSpawnAmount(game->player_explosion, "Player Explosion/Ring Stretch.1", 250);
		tfx_ScaleTemplateEmitterGraph(game->player_explosion, "Player Explosion/Cloud Burst", tfxEmitter_base_amount_index, 0.65f);
		tfx_ScaleTemplateGlobalMultiplier(game->vader_explosion_effect, tfxEffect_global_amount_index, .65f);
		tfx_SetTemplateSingleSpawnAmount(game->got_power_up, "Got Power Up/Delayed Ellipse", 250);
		tfx_ScaleTemplateGlobalMultiplier(game->laser, tfxEffect_global_amount_index, 1.f);
		tfx_DisableTemplateEmitter(game->laser, "Laser/Flare");

		game->background_index = tfx_AddEffectTemplateToStage(game->background_pm, game->background);
		if (tfx_EffectIDIsValid(game->background_index)) {
			zest_vec3 position = zest_AddVec3(zest_ScaleVec3(game->tfx_rendering.camera.front, 12.f), game->tfx_rendering.camera.position);
			tfx_SetEffectPositionVec3(game->background_pm, game->background_index, &position.x);
		}
		game->title_index = tfx_AddEffectTemplateToStage(game->title_pm, game->title);
		if (tfx_EffectIDIsValid(game->title_index)) {
			zest_vec3 title_position = ScreenRay(game->context, zest_ScreenWidthf(game->context) * .5f, zest_ScreenHeightf(game->context) * .25f, 4.f, game->tfx_rendering.camera.position, game->tfx_rendering.uniform_buffer);
			tfx_SetEffectPositionVec3(game->title_pm, game->title_index, &title_position.x);
		}
	}
	else if (game->particle_option == 2) {
		tfx_ScaleTemplateGlobalMultiplier(game->background, tfxEffect_global_amount_index, 1.f);
		tfx_SoftExpireEffect(game->background_pm, game->background_index);
		tfx_EnableTemplateEmitter(game->player_bullet_effect, "Player Bullet/Flare");
		tfx_ScaleTemplateEmitterGraph(game->player_bullet_effect, "Player Bullet/Flare", tfxEmitter_base_amount_index, 1.f);
		tfx_EnableTemplateEmitter(game->title, "Title/Flare");
		tfx_SetTemplateSingleSpawnAmount(game->big_explosion, "Big Explosion/Ring Stretch", 400);
		tfx_SetTemplateSingleSpawnAmount(game->big_explosion, "Big Explosion/Ring Stretch.1", 500);
		tfx_ScaleTemplateEmitterGraph(game->big_explosion, "Big Explosion/Cloud Burst Expand", tfxEmitter_base_amount_index, 1.f);
		tfx_SetTemplateSingleSpawnAmount(game->player_explosion, "Player Explosion/Ring Stretch", 400);
		tfx_SetTemplateSingleSpawnAmount(game->player_explosion, "Player Explosion/Ring Stretch.1", 500);
		tfx_ScaleTemplateEmitterGraph(game->player_explosion, "Player Explosion/Cloud Burst", tfxEmitter_base_amount_index, 1.f);
		tfx_ScaleTemplateGlobalMultiplier(game->vader_explosion_effect, tfxEffect_global_amount_index, 1.f);
		tfx_SetTemplateSingleSpawnAmount(game->got_power_up, "Got Power Up/Delayed Ellipse", 566);
		tfx_ScaleTemplateGlobalMultiplier(game->laser, tfxEffect_global_amount_index, 1.f);
		tfx_EnableTemplateEmitter(game->laser, "Laser/Flare");

		game->background_index = tfx_AddEffectTemplateToStage(game->background_pm, game->background);
		if (tfx_EffectIDIsValid(game->background_index)) {
			zest_vec3 position = zest_AddVec3(zest_ScaleVec3(game->tfx_rendering.camera.front, 12.f), game->tfx_rendering.camera.position);
			tfx_SetEffectPositionVec3(game->background_pm, game->background_index, &position.x);
		}
		tfx_HardExpireEffect(game->title_pm, game->title_index);
		game->title_index = tfx_AddEffectTemplateToStage(game->title_pm, game->title);
		if (tfx_EffectIDIsValid(game->title_index)) {
			zest_vec3 title_position = ScreenRay(game->context, zest_ScreenWidthf(game->context) * .5f, zest_ScreenHeightf(game->context) * .25f, 4.f, game->tfx_rendering.camera.position, game->tfx_rendering.uniform_buffer);
			tfx_SetEffectPositionVec3(game->title_pm, game->title_index, &title_position.x);
		}
	}
	//The shared effects are already on the stage so they have to be restarted to pick up the template changes
	if (game->state != GameState_title) {
		tfx_SoftExpireEffect(game->game_pm, game->player_bullet_index);
		tfx_SoftExpireEffect(game->game_pm, game->vader_explosion_index);
		tfx_SoftExpireEffect(game->game_pm, game->vader_explosion_2_index);
		tfx_SoftExpireEffect(game->game_pm, game->big_explosion_index);
		tfx_SoftExpireEffect(game->game_pm, game->player_explosion_index);
		tfx_SoftExpireEffect(game->game_pm, game->power_up_index);
		tfx_SoftExpireEffect(game->game_pm, game->got_power_up_index);
		AddSharedEffects(game);
	}
}

void BuildUI(VadersGame *game) {
	//Draw the imgui window
	ImGui_ImplSDL2_NewFrame();
	ImGui::NewFrame();
	if (ImGui::IsKeyDown(ImGuiKey_Space)) {
		ImGui::Begin("Effects");
		ImGui::Text("FPS: %i", game->last_fps);
		ImGui::Text("Game Particles: %i", tfx_GetParticleCount(game->game_pm));
		ImGui::Text("Background Particles: %i", tfx_GetParticleCount(game->background_pm));
		ImGui::Text("Title Particles: %i", tfx_GetParticleCount(game->title_pm));
		ImGui::Text("Effects: %i", tfx_GetEffectCount(game->game_pm));
		ImGui::Text("Free Effects: %i", tfx_GetFreeEffectCount(game->game_pm));
		ImGui::Text("Emitters: %i", tfx_GetEmitterCount(game->game_pm));
		ImGui::Text("Position: %f, %f, %f", game->player.position.x, game->player.position.y, game->player.position.z);
		static bool filtering = false;
		static bool sync_fps = false;
		ImGui::Checkbox("Sync FPS", &sync_fps);
		if (ImGui::IsItemDeactivatedAfterEdit()) {
			if (sync_fps) {
				zest_EnableVSync(game->context);
			} else {
				zest_DisableVSync(game->context);
			}
		}
		static const char *options[3] = { "Low", "Medium", "High" };
		if (ImGui::BeginCombo("Particles", options[game->particle_option])) {
			for (int i = 0; i != 3; ++i)
			{
				bool is_selected = (game->particle_option == i);
				if (ImGui::Selectable(options[i], is_selected))
					if (game->particle_option != i) {
						game->particle_option = i;
						SetParticleOption(game);

					}
				if (is_selected) {
					ImGui::SetItemDefaultFocus();
				}
			}
			ImGui::EndCombo();
		}
		ImGui::Separator();
		if (ImGui::Button("Print Render Graph")) {
			game->request_graph_print = 1;
		}
		ImGui::End();
		//zest_imgui_DrawProfileWindow(game->context);
	}

	ImGui::Render();
	ImGui::UpdatePlatformWindows();
}

//Draw all the billboards for the game
void DrawPlayer(VadersGame *game, zest_layer layer) {
	zest_SetLayerColor(layer, 255, 255, 255, 255);
	zest_SetLayerIntensity(layer, 1.f);
	DrawBillboard(layer, game->player_image, &game->player.position.x, 0.f, 1.f, 1.f);
}

void DrawVaders(VadersGame *game, zest_layer layer, float lerp) {
	zest_SetLayerColor(layer, 255, 255, 255, 255);
	zest_SetLayerIntensity(layer, 1.f);
	for (Vader &vader : game->vaders[game->current_buffer]) {
		zest_vec3 tween = zest_LerpVec3(&vader.captured, &vader.position, lerp);
		DrawBillboard(layer, vader.image, &tween.x, tfx_DegreesToRadians(vader.angle), 0.5f, 0.5f);
	}
	for (Vader &vader : game->big_vaders[game->current_buffer]) {
		zest_vec3 tween = zest_LerpVec3(&vader.captured, &vader.position, lerp);
		DrawBillboard(layer, vader.image, &tween.x, tfx_DegreesToRadians(vader.angle), 1.f, 1.f);
	}
}

void DrawVaderBullets(VadersGame *game, zest_layer layer, float lerp) {
	for (auto &bullet : game->vader_bullets[game->current_buffer]) {
		int frame_offset = (int)bullet.frame % 64;
		zest_vec3 tween = zest_LerpVec3(&bullet.captured, &bullet.position, lerp);
		zest_SetLayerColor(layer, 255, 255, 255, 0);
		zest_SetLayerIntensity(layer, 1.2f);
		DrawBillboard(layer, game->vader_bullet_image + frame_offset, &tween.x, 0.f, 0.25f, 0.25f);
		zest_SetLayerColor(layer, 255, 128, 64, 0);
		zest_SetLayerIntensity(layer, .5f);
		DrawBillboard(layer, game->vader_bullet_glow_image, &tween.x, 0.f, 0.65f, 0.65f);
	}
}

void ResetGame(VadersGame *game) {
	tfx_ClearStage(game->game_pm, false);
	game->vaders[game->current_buffer].clear();
	game->big_vaders[game->current_buffer].clear();
	game->player_bullets[game->current_buffer].clear();
	game->vader_bullets[game->current_buffer].clear();
	game->power_ups[game->current_buffer].clear();
	AddSharedEffects(game);
	game->player.rate_of_fire = 4.f * UpdateFrequency;
	game->score = 0;
	game->current_wave = 0;
	game->countdown_to_big_vader = tfx_RandomRangeFromTo(&game->random, 15.f, 35.f);
}

//A simple example to render the particles. This is for when the particle manager has one single list of sprites rather than grouped by effect
void RenderParticles3d(tfx_stage pm, VadersGame *game, zest_layer layer) {
	zest_tfx_RenderParticles(pm, &game->tfx_rendering);
	int fif = zest_GetLayerFrameInFlight(layer);
	game->index_offset[fif ^ 1] = zest_GetInstanceLayerCount(layer);
}

//The pipeline zest_tfx_InitLayerPipelines made for the layer's flags
zest_pipeline_template LayerPipeline(VadersGame *game, tfxU32 layer_index) {
	tfxLayerFlags flags = tfx_GetLayerFlags(game->library, layer_index);
	int writes_depth = (flags & tfxLayerFlags_writes_depth) != 0;
	int lit = (flags & tfxLayerFlags_lit) != 0;
	tfxU32 blend_mode = (flags & tfxLayerFlags_blend_mask) / tfxLayerFlags_blend_multiply;
	return blend_mode && !writes_depth ? game->tfx_rendering.particles.blend_pipelines[blend_mode - 1][lit] : game->tfx_rendering.particles.layer_pipelines[writes_depth][lit];
}

//Render the particles by effect
void RenderEffectParticles(tfx_stage pm, VadersGame *game, zest_layer layer) {
	int fif = zest_GetLayerFrameInFlight(layer);
	zest_pipeline_template current_pipeline = NULL;
	tfx_instance_t *billboards = nullptr;
	tfx_effect_instance_data_t *instance_data;
	tfxU32 instance_count = 0;
	const tfxU32 layer_count = tfx_GetLayerCount(game->library);
	for (tfxU32 layer_index = 0; layer_index != layer_count; ++layer_index) {
		zest_pipeline_template pipeline = LayerPipeline(game, layer_index);
		if (pipeline != current_pipeline) {
			zest_StartInstanceDrawing(layer, pipeline);
			//Because we're drawing the background first without using per effect drawing, we need to send the starting offset of the sprite
			//instances in the layer so that the previous sprite lookup in the shader is aligned properly. Every new instruction needs it.
			tfx_push_constants_t *push = (tfx_push_constants_t *)zest_GetLayerPushConstants(layer);
			push->index_offset = game->index_offset[fif];
			current_pipeline = pipeline;
		}
		while (tfx_GetNextInstanceBuffer(pm, layer_index, &billboards, &instance_data, &instance_count)) {
			zest_draw_buffer_result result = zest_DrawInstanceBuffer(layer, billboards, instance_count);
		}
		tfx_ResetInstanceBufferLoopIndex(pm);
	}
}

void UploadGameLayerData(const zest_command_list command_list, void *user_data) {
	VadersGame *game = (VadersGame*)user_data;

	zest_layer font_layer = zest_GetLayer(game->font_layer_handle);
	zest_layer billboard_layer = zest_GetLayer(game->billboard_layer_handle);
	zest_buffer billboard_staging = zest_GetLayerStagingVertexBuffer(billboard_layer);
	zest_buffer font_staging = zest_GetLayerStagingVertexBuffer(font_layer);
	zest_buffer billboard_device = zest_GetLayerResourceBuffer(billboard_layer);
	zest_buffer font_device = zest_GetLayerResourceBuffer(font_layer);

	zest_buffer_uploader_t billboard_upload = { 0, billboard_staging, billboard_device, 0 };
	zest_buffer_uploader_t font_upload = { 0, font_staging, font_device, 0 };

	zest_size memory_in_use = zest_GetLayerVertexMemoryInUse(billboard_layer);
	if (memory_in_use && billboard_device) {
		zest_AddCopyCommand(command_list->context, &billboard_upload, billboard_staging, billboard_device, memory_in_use);
	}

	memory_in_use = zest_GetLayerVertexMemoryInUse(font_layer);
	if (memory_in_use && font_device) {
		zest_AddCopyCommand(command_list->context, &font_upload, font_staging, font_device, memory_in_use);
	}

	zest_cmd_UploadBuffer(command_list, &billboard_upload);
	zest_cmd_UploadBuffer(command_list, &font_upload);
}

void RenderGameSprites(zest_command_list command_list, void *user_data) {
	VadersGame *game = (VadersGame*)user_data;
	zest_layer billboard_layer = zest_GetLayer(game->billboard_layer_handle);
	zest_layer font_layer = zest_GetLayer(game->font_layer_handle);
	zest_DrawInstanceLayer(command_list, billboard_layer);
	zest_DrawInstanceLayer(command_list, font_layer);
}

void VadersGame::Update(float ellapsed) {
	zest_UpdateDevice(device);
	zest_tfx_UpdateLibraryGPUData(context, &tfx_rendering, &global_buffers);

	UpdatePlayerPosition(this, &player);

	UpdateMouse(this);

	zest_layer font_layer = zest_GetLayer(font_layer_handle);
	zest_layer billboard_layer = zest_GetLayer(billboard_layer_handle);
	zest_layer tfx_layer = zest_GetLayer(tfx_rendering.layer);

	zest_uniform_buffer uniform_buffer = zest_GetUniformBuffer(tfx_rendering.uniform_buffer);

	if (zest_BeginFrame(context)) {
		//Make sure that the correct uniform_index is acquired by calling this AFTER zest_BeginFrame
		//because that's where the current frame in flight is rotated to the next one. Failure to do so
		//can result in visible glitches in the rendering that uses the uniform buffer for transforms
		//because it will be reading from the buffer that's being written to at the same time
		billboard_push.uniform_index = zest_GetUniformBufferDescriptorIndex(uniform_buffer);

		zest_StartTimerLoop(tfx_rendering.timer) {
			//Render based on the current game state
			if (state == GameState_title) {
				if (!ImGui::IsKeyDown(ImGuiKey_Space)) {
					if (!wait_for_mouse_release && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
						ResetGame(this);
						vaders[current_buffer].clear();
						state = GameState_game;
						wait_for_mouse_release = true;
					} else if (wait_for_mouse_release && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
						wait_for_mouse_release = false;
					}
				}
			}
			else if (state == GameState_game) {
				if (!paused) {
					//We can alter the noise offset so that the bullet noise particles cycle their noise offsets to avoid repetition in the noise patterns
					noise_offset += 1.f * UpdateFrequency;
					//Update all the game objects
					UpdatePlayer(this, &player);
					UpdateVaders(this);
					UpdateVaderBullets(this);
					UpdatePlayerBullets(this);
					UpdatePowerUps(this);
					UpdateGotPowerUps(this);
					current_buffer = current_buffer ^ 1;
					if (vaders[current_buffer].size() == 0) {
						current_wave++;
						SpawnInvaderWave(this);
					}
					if (big_vaders[current_buffer].size() == 0 && countdown_to_big_vader <= 0) {
						SpawnBigVader(this);
					}
					else {
						countdown_to_big_vader -= UpdateFrequency;
					}
				}
			}
			else if (state == GameState_game_over) {
				noise_offset += 1.f * UpdateFrequency;
				//Update all the game objects
				UpdateVaders(this);
				UpdateVaderBullets(this);
				UpdatePlayerBullets(this);
				UpdatePowerUps(this);
				UpdateGotPowerUps(this);
				current_buffer = current_buffer ^ 1;
				if (!ImGui::IsKeyDown(ImGuiKey_Space)) {
					if (!wait_for_mouse_release && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
						state = GameState_title;
						wait_for_mouse_release = true;
						//Clear out the title effect manager and restart the effect. This is so that when the shader tries to 
						//lerp with particles in the previous it won't be able to because they've already been replaced with other
						//sprite data while the game was playing. If you didn't want to do this then you could just give the title
						//effect manager it's own layer and sprite buffer to render particles with, but I just simlify things here
						//by restarting the effect instead.
						tfx_HardExpireEffect(title_pm, title_index);
						tfx_ClearStage(title_pm, false);
						title_index = tfx_AddEffectTemplateToStage(title_pm, title);
						if (tfx_EffectIDIsValid(title_index)) {
							zest_vec3 title_position = ScreenRay(context, zest_ScreenWidthf(context) * .5f, zest_ScreenHeightf(context) * .25f, 4.f, tfx_rendering.camera.position, tfx_rendering.uniform_buffer);
							tfx_SetEffectPositionVec3(title_pm, title_index, &title_position.x);
						}
					} else if (wait_for_mouse_release && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
						wait_for_mouse_release = false;
					}
				}
			}
			//Draw the Imgui window
			BuildUI(this);
		} zest_EndTimerLoop(tfx_rendering.timer);

		zest_uint fif = zest_CurrentFIF(context);

		tfx_SetStageCamera(title_pm, &tfx_rendering.camera.front.x, &tfx_rendering.camera.position.x);
		tfx_SetStageCamera(game_pm, &tfx_rendering.camera.front.x, &tfx_rendering.camera.position.x);

		//Updated once every tick has run, a sub-step per tick, because tfx_UpdateStageSubSteps returns while the work is still running and a later tick would change the stage underneath it
		if (pending_ticks > 0) {
			tfx_UpdateStageSubSteps(background_pm, FrameLength, (tfxU32)pending_ticks);
			if (state == GameState_title) {
				tfx_UpdateStageSubSteps(title_pm, FrameLength, (tfxU32)pending_ticks);
			} else if (state == GameState_game_over || !paused) {
				tfx_UpdateStageSubSteps(game_pm, FrameLength, (tfxU32)pending_ticks);
			}
		}
		//Stages are added whether or not they were updated this frame, so a paused game keeps its ribbons
		zest_tfx_BeginRibbons(&ribbon_renderer);
		//zest_tfx_AddRibbonStage(&ribbon_renderer, background_pm);
		zest_tfx_AddRibbonStage(&ribbon_renderer, state == GameState_title ? title_pm : game_pm);
		zest_SetMSDFFontDrawing(font_layer, &font, &font_resources);
		zest_SetLayerColor(font_layer, 255, 255, 255, 255);
		//Do all the rendering outside of the update loop
		//Set the font drawing to the font we loaded in the Init function
		zest_SetMSDFFontDrawing(font_layer, &font, &font_resources);
		//Render the background particles
		if (zest_TimerUpdateWasRun(&tfx_rendering.timer)) {
			zest_ResetInstanceLayer(tfx_layer);
			RenderParticles3d(background_pm, this, tfx_layer);
		}

		if (state == GameState_title) {
			//If showing the title screen, render the title particles
			if (zest_TimerUpdateWasRun(&tfx_rendering.timer)) {
				RenderEffectParticles(title_pm, this, tfx_layer);
			}
			//Draw the start text
			zest_DrawMSDFText(font_layer, zest_ScreenWidthf(context) * .5f, zest_ScreenHeightf(context) * .5f, .5f, .5f, .5f, 0.f, "Press Button to Start");
			zest_StartInstanceDrawing(billboard_layer, billboard_pipeline);
			zest_SetLayerPushConstants(billboard_layer, &billboard_push, sizeof(billboard_push_constant_t));
			DrawPlayer(this, billboard_layer);
		} else if (state == GameState_game) {
			//If the game is in the play state draw all the game billboards
			//Set the billboard drawing to the sprite texture
			zest_StartInstanceDrawing(billboard_layer, billboard_pipeline);
			zest_SetLayerPushConstants(billboard_layer, &billboard_push, sizeof(billboard_push_constant_t));
			//Draw the player and vaders
			DrawPlayer(this, billboard_layer);
			DrawVaders(this, billboard_layer, (float)tfx_rendering.timer.lerp);
			//Render all of the game particles
			if (zest_TimerUpdateWasRun(&tfx_rendering.timer)) {
				RenderEffectParticles(game_pm, this, tfx_layer);
			}
			//Set the billboard drawing back to the sprite texture (after rendering the particles with the particle texture)
			//We want to draw the vader bullets over the top of the particles so that they're easier to see
			zest_StartInstanceDrawing(billboard_layer, billboard_pipeline);
			zest_SetLayerPushConstants(billboard_layer, &billboard_push, sizeof(billboard_push_constant_t));
			DrawVaderBullets(this, billboard_layer, (float)tfx_rendering.timer.lerp);
			//Draw some text for score and wave
			zest_DrawMSDFText(font_layer, zest_ScreenWidthf(context) * .5f, zest_ScreenHeightf(context) * .95f, .5f, .5f, .3f, 0.f, "%i", score);
			zest_DrawMSDFText(font_layer, zest_ScreenWidthf(context) * .05f, zest_ScreenHeightf(context) * .95f, 0.f, .5f, .3f, 0.f, "High Score: %i", high_score);
			zest_DrawMSDFText(font_layer, zest_ScreenWidthf(context) * .95f, zest_ScreenHeightf(context) * .95f, 1.f, .5f, .3f, 0.f, "Wave: %i", (int)current_wave);
		} else if (state == GameState_game_over) {
			//Game over but keep drawing vaders until the player presses the mouse again to go back to the title screen
			zest_StartInstanceDrawing(billboard_layer, billboard_pipeline);
			zest_SetLayerPushConstants(billboard_layer, &billboard_push, sizeof(billboard_push_constant_t));
			DrawVaders(this, billboard_layer, (float)tfx_rendering.timer.lerp);
			if (zest_TimerUpdateWasRun(&tfx_rendering.timer)) {
				RenderEffectParticles(game_pm, this, tfx_layer);
			}
			zest_StartInstanceDrawing(billboard_layer, billboard_pipeline);
			zest_SetLayerPushConstants(billboard_layer, &billboard_push, sizeof(billboard_push_constant_t));
			DrawVaderBullets(this, billboard_layer, (float)tfx_rendering.timer.lerp);
			zest_DrawMSDFText(font_layer, zest_ScreenWidthf(context) * .5f, zest_ScreenHeightf(context) * .5f, .5f, .5f, 1.f, 0.f, "GAME OVER");
		}

		cache_info.draw_imgui = zest_imgui_HasGuiToDraw(&imgui);
		cache_info.draw_ribbons = zest_tfx_HasRibbonsToDraw(&ribbon_renderer);
		zest_frame_graph_cache_key_t cache_key = {};
		cache_key = zest_InitialiseCacheKey(context, &cache_info, sizeof(RenderCacheInfo));

		//To ensure that the imgui buffers are updated with the latest vertex data make sure you call it
		//after zest_BeginFrame every frame.
		//The background updates with the same elapsed time as the other stages, so its interpolation factor serves all three
		zest_tfx_UpdateUniformBuffer(context, &tfx_rendering, background_pm);
		zest_SetSwapchainClearColor(context, 0.f, 0.f, .2f, 1.f);

		zest_frame_graph frame_graph = zest_GetCachedFrameGraph(context, &cache_key);
		if (!frame_graph) {
			if (zest_BeginFrameGraph(context, "TimelineFX Render Graph", &cache_key)) {
				//zest_WaitForSignal(tfx_rendering.timeline, 100000);
				//---------------------------------Resources-------------------------------------------------------
				zest_resource_node billboard_layer_resource = zest_AddTransientLayerResource("Billboards", billboard_layer, false);
				zest_resource_node font_layer_resources = zest_AddTransientLayerResource("Fonts", font_layer, false);
				zest_ImportSwapchainResource();
				//--------------------------------------------------------------------------------------------------

				//------------------------ Particles Pass ----------------------------------------------------------
				//Uploads the particle layer and draws it with the ribbons in one pass, under the game sprites
				zest_tfx_AddParticlesAndRibbonsToFrameGraph(&ribbon_renderer, NULL, 0);
				//--------------------------------------------------------------------------------------------------

				//-------------------------Game Transfer Pass-------------------------------------------------
				zest_BeginTransferPass("Upload layers"); {
					zest_ConnectOutput(billboard_layer_resource);
					zest_ConnectOutput(font_layer_resources);
					zest_SetPassTask(UploadGameLayerData, this);
					zest_EndPass();
				}
				//--------------------------------------------------------------------------------------------------

				//------------------------ Sprites Pass -----------------------------------------------------------
				zest_BeginRenderPass("Sprites Pass"); {
					zest_ConnectInput(billboard_layer_resource);
					zest_ConnectInput(font_layer_resources);
					zest_SetPassTask(RenderGameSprites, this);
					zest_ConnectSwapChainOutput();
					zest_EndPass();
				}
				//----------------------------------------------------------------------------------------------------

				//------------------------ ImGui Pass ----------------------------------------------------------------
				//If there's imgui to draw then draw it
				zest_pass_node imgui_pass = zest_imgui_BeginPass(&imgui, imgui.main_viewport); {
					if (imgui_pass) {
						zest_ConnectSwapChainOutput();
						zest_EndPass();
					}
				}
				//----------------------------------------------------------------------------------------------------

				//zest_SignalTimeline(tfx_rendering.timeline);
				//Compile frame graph. 
				frame_graph = zest_EndFrameGraph();
			}
		}
		zest_ResetValidationErrors(device);
		zest_EndFrame(context, frame_graph);
		//zest_uint validation_count = zest_GetValidationErrorCount(device);
		zest_uint validation_count = 0;
		if (request_graph_print > 0 || validation_count > 0) {
			//You can print out the render graph for debugging purposes
			zest_PrintCompiledFrameGraph(frame_graph);
			request_graph_print--;
		}
	}

	//Render any additional viewports
	ImGui::RenderPlatformWindowsDefault(NULL, &imgui);

	if (zest_SwapchainWasRecreated(context)) {
		top_left_bound = ScreenRay(context, 0.f, 0.f, 10.f, tfx_rendering.camera.position, tfx_rendering.uniform_buffer);
		bottom_right_bound = ScreenRay(context, zest_ScreenWidthf(context), zest_ScreenHeightf(context), 10.f, tfx_rendering.camera.position, tfx_rendering.uniform_buffer);
		zest_SetLayerViewPort(font_layer, 0, 0, zest_ScreenWidth(context), zest_ScreenHeight(context), zest_ScreenWidthf(context), zest_ScreenHeightf(context));
		zest_UpdateFontTransform(&font);
		zest_SetLayerViewPort(billboard_layer, 0, 0, zest_ScreenWidth(context), zest_ScreenHeight(context), zest_ScreenWidthf(context), zest_ScreenHeightf(context));
	}
}

//Update callback called from Zest
void MainLoop(VadersGame *game) {
	zest_microsecs running_time = zest_Microsecs();
	zest_microsecs frame_time = 0;
	zest_uint frame_count = 0;
	int running = 1;
	int frame = 0;
	SDL_Event event;

	while (running && !ExampleFrameLimitReached(&game->options, frame)) {
		++frame;
		running = PollSDLEvents(game->context, &event);
		zest_microsecs current_frame_time = zest_Microsecs() - running_time;
		running_time = zest_Microsecs();
		frame_time += current_frame_time;
		frame_count += 1;
		if (frame_time >= ZEST_MICROSECS_SECOND) {
			frame_time -= ZEST_MICROSECS_SECOND;
			game->last_fps = frame_count;
			frame_count = 0;
		}

		float ellapsed = (float)current_frame_time;

		game->Update(ellapsed);
	}
}

int main(int argc, char *argv[]) {
	if (!TimelineFXShadersAvailable("zest-vaders")) return 0;

	zest_create_context_info_t create_info = zest_CreateContextInfo();
	ZEST__FLAG(create_info.flags, zest_context_init_flag_enable_vsync);
	//ZEST__FLAG(create_info.flags, zest_context_init_flag_gpu_profiling);
	//ZEST__FLAG(create_info.flags, zest_context_init_flag_cpu_profiling);

	VadersGame game = { 0 };
	//--vulkan, --d3d12, --validate, --validate-sync and --frames N, see examples/Common/example_platform.h
	game.options = ParseExampleOptions(argc, argv);
	tfx_BeginTimelineFX(tfx_GetDefaultThreadCount(), zloc__MEGABYTE(128));

	//Create a window using SDL2. We must do this before setting up the device as it's needed to get
	//the extensions info.
	zest_window_data_t window_data = zest_implsdl2_CreateWindow(50, 50, 1280, 768, 0, "Vaders");

	//Create the device for the chosen backend
	game.device = CreateExampleDevice(&window_data, &game.options, 0);
	if (!game.device) {
		tfx_EndTimelineFX();
		return 1;
	}

	//Initialise Zest
	game.context = zest_CreateContext(game.device, &window_data, &create_info);

	game.Init();
	MainLoop(&game);

	for (int i = 0; i != 2; ++i) {
		game.player_bullets[i].free();
		game.vaders[i].free();
		game.big_vaders[i].free();
		game.vader_bullets[i].free();
		game.power_ups[i].free();
		game.got_power_ups[i].free();
	}

	ImGui_ImplSDL2_Shutdown();
	zest_imgui_Destroy(&game.imgui);
	FreeTimelineFXShaderSession(game.device, game.shader_session);
	int exit_code = FinishExample(game.device, &game.options);
	tfx_EndTimelineFX();

	return exit_code;
}
