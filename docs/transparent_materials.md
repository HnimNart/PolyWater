# Transparent materials

This is a plan. Nothing in it is built yet, and the sizes at the end are
estimates. It starts with thin glass, such as windows, and leaves solid glass in
Raster and Meshlet for later. Frosted glass, caustics and blending that does not
depend on the draw order are out of scope.

## What happens today

| | PathTracing | Raster and Meshlet |
|---|---|---|
| `Dielectrics` | Reflects or refracts, for solid objects | Drawn as an opaque PBR surface |
| `Volumetric` | The same, with absorption and scattering inside | Drawn as an opaque PBR surface |
| Shadow rays | Blocked by both | Blocked by both |

The window glass in Sponza is the material `glass`, on 7 objects. The glTF
import gives every object the type `Gltf`, so they are opaque with a black base
color. The file has 25% opacity and 84% transmission, which the import ignores.

Those 7 objects hold 38 panes, and every pane is a single open sheet.
`Dielectrics` does not work for them: it bends the ray on the way in, and there
is no second surface to bend it back.

## Data

Add `MaterialType::eThinGlass` after `eEmissive`, and `"ThinGlass"` in
`parseHitGroup()` and `hitGroupName()`. Saving, undo and the lightmap
fingerprints then follow, because they already handle the type of an instance.
The Shader Type list in the editor shows it once its shader is registered in
step 1. `Material` needs no new field: the base color is the tint and `ior` sets
the reflection.

Objects then fall into three groups: opaque, cutout and glass. Replace
`Scene::isCutout()` by one function that returns the group, with glass before
cutout. These places have to use it:

- `drawRasterScene()`, for the depth prepass and the Raster pass
- `acceptMeshlet()` in `meshlet_task.slang`, which should reject glass
- `buildTLAS()`, which gives glass its own `RAY_MASK_GLASS`
- `buildShadowGeometry()`, which should skip glass

Shadow rays already test only `RAY_MASK_OPAQUE`, so they then pass through
glass.

## Step 1: thin glass in PathTracing

Add a closest-hit shader `thinglass.slang` and register it in
`VulkanRenderer::registerShaders()`. Both sides of a pane are visible, so turn
the normal toward the viewer. The ray then does one of two things, chosen at
random:

- **Reflect**, with probability `R = 2F / (1 + F)`. `F` is the Fresnel term of
  one surface, and the formula adds up the bounces between the two sides of the
  pane. Set `previousBsdfPdf` to 0 and `emit` to true, like `mirror.slang`.
- **Pass straight through**, multiplied by the tint. Leave `previousBsdfPdf` and
  `emit` as they are. Shadow rays also pass through glass, so the sky and the
  lamps would otherwise be counted twice.

`AreaLightSampler::pdf()` uses the distance from the ray origin, and that origin
moves to the pane when a ray passes through. Add the distance travelled so far
to `HitPayload`, and reset it at every real bounce. Passing through uses up one
of the Max Bounces.

Then add the 7 objects to `sponza.json` by name, with only `hitGroup`, and the
material `glass` with a light `baseColor`, as black lets no light through. The
import could set the type itself later, but the color needs its entry anyway.

## Step 2: a glass pass for Raster and Meshlet

```
sky -> depth prepass -> [Hi-Z] -> opaque and cutout -> shadow denoiser
    -> GLASS -> TAA -> lightmap preview -> tone map
```

Add one `VulkanGlassPass` and use it in both pipelines. It draws with the vertex
shader of Raster, also in Meshlet. Sponza has only 132 glass triangles, and
sorting objects on the CPU is easier than sorting meshlets.

- **Target:** `features.litImage`, which is `Denoised` with the shadow denoiser
  and `Linear` without it. `VulkanLightmapPreviewPass` is an example of drawing
  over a finished image. Both are RGBA32F, and not every GPU can blend that, so
  check the format support.
- **Depth:** test, but do not write. Glass is not in the prepass or in Hi-Z.
- **Order:** sort the visible glass objects from back to front.
- **Blending:** `color = reflection + behind * (1 - R) * tint`. With the
  transmission in alpha, the blend factors are `ONE` and `SRC_ALPHA`. That gives
  a gray tint. A colored one needs `dualSrcBlend`, or a second draw.
- **No glass in the scene:** return early.

Build the reflection in two parts:

1. **Sky only.** Evaluate the sky or environment map in the mirror direction.
   Trace one shadow ray first, and use black if it hits something. Otherwise
   windows would reflect the sky indoors.
2. **One reflection ray per pixel.** This needs three things that are missing:
   - A binding for `tlas()`. The pass has only `shadowTlas()` now, and its
     merged geometry does not know which object was hit.
   - A version of `getHitGeometry()` for ray queries. The current one reads
     values that only exist in ray tracing shaders.
   - Shading at the hit. `shadeFragment()` picks mip levels from screen
     derivatives, so its material code has to be split off to work with a given
     mip level. `evaluateDirectLighting()` can be used as it is.

## Step 3: solid glass

In PathTracing, `Dielectrics` only needs absorption: multiply by
`exp(-sigma_t * distance)` when the ray leaves the object. `sigma_t` is already
loaded, saved and editable as Extinction.

In the glass pass, follow the refracted ray through the object with ray queries,
up to a fixed number of hits, and shade what it reaches. This builds on the
second part of step 2. Solid glass keeps its dark shadow, because light through
it would be a caustic.

## Known limits

- **Sorting is per object.** One Sponza object holds up to 12 panes, which can
  blend in the wrong order among themselves. The tint does not depend on the
  order, only the reflection does, so the error should be small.
- **TAA follows the depth behind the glass.** Reflections move differently, so
  they can smear a little when the camera moves.
- **Shadow rays ignore the tint.** Light from lamps and the sun arrives slightly
  too bright behind tinted glass.
- **OIDN gets the color and normal of the glass**, not of what is behind it, so
  it may blur details seen through windows.
- **Sponza needs new lightmap UVs and a new bake**, because the type of an
  object is part of both fingerprints. Glass itself gets no lightmap.
- **Clicking selects the glass**, not what is behind it. That stays.

## Order of work

| Step | Size | How to check it |
|---|---|---|
| Data and step 1 | 150 to 200 lines | A pane with a white tint and `ior` 1 must match the scene without it, apart from noise and the used up bounce, with MIS on and off. Save and load test |
| Step 2, sky only | 300 to 400 lines | Compare the glass with PathTracing. Scenes without glass must stay identical and cost the same |
| Step 2, reflection ray | 200 to 300 lines | The same, and GPU time with a window filling the screen |
| Step 3 | Not estimated | A glass ball, compared with PathTracing |

For comparison, alpha cutout took about 350 lines. Rays against `tlas()` were
slow in Sponza before the merged shadow geometry, so measure the reflection ray
before building on it.

## To decide

1. **New type or a flag on `Dielectrics`?** I recommend the new type. It needs
   no change to `Material`, and every place that handles types already works.
2. **Stop after the sky reflection?** I recommend looking at the result first.
   At a right angle a pane reflects only about 8%, so it may be enough for
   Sponza.
3. **Gray or colored tint in Raster and Meshlet?** I recommend gray first.
   Sponza has no colored glass.
