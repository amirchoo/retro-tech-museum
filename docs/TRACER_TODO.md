# Tracer TODO: catching the path tracer up with the gallery

> **For:** 하직 (path tracer owner), or whoever picks up `src/tracer/` and `shaders/tracer.frag`.
> **How to use:** read this top to bottom, or paste it into your AI assistant from the repo root and say "start with task 1".
> Last updated: 2026-12-02.

The raster side of the gallery moved fast this week: textured wood room, Art Deco pedestals, real exhibit models, a captured env map, **7 hanging lamps and a flashlight**. The tracer still renders the old setup with **one ceiling spotlight and flat colours**, so split view (`--mode split`) no longer compares like for like.

Your job is to make the tracer light and colour the scene the way raster does. The table says who owns what. Read it before you edit a file.

## Who does what

| Task | Owner | Files | Blocking? |
|---|---|---|---|
| 0. SAH BVH (tracer is unusable on real models without it) | **아미르** | `src/scene/gpu_scene.*`, `buildBlas` | Blocks testing on the real gallery |
| 1. Multi-light: lamps + flashlight in the tracer | **you** | `shaders/tracer.frag`, `src/tracer/path_tracer.*`, render call in `src/main.cpp` | No |
| 2. Base-colour textures in the tracer | **you** (+ small change by 아미르) | `src/tracer/path_tracer.*`, `src/main.cpp`, `gpu_scene.cpp` (아미르) | No |
| 3. Fix the black light disk | **you** | `shaders/tracer.frag` | No (but it gets 7× worse after task 1) |
| 4. Smoke test should fail on a black frame | anyone (shared) | `src/main.cpp` | No |

Don't edit `shaders/scene_access.glsl`, `src/scene/gpu_scene.*`, `src/scene/scene.h` or `src/scene/gallery.*` without telling 아미르. They're the shared contract (see `docs/HANDOFF.md`). The raster files (`src/raster/*`, `shaders/raster_*`) are 알리's and 아미르's. Read them for reference, don't change them.

## Current state (checked 2026-12-02 on 아미르's Intel Iris Mac)

- ✅ Build, CPU tests, GPU tests (`rtm_tracer_tests`) and `tools/check_shaders.py` all pass.
- ✅ `--test-scene` traces fine (glass, metal, emissive).
- ❌ **Trace mode on the real gallery renders a black frame.** The models bring the scene to about 92k triangles. The BVH is still one leaf per mesh (brute force), so every ray tests every triangle and macOS kills the GPU job ("GPU hang occurred"). That's task 0, owned by 아미르. Until it lands, test on `--test-scene`, or temporarily move `assets/models/` aside so the gallery falls back to placeholder boxes. **Don't commit that.**
- ❌ The smoke test still prints `OK` on that black frame (task 4).

## Task 1: multi-light (lamps + flashlight)

### What raster does now (match this)

- **Lamps:** `rtm::galleryLamps(intensity)` in `src/scene/gallery.h` returns one `SpotLight` per exhibit, 7 in total. Each sits 1 cm under a bulb hidden inside a rusty shade, 0.80 m below the ceiling, and points at the middle of its exhibit. Warm colour `(1.0, 0.86, 0.66)`, intensity 25 (UI slider "Lamp intensity"), cone 20°/42°, `radius = 0.04`.
- **Flashlight:** built every frame by the `flashlight` lambda in `src/main.cpp`. It sits 0.15 m right of and 0.15 m below the eye, aims along `camera.forward()`, cone 10°/20°, intensity 6. Toggled with **L**.
- **Falloff:** `spotIrradiance()` in `shaders/raster_lights.glsl` uses inverse-square distance, a `smoothstep(cosOuter, cosInner, cosAngle)` cone, and a `cosAngle` factor. That's the same model as the tracer's current `lightCone` and point-light path, so keep the maths and just loop over lights.
- **Raster API to mirror:** `RasterRenderer::render(scene, meshes, view, proj, camPos, lights, flashlight*, exposure)`. The lamps are static. The flashlight is an optional extra light.
- **Test scene:** `--test-scene` uses the single `light` (the "Spotlight" UI section), so keep that path working.

### What to change

1. **Uniforms.** Replace the single `uLightPos/uLightDir/uLightColor/uCosInner/uCosOuter/uLightRadius` with arrays plus `uLightCount`. Up to 16 lights, the same limit as `RTM_MAX_RASTER_LIGHTS`. `lighting.glsl` is still included by `debug_cast.frag`, so either give the tracer its own include or update both.
2. **Next-event estimation.** Per NEE sample, pick one light uniformly (`pdf = 1/N`) and divide its contribution by that pdf. Picking by power works too, but uniform is fine for 8 lights. Sample its disk exactly as `directLight()` does today.
3. **Hitting lights (MIS).** `intersectLight()` has to test all disks and take the nearest. The light pdf in the MIS weight then includes the `1/N` selection probability.
4. **C++ side.** Change `PathTracer::render(..., const SpotLight& light, ...)` to take `const std::vector<SpotLight>&` plus an optional flashlight, like raster. Make `lastLight_` a vector so accumulation resets when any light changes. The flashlight moves with the camera, and camera motion already resets accumulation.
5. **`main.cpp` render call** (around the `tracer.render(...)` line): pass `rasterLights()` and the flashlight the same way the raster call next to it does.

### Watch out for

