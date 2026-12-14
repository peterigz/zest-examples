# Render Targets / Bloom Effect

Demonstrates bloom/blur effects using compute shader down/up sampling with multiple render targets.

## What It Does

Implements a bloom post-processing effect:
1. Render MSDF text to a 1-mip HDR scene render target
2. Downsample and upsample through half-resolution mip chains in a single compute pass
3. Composite the scene and half-resolution bloom onto the swapchain

The bloom strength is controlled by mouse X position.

## Running

Run from the root of the Zest repository, as the font and shader paths are relative to it.

- D3D12 is the default in a build configured with `ZEST_ENABLE_D3D12`, falling back to Vulkan if the D3D12 device can't be created. Otherwise it runs on Vulkan.
- `--vulkan` or `--d3d12` chooses the backend, with no fallback
- `--validate` turns on the validation layers and exits with 1 on any validation error
- `--validate-sync` adds Vulkan synchronisation validation, or D3D12 GPU-based validation, to `--validate`
- `--frames N` exits after N frames

## Zest Features Used

- **Frame Graph**: Multi-pass with transfer, render, compute (bloom downsample and upsample), composite
- **Compute Shaders**: `zest_CreateCompute` for downsampler and upsampler
- **Transient Resources**: `zest_AddTransientImageResource` for the HDR scene and half-resolution bloom mip chains
- **Mip-Level Access**: `zest_GetTransientSampledMipBindlessIndexes` for per-mip bindless indices
- **Storage Images**: Writing to specific mip levels via compute shaders
- **Fullscreen Pipeline**: `zest_SetPipelineDisableVertexInput` for composite pass
- **Image Barriers**: `zest_cmd_InsertComputeImageBarrier` between mip dispatches

### From zest-utilities.h - not part of the zest API, just used to share common functions between examples.
- **MSDF Fonts**: `zest_CreateFontLayer`, `zest_DrawMSDFText`

## Controls

- **Mouse X**: Adjust bloom strength
