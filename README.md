# PolyWater 

![Default Scene](docs/images/new_world.jpg)

A modular rendering framework designed to support **multiple platforms** and **multiple graphics backends** (e.g., Vulkan, Direct3D12, Metal, WebGPU).
It can be used for both **rasterization** and **ray tracing**, with a focus on modularity, extensibility, and maintainability.

Parts of this framework were written with help from AI.

---

## Features

### Generic Features

**Scene & Asset Pipeline**
- glTF and OBJ model loading with support for meshes, materials, textures and instances
- Object and light picker with a move/rotate/scale gizmo in the viewport and a window with all options of the selected object (click to select, Esc to deselect, 1/2/3 to switch tool, Ctrl+L to show or hide light gizmos, Ctrl+Q to quit the app)
- Add and delete instances, lights, meshes and textures, and edit materials, from the Scene window (Delete removes the selected instance or light)
- Undo and redo of scene edits (Ctrl+Z to undo, Ctrl+Shift+Z or Ctrl+Y to redo)
- Scene info tab with triangle, vertex and meshlet counts, bounds and memory use
- Save the edited scene to JSON (Ctrl+S)
- Scene manager with support for instancing and scene graph traversal

**Shading & Materials**
- Slang-based shader library shared between C++ and GPU (cross-platform shaders)
- PBR metallic-roughness material model with anisotropic GGX-Smith microfacet BRDF
- Checkerboard pattern on Diffuse and glTF PBR materials, with a second color and a square count (needs UVs)
- Material types: Diffuse (Lambertian), Mirror, Dielectric (with refraction/transmission), Emissive, Volumetric (participating media with Henyey-Greenstein phase function), and Normals (debug visualisation)

**Lighting**
- Analytical light types: Point, Spot, and Directional
- Area lights with triangle-mesh emitters and CDF-based importance sampling
- Environment map (HDR) with 2D CDF importance sampling
- Procedural sky with configurable sun direction, color, and intensity
- Baked indirect lightmaps for diffuse and glTF PBR receivers, with optional MIS and chart-aware denoising