- **Bulb meshes are emissive.** The lamp bulb material has `emission = (9, 6.5, 3.6)` so it glows in raster. In the tracer, an emissive mesh plus an analytic disk in the same place counts that lamp's light twice. Recommended fix: add mesh emission only on camera rays (`bounce == 0`) or after a specular bounce (`previousDelta`), and let the analytic disks do all the actual lighting.
- **Disks are small** (4 cm radius), so expect some noise near the lamps. Raising `radius` softens shadows but changes how the lamp looks from below.
- **Shadow rays** start on the surface and end on the disk 1 cm under the bulb. Check that they don't clip the bulb or shade mesh. If they do, nudge the disk down a few millimetres in `galleryLamps()` (tell 아미르, since that's `gallery.cpp`).

### Done when

- [ ] Split view: the lamp pools on pedestals and walls match in shape and brightness on both sides (`--test-scene` + placeholders until task 0 lands).
- [ ] L toggles the flashlight in trace mode too.
- [ ] `--test-scene` still looks as it did before.

## Task 2: base-colour textures in the tracer

The **shader side is already done.** `tracer.frag` declares `uBaseColorTextures` (a `sampler2DArray`) and multiplies it in when `uBaseColorLayerCount > 0`. `PathTracer::setBaseColorTextures(array, layers)` exists. **Nothing calls it yet**, so the tracer binds a 1×1 white array.

To stop the tracer looking flat in the meantime, `packScene()` in `src/scene/gpu_scene.cpp` (`tracerBaseColor` / `averageTextureColor`) currently bakes each texture's **average colour** into `baseColor`. That's a stopgap with a `TODO` on it.

### What to change

1. **Build the array** (`path_tracer.cpp`, or a small helper next to it):
   - Collect every texture used as `Material::baseColorTex` (indices into `scene.texturePaths`).
   - Load each with `stbi_load` and **flip it vertically**, as `src/raster/texture_cache.cpp` does, or the UVs come out upside down.
   - Resize everything to one size with `stb_image_resize2.h` (already in the stb checkout).
   - Upload with `glTexImage3D(GL_TEXTURE_2D_ARRAY, ..., GL_SRGB8_ALPHA8, ...)`. That's OpenGL 4.1 safe; **no `glTexStorage3D`**.
   - **Size:** about 20 base-colour maps. 512² is about 20 MB, 1024² about 80 MB of VRAM. Start at 512² on the Iris Mac.
2. **Remap indices (needs 아미르, it's `gpu_scene.cpp`).** `baseColorTex` indexes `scene.texturePaths`, which also holds normal and roughness maps. The array only holds base-colour maps, so `packScene()` must write the **layer index**, not the path index, into the material texel. Agree on one mapping function that you both call.
3. **Remove the average-colour stopgap** in `packScene()` at the same time (아미르). Otherwise textured surfaces get tinted twice.
4. **Clamp after texturing, not before.** `tracePath()` does `m.baseColor = clamp(m.baseColor, 0, 1)` *before* multiplying the texture. Some gallery materials use tints above 1: the walls use `(1.35, 2.8, 3.1)` to pull the red mahogany scan toward walnut brown. Clamped first, the walls turn red again. Multiply by the texture first, then clamp.
5. **Call it.** In `main.cpp`, call `tracer.setBaseColorTextures(...)` wherever the trace scene is (re)built: `rebuildTraceScene` and the test-scene toggle.

### Done when

- [ ] Parquet, wall panels, ceiling planks, pedestal veneer/velvet and the exhibits' own textures show up in trace mode.
- [ ] Split view: the colours match raster (same tints, nothing double-tinted, walls not red).

## Task 3: the black light disk

Seen from below in trace mode, the ceiling light's disk shows as a **solid black ellipse**, although it lights the room correctly. Probably not geometry. Things to check:
- `intersectLight()` returns a hit, then the contribution comes out as NaN/Inf or gets zeroed (`limitIndirect` throws away NaN/Inf).
- The `lightCone(-direction)` sign for camera rays.
- The `lightPdf` / `powerWeight` path when `previousDelta` is true on bounce 0.

Fix it before or during task 1. Afterwards there are 7 disks, and they're exactly where visitors look up.

## Task 4: smoke test misses black frames (shared, optional)

`--smoke-test` only checks for GL errors and that a PNG got written. Have it compute the mean luminance of the saved frame and fail below a small threshold (e.g. 0.01). Then CI catches what happened here. One block in `main.cpp`, near `saveScreenshot`.

## How to test

```bash
cmake --build --preset mac          # or windows
ctest --preset mac                  # CPU tests
python3 tools/check_shaders.py      # GLSL 4.10 validation, before every push
# GPU tests: configure with -DRTM_BUILD_GPU_TESTS=ON, then ctest -R tracer

./build/mac/museum --mode split --test-scene
./build/mac/museum --mode trace --scale 0.5 --spp 4 --bounces 6 --frames 60 --no-ui --smoke-test trace.png
```

Rules that keep the Mac build alive (from `README.md`): every shader starts with `#version 410 core`. No compute shaders, SSBOs, `imageLoad/Store`, `layout(binding = N)`, `glTexStorage*` or DSA.

## Already done on the raster side (no action, for context)

- The textured hallway uses real-size tiling UVs with tangents. Tints live in `gallery.cpp` next to each material.
- The raster env map is a 256² cubemap captured at the room centre, box-projected, with SH diffuse (`src/raster/raster_renderer.cpp`). The tracer gets reflections and bounce light for free, so there's nothing to port.
- Raster has **no shadows**. The tracer's shadows will look more correct than raster. That's expected, not a mismatch to fix.
