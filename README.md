# Zest Examples

Example applications, assets, and helper utilities (`zest_utilities.h`, `implementations/impl_timelinefx.{h,c}`) demonstrating [Zest](https://github.com/peterigz/zest).

Looking to start a blank Zest + Dear ImGui project instead? Use the [zest-template](https://github.com/peterigz/zest-template) repository.

## Prerequisites

- **CMake 3.24+** (with Vulkan) or **3.14+** (D3D12 only, Metal only, or `ZEST_ENABLE_SHADERC=OFF`)
- **C++17 compiler** (MSVC 2019+, GCC 9+, or Clang 10+)
- **Backend SDKs:**
  - **Windows:** D3D12 builds out of the box (CMake downloads Agility SDK, DXC, and SDL2 if not installed). Install the [Vulkan SDK](https://vulkan.lunarg.com/) for the Vulkan backend or Slang examples.
  - **macOS:** Metal builds by default; install the Vulkan SDK (`VULKAN_SDK`) or `brew install sdl2 shaderc spirv-cross`.
  - **Linux:** `sudo apt install libsdl2-dev libvulkan-dev libshaderc-dev glslang-dev spirv-tools` (or equivalent for your distribution).

## Clone and Build

```bash
git clone --recursive https://github.com/peterigz/zest-examples.git
cd zest-examples

cmake -B build
cmake --build build --config Release
```

Run examples from the repository root so relative paths under `examples/assets/` resolve:

```bash
# Windows
build\examples\SDL2\Release\zest-pbr-deferred.exe

# Linux / macOS
./build/examples/SDL2/zest-pbr-deferred
```

### Options

| Flag | Description |
|------|-------------|
| `-DZEST_DIR=<path>` | Build against a local Zest checkout instead of `submodules/zest` |
| `-DZEST_ENABLE_SLANG=ON` | Enable Slang examples (`zest-compute-example`, `zest-vaders`, `zest-timelinefx`, `zest-timelinefx-particle-techniques`) |
| `-DZEST_ENABLE_D3D12=OFF` | Disable D3D12 on Windows |
| `-DZEST_ENABLE_VULKAN=OFF` | Disable Vulkan (D3D12-only on Windows, Metal-only on macOS) |
| `-DZEST_ENABLE_METAL=OFF` | Disable Metal on macOS |
| `-DZEST_ENABLE_SHADERC=OFF` | Build without shaderc (precompiled SPIR-V or Slang only) |

### Runtime Arguments

Multi-backend examples accept:
- `--d3d12`, `--vulkan`, or `--metal` to select a specific backend (defaults to D3D12 on Windows, Metal on macOS, Vulkan on Linux)
- `--validate` / `--validate-sync` to enable validation layers
- `--frames N` to exit after `N` frames
