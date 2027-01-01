# Split lighting, shadow denoiser and render graph features

This document explains how the shadow denoiser works, why it keeps parts of the
lighting in separate images, how another pipeline can use it, and how the render
graph turns passes on or off. Raster and Meshlet use the denoiser
today.

## What gets blurred

The lamp shadows and the environment light are the only noisy parts of the
raster lighting, because they are traced with a few rays per pixel. The denoiser
blurs only those and leaves everything else sharp. That needs the lighting in
separate images:

| Output | Format | Contents |
|---|---|---|
| `Linear` | RGBA32F | Lighting without noise: sun, lightmap, emission, flat ambient |
| `Unshadowed` | RGBA16F | Lamp and area light as if nothing cast a shadow |
| `ShadowRatio` | RGBA16F | Shadowed light divided by unshadowed light, per color channel |
| `SkyLight` | RGBA16F | Environment light divided by the albedo. Alpha is 0 where a surface receives none |
| `ShadowRatioScratch`, `SkyLightScratch` | RGBA16F | Targets of the horizontal blur |

The denoiser puts them back together in `Denoised`:

```
final = Linear + Unshadowed * blur(ShadowRatio) + blur(SkyLight) * max(albedo, 0.05)
```

Dividing before the blur and multiplying after it keeps textures, highlights and
the falloff of the lamps sharp, since those are in the factors that are not
blurred. This is known as a ratio estimator. The packing and its reverse are next
to each other in `split_lighting.h.slang`.

The sun is in `Linear`. It has hard shadows, so it has no noise to remove. That
is also why sun shadows do not show up in the Shadow Buffer output.

## The filter

`shadow_denoise.slang` is a separable cross-bilateral blur. Each pass blurs
horizontally into the scratch images and then vertically back. A sample counts
less when its normal or depth differs from the center pixel, so the blur stops at
edges. Every extra pass doubles the distance between samples.

| Setting | Default | Effect |
|---|---|---|
| Spatial Sigma | 2.5 | Blur width in pixels. Try this first |
| Denoise Passes | 1 | More passes blur wider, and cost more |

How strictly normals and depth have to match is fixed in `shadow_denoise.slang`
(`NORMAL_POWER` and `DEPTH_SCALE`). The blur needs both checks, but other values
hardly change the image.

