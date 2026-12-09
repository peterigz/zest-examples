# Indirect Draw

Renders 8192 asteroid instances around a lava planet using GPU-side frustum culling and indirect draw commands.

## What It Does

Extends the [`zest-instancing`](../zest-instancing/README.md) example with a compute-driven GPU frustum culling pipeline. Instead of drawing all 8192 asteroids unconditionally, the GPU determines which instances are visible and fills the indirect draw command each frame:

1. **Reset Indirect**: A compute pass initializes the `zest_draw_indexed_indirect_command_t` buffer with the rock mesh offsets and resets `instanceCount` to `0`.
2. **Frustum Cull**: A compute pass tests each asteroid's bounding sphere against the six camera view frustum planes (extracted with `zest_CalculateFrustumPlanes`). Visible instances are written to a compacted output buffer while atomically incrementing `instanceCount`.
3. **Render**: The geometry pass renders the space skybox, draws only the visible asteroids via `zest_cmd_DrawIndexedIndirect` (binding the compacted buffer as vertex binding 1), and renders the lava planet. The CPU never reads back the visible count.

An optional frustum contraction control in ImGui pulls the left and right frustum planes inward so culling can be seen happening directly inside the viewport.

## Running

Run from the root of the Zest repository, as the shader, model and texture paths are relative to it.

- D3D12 is the default in a build configured with `ZEST_ENABLE_D3D12`, falling back to Vulkan if the D3D12 device can't be created. Otherwise it runs on Vulkan.
- `--vulkan` or `--d3d12` chooses the backend, with no fallback
- `--validate` turns on the validation layers and exits with 1 on any validation error
- `--validate-sync` adds Vulkan synchronisation validation, or D3D12 GPU-based validation, to `--validate`
- `--frames N` exits after N frames

## Zest Features Used

- **Indirect Drawing**: `zest_cmd_DrawIndexedIndirect` with `zest_draw_indexed_indirect_command_t` and `zest_buffer_type_indirect`
- **Compute Shaders**: `zest_CreateCompute`, `zest_cmd_BindComputePipeline`, `zest_cmd_DispatchCompute` for indirect command reset and frustum culling
- **Storage Buffers**: `zest_buffer_type_storage` (all instances), `zest_buffer_type_vertex_storage` (compacted visible instances bound as vertex input), and `zest_buffer_type_indirect` (GPU-written draw command)
- **Frame Graph**: Multi-pass compute-to-graphics pipeline (Reset Indirect -> Frustum Cull -> Instancing Pass -> ImGui) with `zest_ImportBufferResource`, transient depth buffer (`zest_AddTransientImageResource`), automatic barriers, and graph caching (`zest_InitialiseCacheKey`)
- **Bindless Descriptors**: `zest_AcquireStorageBufferIndex` for compute/indirect buffers; `zest_AcquireSampledImageIndex` for 2D, texture array (`zest_texture_array_binding`), and cubemap (`zest_texture_cube_binding`) textures
- **Frustum Planes**: `zest_CalculateFrustumPlanes` to extract camera frustum planes for GPU-side culling
- **Instance Mesh Layer**: `zest_CreateInstanceMeshLayer`, `zest_AddMeshToLayer`, `zest_GetLayerMeshOffsets` for rock and skybox mesh storage
- **Pipeline Templates**: Multiple pipelines (rock with vertex + instance bindings, planet, skybox) via `zest_CreatePipelineTemplate` and `zest_CopyPipelineTemplate`
- **Uniform Buffers & Push Constants**: View/projection matrices, frustum planes, and animation speeds in `zest_CreateUniformBuffer`; bindless indices and cull parameters via `zest_cmd_SendPushConstants`
- **Immediate Transfers**: `zest_imm_BeginCommandBuffer` / `zest_imm_CopyBuffer` with `zest_CreateStagingBuffer` for initial buffer uploads
- **ImGui Integration**: Interactive culling controls, VSync toggle, and `zest_PrintCompiledFrameGraph`

### From zest-utilities.h - not part of the zest API, just used to share common functions between examples.
- **KTX Textures & GLTF Loading**: `zest_LoadKTX` for planet, rock array, and cubemap textures; `LoadGLTFScene` for planet and rock meshes

## Controls

- **Right Mouse + WASD**: Move camera
- **Right Mouse + Mouse Move**: Look around
- **GPU Frustum Culling checkbox**: Toggle GPU frustum culling on/off
- **Contract Frustum**: Drag to pull the left and right frustum planes inward to visualize culling on screen
- **Toggle Refresh Rate Sync**: Toggle VSync on/off
- **Print Frame Graph**: Print the compiled frame graph structure to the console
