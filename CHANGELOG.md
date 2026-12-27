# Changelog

Generated from the commit messages by `scripts/release.py`. Edits made by hand are overwritten.

## v0.0.1 (2026-12-27)

### Added

- Add depth prepass to meshlet too (b27a0c6)
- Add a scene info tab (5cb97ef)
- Add, delete and edit scene objects in the editor (d242681)
- Add undo/redo functionality (b46c0a7)
- Add viewport picking and transform gizmos (5c1a22d)
- Add depth-pre pass to raster pipeline (7d29f42)
- Add alias sampling for sampling discrete PDFs (2137809)
- Support MIS in lightmap bake (77c8bf1)
- Add direct-light MIS and refactor light samples (b188479)
- Add path tracing frame limit (97a3e88)
- Add a scene saver (fc23bd8)
- Add indirect lightmap baking (Largly vibe coded) (1b943ed)
- Add environment lighting to raster mode (c7c4121)

### Improved

- Add a shadow BVH for faster tracing in raster (202a432)
- Speed up scene loading (0c46c75)
- Upload scene edits without waiting for the GPU (cce3f2c)
- Reduce input lag (1482e94)
- Add debug labels to context (7907d8b)
- Cancel out terms in arealight pdf (c0c97c7)
- Use a better data layout for TriangleLight (8b80f45)
- Use alias table for sampling emissive triangles (e6cb149)
- Add custom seed (d3248e2)
- Remove barycentric coords from hitstate (c93a756)
- Remove one redundant fetch to accum buffer (724cdcd)
- Add mask to fetching hit geometry (8ce20e2)
- Add area and normal data to area light structs (3818628)

### Fixed

- Fix crash in headless mode (878b4c8)
- Put each log message on its own line (c83d203)
- Dont clamp values in frag shader (27ada01)
- Only enumerate over viewable outputs (f4001bd)
- Only show the visible outputs (ae718da)
- Better formatting of error message (e4f03a8)
- Recover UV preview from tabless docks (a97a33c)
- This is not used (b344d3e)
- Only update accel if geometry changes (2f79b13)
- Correct path-traced direct lighting (bb9e46d)
- Support configurable headless rendering (635d811)

### Other

- Ignore graphify and agent tooling files (6a858c7)
- Presets: frame pointers and DWARF4 for RelWithDebInfo (9763518)
- Imgui glfw: cache window size and monitor list (9c932f1)
- Poll NVML on a background thread (6636a68)
- Fix outdated cmake call (eddd34a)
- Better error handling on graph build (b91200a)
- Add shader cache (6cbccd5)
- Add sponza scene (3351aad)
- Disable shadows from arealight if samples are set to zero (ae36ebc)
- Evaluate sunsky seperately from punctual lights (e2cfcd9)
- Clean up adding passes to rendergraph (3af5868)
- Add ray traced shadows + denoiser to raster pipelines (dbe6c61)
- Fix arealight sampling (6fb077d)
- Add support for many lights (cb388c4)
- Add CLI option to set render mode (50dcbec)
- Fix picker init order (4c72b76)
- Add direct lighting for diffuse surface (35b5357)
- Add default scene render (c16f08d)
- Initial commit (ce64068)