A cross-bilateral filter is not exactly separable, so the result is an
approximation. The rays use interleaved gradient noise
([Jimenez 2014](https://advances.realtimerendering.com/s2014/)), which gives neighboring
pixels well-spread samples. A small blur then removes more of the noise.

Neighboring pixels blur over mostly the same surfaces. In the first pass, each
work group therefore reads normals and depths once into shared memory
(`loadTile`). Later passes read pixels that lie too far apart for that.

## Using it in another pipeline

The denoiser only looks at images. It does not matter whether a fragment, compute
or ray generation shader filled them in. For a hybrid path tracer, for example:

1. **Shade.** Call `evaluateDirectLighting()`, or fill in a `SplitLighting`
   yourself. Put the noisy light from lamps in `lamps`, both with and without
   shadows, and noisy light from all around in `environment`. Anything else goes
   in `sharp`.
2. **Store.** Write the result of `packSplitLighting()` to `Linear`,
   `Unshadowed`, `ShadowRatio` and `SkyLight` when `features.splitLighting` is
   set, and `combined()` to `Linear` when it is not. Declare those images in the
   pass's `setup()`.
3. **Guides.** Also fill `Normal`, `Albedo` and the depth buffer. A normal of zero
   marks the background, which is not blurred.
4. **Register.** Add `VulkanShadowDenoisePass` after the shading pass, and set
   `splitsLighting` and `writesDepth` in the `PipelineTraits`.

The denoiser settings and the outputs in the viewport then follow from the traits. The other settings do not combine yet: the UI shows either the
path tracing settings or the raster settings, which include the number of shadow
and environment rays.

`evaluateDirectLighting()` traces ray queries, and expects the including shader to
declare `topLevelAS`. Set `usesShadowGeometry` if that is the merged shadow
geometry that Raster and Meshlet use.

`Linear` cannot be accumulated over frames while the lighting is split, because
only the current frame is split. A pipeline that accumulates has to do so per
image, or after the denoiser.

### Pipeline traits

`PipelineTraits` says what a pipeline can do. It is registered with the pipeline
in `VulkanPipelineManager`, and the renderer and the UI read it instead of
comparing names.

| Trait | Meaning |
|---|---|
| `accumulates` | Averages frames in `AccumLinear`, and has the path tracing settings |
| `splitsLighting` | Has the shadow denoiser |
| `denoisesImage` | Has the OIDN denoiser |
| `writesDepth` | Fills the depth buffer |
| `usesShadowGeometry` | Needs the merged shadow geometry |

`splitsLighting` and `denoisesImage` both write `Denoised`. A pipeline that has
both needs to decide which one comes last.

## Render graph features

The settings decide which passes a frame needs:

1. `makeGraphFeatures()` turns the pipeline traits, the settings and the output
   shown in the viewport into a `GraphFeatures` value.
2. `VulkanRenderer::render()` compares it with the previous one. If it changed,
   it compiles the graph again. That only works out barriers. Shaders, pipelines,
   images and the settings of the passes are kept.
3. `RenderGraph::compile()` skips passes whose `isEnabled()` returns false.

The images are always allocated, also when no pass uses them. At 3840x2160 the
five images of the split take 316 MiB, and at 1920x1080 a quarter of that.

| Feature | Turned on by | Controls |
|---|---|---|
| `depthPrepass` | Depth Prepass | The depth prepass of Raster |
| `splitLighting` | Shadow Denoiser, or showing Shadow Buffer or Sky Light | The denoise pass, and the lighting shader with six targets instead of three |
| `lightmapPreview` | The lightmap texel grid | The lightmap preview pass |
| `toneMapInput` | Follows from the denoisers | The image that the tone mapper reads: `Denoised` with a denoiser, otherwise `Linear` |
| `shownOutput` | The output selected in the viewport | The image that the UI pass reads |

The Meshlet depth prepass always runs, because it also clears the depth that the
Hi-Z pyramid is built from.

### Adding an optional pass

1. Add a field to `GraphFeatures` and set it in `makeGraphFeatures()`.
2. Override `isEnabled()` in the pass.
3. Declare every image that the pass touches in `setup()`, so that the graph can
   place the barriers.
4. For a new image, add a `RenderOutput` before `DepthBuffer`, its format in
   `VulkanRenderer::initGBuffers()`, and a case in
   `VulkanRenderContext::getResourceImage()`.

## Known limits

- **Environment maps with a sun are slightly too dark.** A few rays rarely find a
  small sun, and the blur would spread each hit into a bright square. A sample is
  therefore limited to 16 times the average of the map
  (`MAX_ENVIRONMENT_SAMPLE` in `environment_light.h.slang`), with the denoiser on
  or off. Path tracing is not limited.
- **All lamps share one ratio.** Where shadows of different lamps overlap, they
  are blurred together.
- **Shadow rays are traced in the fragment shader.** That is why the lighting
  shader has a second entry point, `fragmentMainSplit`, with six render targets.
  A deferred design would trace shadows in a pass of its own. That is a much
  larger change, and mainly worth it for temporal denoising or many more lights.
- **The blur steps are one graph pass.** The graph does not see them, so
  `VulkanShadowDenoisePass` places the barriers between them itself.
- **The OIDN denoiser is not a feature yet.** Turning it on or off still rebuilds
  the graph and reloads the shaders.

## Where to look

| File | Contents |
|---|---|
| `src/shaders/include/light/split_lighting.h.slang` | The split, its packing and its reverse |
| `src/shaders/include/light/direct_lighting.h.slang` | Direct lighting from all lights, split |
| `src/shaders/entrypoints/raster/scene_fragment.slang` | Materials of Raster and Meshlet |
| `src/shaders/entrypoints/compute/shadow_denoise.slang` | Blur and recombination |
| `src/shaders/include/core/bilateral.h.slang` | Weights of the blur |
| `src/shaders/shared/shadow_denoise.h` | Bindings and push constants, shared with C++ |
| `src/renderer/vulkan/passes/vulkan_shadow_denoise_pass.cpp` | Denoise pass |
| `src/renderer/vulkan/passes/raster_targets.cpp` | Render targets of the lighting passes |
| `src/backend/interfaces/shadow_denoise_settings.hpp` | Settings of the denoiser |
| `src/renderer/pipeline_traits.hpp` | What a pipeline can do |
| `src/renderer/graph_features.cpp` | From traits and settings to features |
| `src/renderer/interfaces/render_graph_interface.cpp` | Compiling and executing the graph |
