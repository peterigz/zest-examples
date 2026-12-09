# Dear ImGui Template

Shows how to integrate Dear ImGui with Zest, including docking and multiple viewport support.

## What It Does

Sets up a complete ImGui environment with:
- Docking workspace using `ImGui::DockSpaceOverViewport`
- Multiple viewport support for dragging ImGui windows outside the main window
- Custom font loading and texture rebuilding
- ImGui demo window for reference

## Running

Run from the root of the Zest repository, as the font and image paths are relative to it.

- D3D12 is the default in a build configured with `ZEST_ENABLE_D3D12`, falling back to Vulkan if the D3D12 device can't be created. Otherwise it runs on Vulkan.
- `--vulkan` or `--d3d12` chooses the backend, with no fallback
- `--validate` turns on the validation layers and exits with 1 on any validation error
- `--validate-sync` adds Vulkan synchronisation validation, or D3D12 GPU-based validation, to `--validate`
- `--frames N` exits after N frames

## Zest Features Used

- **ImGui Integration**: `zest_imgui_Initialise`, `zest_imgui_DarkStyle` via impl_imgui
- **Font Texture**: `zest_imgui_RebuildFontTexture` for custom fonts
- **Viewport Rendering**: `zest_imgui_RenderViewport` for main viewport
- **Multi-Viewport**: `ImGui::RenderPlatformWindowsDefault` with Zest imgui context
- **Frame Graph**: Simple ImGui-only render pass
- **Timer System**: 60 FPS update rate for ImGui
- **Window Callbacks**: `zest_implglfw_DestroyWindow` for viewport cleanup