**Post-Processing**
- HDR tonemapping compute pipeline
- Auto-exposure via luminance histogram with temporal smoothing (mean/median modes, center-weighted metering)
- Intel Open Image Denoise (OIDN v2+) AI denoiser, either as Vulkan compute shaders with [vk_oidn](https://github.com/nvpro-samples/vk_oidn) or with Intel's library, which shares memory and semaphores with Vulkan (no CPU fallback)

**Application Framework**
- ImGui-based UI with dockable windows, property editors, and widget system
- Camera manipulator (orbit/fly)
- CLI parameter parsing and registry
- GPU monitor (NVML-backed hardware metrics)
- Integrated profiler with scoped CPU timers and GPU timer queries
- Frame pacer

---

### Vulkan Features

**Render Pipelines** (switchable at runtime)
- **Raster** — forward rasterisation pass with glTF PBR shading and bindless textures, sky compute pass, HDR tonemapping
- **Meshlet** — task + mesh shader pipeline with per-meshlet culling, hierarchical-Z (Hi-Z) occlusion buffer built via mip-reduction compute pass, sky pass, HDR tonemapping
- **PathTracing** — full path-tracing pipeline (see below), HDR tonemapping, optional OIDN denoise pass. 


**Global illumination**
- Bake lightmaps for diffuse GI for raster pipelines

**Path Tracing**
- Hardware-accelerated ray tracing via `VK_KHR_ray_tracing_pipeline`
- Multi-bounce path tracing with configurable maximum bounce depth
- Russian Roulette path termination
- Per-pixel multi-sample anti-aliasing with stratified jitter
- Temporal accumulation across frames
- Optional maximum accumulated frames (0 is unlimited); raising the limit resumes accumulation, while scene changes reset it
- Per-material closest-hit shaders (PBR/glTF, Diffuse, Mirror, Dielectric, Volumetric, Emissive)
- Shadow visibility rays
- Power-CDF direct-light sampling with optional MIS between BSDF and area/environment/sky samples
- First-hit albedo and world-space normal G-buffers for denoiser input

**Acceleration Structures**
- Automatic TLAS/BLAS build and incremental rebuild on scene changes
- Per-material shader-binding-table (SBT) layout managed by the shader manager

**Rendering Infrastructure**
- Bindless descriptor model (global texture/buffer arrays)
- Modular render-graph with declarative pass dependencies and resource barriers, which leaves out the passes that the settings do not need
- Swapchain management with multi-frame-in-flight synchronisation
- Slang → SPIR-V compilation pipeline with runtime shader reload
- G-buffer management (Linear, Denoised, Albedo, Normal, Shadow Buffer, Sky Light outputs)
- Shadow denoiser for Raster and Meshlet that blurs only the lamp shadows and sky light ([how it works](docs/shadow_denoiser.md))
- GPU profiling via `nvvk::ProfilerGpuTimer` (optional, compiled with `PROFILE_APP`)

---


## Project Structure

### Source (`src/`)
```
src/
├─ app/                     # Application layer
│  ├─ cli/                  # CLI parameter parsing and registry
│  ├─ elements/             # Application logic (Camera, Logger, Profiler, GPUMonitor)
│  └─ widgets/              # GUI widgets (ImGui wrappers, Property Editors, Windows)
│
├─ backend/                 # Low-level Render Hardware Interface (RHI)
│  ├─ interfaces/           # Abstract RHI interfaces (IRenderContext, IRenderBackend)
│  ├─ metal/                # Metal implementation (macOS, work in progress)
│  └─ vulkan/               # Concrete Vulkan implementation
│     ├─ compiler/          # Slang/SPIR-V compilation logic
│     ├─ core/              # Context, Swapchain, and Frame Sync managers
│     ├─ gui/               # ImGui Vulkan backend integration
│     └─ nvvk/              # Nvidia Vulkan wrappers (Allocators, Barriers, RayTracing)
│
├─ core/                    # Engine utilities (No graphics deps)
│  ├─ shape/                # Geometric primitives
│  └─ [utils]               # Math, Logging, File I/O, Profiling, Timers
│
├─ renderer/                # High-level Rendering Logic
│  ├─ interfaces/           # Render interfaces (render graph, passes, tone mapper)
│  └─ vulkan/               # Vulkan-specific renderer implementation
│     ├─ passes/            # Render Passes (Raster, Meshlet, RayTrace, Sky, ToneMap, UI)
│     └─ vulkan_renderer.cpp # Main rendering loop orchestration
│
├─ scene/                   # Scene Management
│  ├─ lightmap/             # Lightmap UVs, surfaces and cache
│  ├─ lights/               # Light data processing
│  ├─ models/               # glTF and OBJ loaders, mesh optimizer
│  ├─ resources/            # Scene resource types and managers
│  └─ scene_*.cpp           # Scene loading, saving, editing and picking
│
└─ shaders/                 # Slang Shader Library
   ├─ entrypoints/          # Shader Stages
   │  ├─ compute/           # Sky, Tonemapping
   │  ├─ raster/            # GLTF Rasterization
   │  └─ raytrace/          # Raygen, Miss, Hit groups (PBR, Mirror, Shadow)
   ├─ include/              # Shared Shader Code
   │  ├─ bsdf/              # BRDF/BSDF functions (Dielectric, Diffuse, GGX)
   │  ├─ core/              # Math, Random, Sampling utilities
   │  └─ light/             # Lighting and Sky functions
   └─ shared/               # C++/Slang shared structs and bindings
```

---

## Getting Started

The Vulkan app is developed and tested on Linux (x86_64). Windows is untested, and the macOS (Metal) app is still in progress.

### Requirements

**GPU:** a Vulkan 1.4 driver with support for ray tracing pipelines, ray queries, mesh shaders and shader objects. These extensions are required at startup, also in Raster mode.

**Tools:** Clang with C++20 support, CMake 3.25 or newer, Ninja, Make, Git and ccache. The CMake presets use Clang, Ninja and ccache, so all three must be installed.

Ubuntu / Debian:

```sh
sudo apt install clang cmake ninja-build make git ccache curl xz-utils nlohmann-json3-dev \
  libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev libxxf86vm-dev \
  libxcb1-dev libxcb-keysyms1-dev libtbb-dev libgl-dev libvulkan1
```

Arch:

```sh
sudo pacman -S --needed clang cmake ninja make git ccache curl xz nlohmann-json \
  libx11 libxrandr libxinerama libxcursor libxi libxcb vulkan-icd-loader
```

Optional:
- `zenity` or `kdialog` for the open and save file dialogs
- The CUDA toolkit for the GPU monitor on NVIDIA cards, see [step 3](#3-install-cuda-optional)

The Vulkan SDK does not include a GPU driver. Install the driver for your card separately.

### 1. Clone

```sh
git clone --recursive git@github.com:HnimNart/PolyWater.git
cd PolyWater
```

If you cloned without `--recursive`:

```sh
git submodule update --init --recursive
```

The `ext/bvh` submodule and GoogleTest are fetched from GitHub over SSH, so you need an [SSH key on your GitHub account](https://docs.github.com/en/authentication/connecting-to-github-with-ssh).

### 2. Install the Vulkan SDK

CMake looks for the [Vulkan SDK](https://vulkan.lunarg.com/sdk/home) in `ext/vulkansdk/x86_64`. Unpack it there without the version folder that the archive contains:

```sh
VERSION=1.4.341.0   # or a newer 1.4 release
mkdir -p ext/vulkansdk
curl -L "https://sdk.lunarg.com/sdk/download/$VERSION/linux/vulkansdk-linux-x86_64-$VERSION.tar.xz" \
  | tar -xJ --strip-components=1 -C ext/vulkansdk
```

Check that the files ended up in the right place:

```sh
ls ext/vulkansdk/x86_64/include/vulkan/vulkan.h
```

You don't need to source the SDK's `setup-env.sh` or set `VULKAN_SDK`. To see which versions are available, look at the [SDK download page](https://vulkan.lunarg.com/sdk/home#linux). To switch version, delete `ext/vulkansdk` and `build/`, then repeat this step and configure again.

### 3. Install CUDA (optional)

CUDA is only used for the NVML Monitor window, which shows GPU load, memory, clocks and power on NVIDIA cards in `dev` and `debug` builds. Everything else builds and runs without it.

Ubuntu (from the `multiverse` repository):

```sh
sudo apt install nvidia-cuda-toolkit
```

Arch:

```sh
sudo pacman -S cuda
```

For a newer version on Ubuntu, or for another distribution, follow NVIDIA's [CUDA installation guide for Linux](https://docs.nvidia.com/cuda/cuda-installation-guide-linux/).

CMake finds CUDA if `nvcc` is on your `PATH` (on Arch, log in again after installing) or if it is installed in `/usr/local/cuda`. For any other location, set `CUDAToolkit_ROOT` when you configure:

```sh
CUDAToolkit_ROOT=/path/to/cuda make configure preset=dev
```

`make configure` prints `NVML Support: ENABLED` when it has found CUDA. If you install CUDA after the first build, run `make configure` again.

### 4. Configure, build and run

```sh
make configure
make build
make run_new_world
```

The first configure needs internet access. It downloads Slang, Open Image Denoise, zstd, zlib-ng, xatlas and GoogleTest.

---

## Building

The `Makefile` is a thin wrapper around CMake and the presets in `CMakePresets.json`. Pass `preset=<name>` to any of the commands below to choose a build type:

| Preset | Build type | Notes |
|---|---|---|
| `release` | Release (`-O3`) | Default |
| `dev` | RelWithDebInfo (`-O2 -g`) | Optimised with debug symbols and the built-in profiler |
| `debug` | Debug (`-g -O0`) | Full debug info, warnings and the built-in profiler |

| Command | What it does |
|---|---|
| `make configure` | Generates the build files in `build/`. Run it once before the first build, and again when you switch preset. |
| `make build` | Compiles everything |
| `make rebuild` | Cleans and compiles again |
| `make run_<target>` | Builds, then runs `build/bin/<BuildType>/<target>` |
| `make test` | Builds and runs the unit tests |
| `make clear_cache` | Deletes the model cache |
| `make clean` | Deletes `build/` and the model cache, and **clears your whole ccache**, including entries from other projects |
| `make help` | Lists the main targets |

For example, to build and run with debug symbols and the profiler:

```sh
make configure preset=dev
make run_new_world preset=dev
```

All presets share the `build/` directory, and each build type has its own folder under `build/bin/`.

### Version

The version is set in one place, `project(... VERSION x.y.z)` in the top-level `CMakeLists.txt`. It shows in the window title, in `--version`, in the `.exe` properties on Windows and in the embedded `Info.plist` on macOS. C++ code can read it from `core/version.hpp`.

`CHANGELOG.md` is generated from the commit messages: `feat:` goes under Added, `impr:` and `perf:` under Improved, `fix:` under Fixed, and a `!` before the colon (`feat!:`) marks a breaking change. `refactor:`, `chore:`, `tool:`, `docs:`, `test:`, `build:`, `ci:` and `style:` commits are left out, and commits without a known type go under Other.

| Command | What it does |
|---|---|
| `make release` | Updates the changelog, commits it and tags the current version. Use it when that version has no tag yet. |
| `make release bump=patch` | Raises the version first (`patch`, `minor`, `major` or an exact `x.y.z`) |
| `make changelog` | Only rewrites `CHANGELOG.md` |

Nothing is pushed. Without `make`, for example on Windows, run `python scripts/release.py release patch`.

## Running

Pass arguments to the app with `args`:

```sh
make run_new_world args="--scene sponza.json --mode Raster"
```

| Option | Description |
|---|---|
| `--scene <file>` | Scene to load, as an absolute path or relative to `assets/scenes/` (default: `default_scene.json`) |
| `--mode <mode>` | `PathTracing` (default), `Raster` or `Meshlet` |
| `--headless` | Render without a window and save the image |
| `--frames <n>` | Number of frames to render in headless mode (default: 100) |
| `--version` | Print the renderer version |
| `--help` | List all options |

Headless mode writes the result to `new_world.jpg` next to the executable and replaces the previous one:

```sh
make run_new_world args="--headless --frames 300 --scene cornell_box.json"
```

You can also open scenes with Ctrl+O, or drop files on the window: scenes (`.json`), models (`.gltf`, `.glb`, `.obj`) and environment maps (`.hdr`).

A scene file can import the materials, textures and instances of a glTF model with `importGltf`. It then only has to list what you add or change:

```json
{
  "assets": {
    "meshes": { "helmet": { "path": "models/helmet.glb", "importGltf": true } }
  },
  "materials": [{ "id": "visor", "roughness": 0.1 }],
  "instances": [{ "name": "helmet_body", "transform": { "translate": [0, 1, 0] } }]
}
```

The names are those in the glTF file, and the Scene window lists them. Two models with equal names are told apart by a number, such as `visor_1`. Saving the scene writes out everything, without `importGltf`.

### Caches

Generated files are stored in `.cache/` and are safe to delete:

- `.cache/shaders`: shaders compiled at runtime. Changing a shader or one of its Slang dependencies recompiles only the affected shaders. Press F5 in the app to reload shaders.
- `.cache/models`: processed models
- `.cache/lightmaps`: baked lightmaps. If you delete these, you have to bake them again.

## Testing

```sh
make test
```

This is a separate debug build in `build/tests`. It does not need the Vulkan SDK, and you don't have to run `make configure` first. The full test suite, which also covers the scene and Vulkan code, is built by `make build`:

```sh
./build/bin/Release/unit_tests
```

---

## TODOS
- [ ] Profiling Integration: Evaluate NVIDIA Nsight Graphics vs. Nsight Systems.
- [ ] Concurrent Rendering: Explore multi-queue submission or async compute.
- [ ] Add Mac OS support
- [ ] Add probe light/light cuts rendering
- [ ] Add support for 16-bit indices
- [ ] Check if this works on windows
- [ ] Add collision detector
- [ ] Add Surface Cache GI like GI
- [ ] Add reflection propes
- [ ] Add wavefront path-tracing
- [ ] Add octahedral normal mapping
- [ ] update to oidn 3.0 denoiser
- [ ] Add transparent materials, starting with thin glass ([plan](docs/transparent_materials.md))
