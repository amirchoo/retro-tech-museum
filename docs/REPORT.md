# Retro Tech Museum Project Report

## 1. Project Overview

Retro Tech Museum is an interactive first-person 3D museum built with C++17 and OpenGL 4.1 core profile. The application presents a hallway gallery containing retro technology exhibits such as a film camera, CRT television, typewriter, boombox, radio transceiver, telephone wall clock, and arcade cabinet. The project combines real-time raster rendering, progressive GPU path tracing, model loading, mesh simplification, interaction systems, and a playable in-world arcade minigame.

The main goal is to demonstrate core computer graphics techniques in a complete interactive scene rather than as isolated demos. The project supports switching between rasterized PBR rendering and path tracing, allowing users to compare real-time approximation with physically based ray-traced lighting.

## 2. Main Features

### 2.1 First-Person Museum Navigation

The user can walk through the gallery using WASD controls, sprint with Shift, look around with the mouse, and optionally enable fly mode. The camera starts at the entrance of the hallway and looks down the exhibit corridor.

Implementation:

- `src/core/camera.h` and `src/core/camera.cpp` implement first-person camera movement, yaw/pitch mouse look, walking movement, fly mode, sprinting, and projection/view matrix generation.
- `src/main.cpp` owns the camera instance, processes input, resets the path tracer when the camera changes, and updates the flashlight position from the current camera orientation.
- Simple collision handling prevents the camera from clipping through the museum environment by clamping the camera inside the hallway bounds and resolving against transformed instance AABBs.

### 2.2 Procedural Gallery Scene

The museum hallway is built procedurally in code. It includes the room shell, walls, floor, ceiling, pedestals, hanging lamps, exhibit placements, information stands, and fallback placeholder geometry.

Implementation:

- `src/scene/gallery.h` defines gallery constants such as hallway width, length, height, pedestal size, exhibit slots, and lamp information.
- `src/scene/gallery.cpp` constructs the gallery scene using generated boxes and prisms.
- The helper `addBox()` creates box geometry for the room and placeholder models.
- The helper `addPrism()` creates octagonal pedestals and lamp parts.
- `kExhibits` stores the name, OBJ path, physical size, position, yaw, and text metadata for each exhibit.
- `fitToSlot()` scales imported models to fit their assigned display size and places their bottom center on the pedestal or floor.

### 2.3 OBJ and MTL Asset Loading

The project loads external OBJ models and MTL materials for the exhibits. If an asset is missing or unreadable, the gallery falls back to a generated placeholder box with a separate front material.

Implementation:

- `src/geometry/obj_loader.cpp` parses OBJ positions, normals, UVs, faces, material groups, and MTL libraries.
- It supports material fields such as base color, emission, roughness, metallic, IOR, transmission, base-color maps, roughness maps, metallic maps, opacity masks, and normal maps.
- Faces with more than three vertices are triangulated using a fan.
- If normals are missing, the loader generates averaged vertex normals.
- Tangents are computed from UVs for normal mapping in the raster renderer.
- Loaded meshes are appended to the shared `Scene` structure from `src/scene/scene.h`.

### 2.4 Raster PBR Renderer

The raster renderer provides the real-time view of the museum. It uses a metallic-roughness PBR shading model with direct spotlights, normal maps, material textures, emission, and environment lighting.

Implementation:

- `src/raster/raster_renderer.cpp` manages the raster shader, texture binding, material uniforms, environment probe capture, and scene drawing.
- `shaders/raster_basic.vert` transforms vertex positions, normals, UVs, and tangents into world space.
- `shaders/raster_basic.frag` performs raster PBR shading.
- `shaders/pbr.glsl` implements the shared GGX-style BRDF with Schlick Fresnel, GGX distribution, Smith-style geometry term, diffuse/specular split, metallic control, and roughness.
- `src/raster/texture_cache.cpp` loads 2D textures with stb_image, uses sRGB internal format for base-color textures, generates mipmaps, and caches textures by path and type.
- The raster renderer supports base-color, metal-roughness, separate roughness, separate metallic, normal, and alpha-mask textures.

Environment lighting:

- `RasterRenderer::captureEnvironment()` renders the scene into a cubemap from the room center.
- Mip levels of the cubemap approximate rough specular reflections.
- `projectEnvironmentToSh()` projects the cubemap into spherical harmonics for diffuse irradiance.
- `shaders/raster_basic.frag` uses box-projected cubemap lookup for reflections inside the hallway.

### 2.5 Progressive GPU Path Tracer

The project includes a progressive path tracer implemented as a fullscreen OpenGL fragment shader. It traces rays through the same scene data used by the debug ray caster and progressively accumulates samples in floating-point textures.

Implementation:

- `src/tracer/path_tracer.cpp` owns ping-pong accumulation textures, framebuffer objects, path-tracing shader uniforms, display pass, resolution scaling, and accumulation reset logic.
- `shaders/tracer.frag` performs path tracing in GLSL.
- `shaders/tracer_display.frag` applies exposure and tonemapping to the accumulated HDR result.
- `shaders/scene_access.glsl` provides GPU-side ray intersection against the packed scene.
- `shaders/tracer_base_color.glsl` samples base-color texture arrays.
- `shaders/tracer_normals.glsl` samples tangent-space normal maps for traced materials.

Path tracing features:

- Progressive accumulation with ping-pong `GL_RGBA32F` textures.
- Per-pixel random numbers generated by PCG.
- Subpixel jitter for antialiasing when stationary.
- Metallic-roughness GGX BRDF shared conceptually with the raster renderer.
- Cosine-weighted diffuse sampling.
- GGX visible-normal specular sampling.
- Direct light sampling with shadow rays.
- Emissive material contribution.
- Dielectric glass using Schlick Fresnel, Snell refraction, total internal reflection, and IOR handling.
- Russian roulette for long paths.
- Firefly suppression through indirect contribution clamping.

Moving-camera preview:

- The tracer receives a movement flag from `main.cpp`.
- While the view is moving, the shader uses center-pixel sampling, one sample per frame, one bounce, and deterministic direct lighting from light centers.
- When the camera becomes stationary, normal Monte Carlo sampling and accumulation resume.
- This reduces distracting noise during navigation while preserving full-quality progressive rendering when still.

### 2.6 GPU Scene Packing and BVH Traversal

The path tracer cannot use CPU scene objects directly, so the scene is packed into GPU textures. Geometry, materials, instances, and BVH nodes are stored in `GL_RGBA32F` textures and accessed with `texelFetch` in GLSL.

Implementation:

- `src/scene/gpu_scene.h` defines `GpuSceneData`, BVH nodes, mesh ranges, and texture packing contracts.
- `src/scene/gpu_scene.cpp` packs vertices, attributes, triangles, materials, instances, BLAS nodes, and TLAS nodes.
- `buildBlas()` builds a binned SAH BVH for each mesh.
- The tracer uses a two-level acceleration layout:
  - BLAS: object-space BVH per mesh.
  - TLAS: world-space instance list over transformed mesh bounds.
- `shaders/scene_access.glsl` implements AABB tests, triangle intersection, BLAS traversal, TLAS traversal, material decoding, and surface reconstruction.

The GPU layout is documented in `docs/GPU_LAYOUT.md`.

### 2.7 Split Rendering and Debug Ray Cast Mode

The program supports multiple render modes for development and comparison.

Implementation:

- `RenderMode` in `src/main.cpp` supports raster, path trace, split, and debug cast modes.
- Split mode renders raster on one side and path tracing on the other, with a draggable divider.
- `shaders/debug_cast.frag` performs one primary ray and one shadow ray per pixel. It is useful for validating scene packing, BVH traversal, normals, and instance IDs before using the full path tracer.

### 2.8 Exhibit Inspection System

Users can click exhibits to inspect them in a focused orbit view. Information stands can also be clicked to read printed exhibit cards close-up.

Implementation:

- `src/scene/exhibit_interaction.h` implements `pickSurface()`, which ray casts from the camera into scene triangles.
- A broad-phase bounding sphere test rejects objects that are far from the ray before triangle intersection.
- `ExhibitInspection` stores the selected item, center point, radius, yaw, pitch, zoom, and front orientation.
- `ExhibitInspection::open()` frames an exhibit based on its transformed mesh bounds.
- `ExhibitInspection::openCard()` frames the printed card submesh for readable close-up display.
- `src/main.cpp` switches between gallery movement and inspection controls, draws inspection UI, and renders selected objects with either raster or path tracing.

### 2.9 Information Cards and Labels

Each exhibit includes an information stand with a printed label texture. Clicking a card opens a close-up reading view.

Implementation:

- `src/scene/gallery.cpp` procedurally builds stand geometry using boxes.
- Each stand gets a material whose `baseColorTex` points to a label image under `assets/labels/`.
- `exhibitLabel` on `Instance` links a stand back to the exhibit slot index.
- `openCard()` in `ExhibitInspection` computes the card surface bounds from the stand mesh's final submesh.

### 2.10 Playable Arcade Cabinet

The arcade cabinet is not only a static exhibit. It contains a playable minigame called Neon Relay, rendered into a texture and shown on the cabinet screen.

Implementation:

- `src/arcade/neon_relay.h` and `src/arcade/neon_relay.cpp` implement the game state and display.
- `NeonRelay` tracks lanes, obstacles, score, best score, player lane, jump timing, and procedural row generation.
- A small xorshift random generator produces track patterns.
- `ArcadeDisplay::render()` renders an ImGui-based game screen into an offscreen framebuffer texture.
- The arcade screen texture is passed to both the raster and path tracing shaders.
- `shaders/arcade_screen.glsl` maps the live texture onto the cabinet screen region.
- `drawCabinetControls()` projects cabinet button positions into screen space so the user can click the cabinet controls directly.

### 2.11 Mesh Decimation / Level of Detail

The project includes Garland-Heckbert style quadric error metric decimation to reduce mesh complexity for path tracing.

Implementation:

- `src/geometry/qem.cpp` implements `decimate()`.
- Each vertex accumulates plane quadrics from adjacent faces.
- Edge collapse candidates are stored in a priority queue by error cost.
- Boundary, topology, material-group, duplicate-position, and normal-flip checks reject unsafe collapses.
- Normals, UVs, and tangents are interpolated during edge collapse.
- `src/main.cpp` lets the user control the tracer mesh ratio for exhibit models, then rebuilds the trace scene when the slider changes.

### 2.12 Lighting System

The museum uses shared spotlight data for raster and path tracing.

Implementation:

- `src/scene/lights.h` defines `SpotLight`, including position, target, color, intensity, cone angles, radius, and ambient term.
- `galleryLamps()` in `src/scene/gallery.cpp` creates one warm spotlight per exhibit.
- `src/main.cpp` creates a camera-attached flashlight by offsetting from camera position and aiming along `camera.forward()`.
- Raster rendering treats lights as direct spotlights plus environment approximation.
- Path tracing samples lights with shadow rays and disk-light support when stationary.

### 2.13 Shader Reload and Smoke Testing

The project supports shader reload during development and automated screenshot testing.

Implementation:

- Pressing F5 calls `reloadShaders()` in `main.cpp`.
- `src/core/shader.cpp` expands local `#include` directives before compiling GLSL files.
- `--smoke-test out.png` renders a fixed number of frames, saves a screenshot, computes mean luminance, and exits successfully if the image is not black.
- `ctest` runs the project tests.
- `tools/check_shaders.py` can validate shader expansion and GLSL syntax when `glslangValidator` is available.

## 3. Architecture Summary

The application is organized into clear modules:

| Module | Purpose |
|---|---|
| `src/core/` | Window creation, GL helpers, shader loading, camera, GPU mesh upload |
| `src/scene/` | Scene data structures, gallery construction, lights, GPU scene packing, interaction |
| `src/geometry/` | OBJ/MTL loading and QEM mesh decimation |
| `src/raster/` | Real-time raster PBR renderer and texture cache |
| `src/tracer/` | Progressive path tracer host code and texture-array support |
| `src/arcade/` | Neon Relay minigame and arcade display rendering |
| `shaders/` | GLSL vertex and fragment shaders shared by raster, path tracing, and debug modes |
| `assets/` | Models, textures, labels, and other visual resources |
| `docs/` | Technical documentation and credits |

The central data structure is `Scene` in `src/scene/scene.h`. It contains meshes, materials, texture paths, and placed instances. Raster rendering reads this CPU scene directly and draws uploaded `GpuMesh` objects. Path tracing uses `GpuScene` to convert the same scene into packed float textures for GLSL ray traversal.

## 4. User Interaction and Controls

Important controls:

| Input | Action |
|---|---|
| WASD | Move through museum |
| Shift | Sprint |
| Mouse | Look around when captured |
| Tab / Esc | Release mouse or exit modes |
| F | Toggle fly mode |
| T | Toggle raster and path tracing |
| F5 | Reload shaders |
| Click exhibit | Open inspection view |
| Drag in inspection | Orbit selected exhibit |
| Scroll in inspection | Zoom selected exhibit |
| Click information card | Read label close-up |
| Play Neon Relay | Enter playable arcade cabinet mode |

## 5. Validation

The project was verified using the available CMake presets and smoke tests.

Commands:

```bash
cmake --build --preset linux
ctest --preset linux
./build/linux/museum --mode trace --frames 10 --spp 1 --smoke-test /tmp/opencode/trace.png --no-ui
```

Validation coverage:

- The project builds successfully.
- Unit tests pass through CTest.
- Raster mode smoke tests produce non-black images.
- Debug ray cast mode confirms that GPU scene traversal works.
- Path trace smoke tests confirm that the tracer compiles, renders, accumulates samples, and displays non-black output.
- Shader compilation failures are reported by `Shader::reload()` and visible in the console.

## 6. Challenges and Solutions

### 6.1 Keeping Raster and Path Tracing on the Same Scene

Challenge:

Raster rendering can draw normal CPU-side mesh objects, but path tracing needs random-access scene data on the GPU.

Solution:

The project uses a shared CPU `Scene` format, then converts it into GPU float textures through `GpuScene`. This lets both renderers use the same gallery, models, materials, and transforms.

### 6.2 OpenGL 4.1 Compatibility

Challenge:

The project targets OpenGL 4.1 for macOS compatibility, which means no compute shaders, SSBOs, image load/store, or modern bindless features.

Solution:

The path tracer is implemented as a fullscreen fragment shader. Large scene buffers are represented as `GL_RGBA32F` textures and accessed with `texelFetch`.

### 6.3 Path Tracing Noise During Motion

Challenge:

Monte Carlo sampling is noisy when the camera moves because accumulation resets and each frame contains only a small number of samples.

Solution:

The tracer receives a moving flag. During movement it switches to a deterministic preview: center pixel sampling, one sample per frame, one bounce, and deterministic direct lighting. Once movement stops, progressive Monte Carlo accumulation resumes for higher-quality output.

### 6.4 Imported Model Complexity

Challenge:

Real exhibit models can contain many triangles, slowing path tracing.

Solution:

QEM decimation reduces exhibit meshes for the trace scene while the raster renderer can still use full-resolution meshes. The UI exposes a trace mesh ratio slider.

### 6.5 Object Inspection and Card Reading

Challenge:

Users need to interact with specific objects in a dense scene.

Solution:

The project performs CPU ray picking against scene triangles. It uses broad-phase bounds first, then exact triangle intersection. Selected objects are shown in a separate orbit-style inspection view.

## 7. Limitations and Future Work

Current limitations:

- The path tracer still uses simplified handling for difficult lighting cases such as emissive mesh importance sampling and caustics.
- Moving path-trace preview uses hard deterministic lighting, so it is stable but less physically complete while moving.
- The TLAS is simple because the gallery has a small number of instances.
- Metallic and roughness textures are fully used by raster rendering, while the tracer primarily uses scalar metallic/roughness material values.
- Transparent glass shadows are simplified; straight shadow rays treat glass as an occluder.

Possible future improvements:

- Add true GGX-prefiltered environment maps for raster IBL.
- Add emissive mesh sampling to reduce path tracer noise from small bright surfaces.
- Add temporal denoising or spatial denoising for the path tracer.
- Build a full TLAS for larger scenes.
- Add more exhibits and richer museum navigation tasks.
- Add more physically accurate rough glass and caustic support.

## 8. Conclusion

Retro Tech Museum combines multiple computer graphics techniques into one interactive application. The project demonstrates a complete content pipeline from OBJ/MTL loading to scene construction, raster PBR rendering, progressive GPU path tracing, BVH acceleration, mesh decimation, texture management, exhibit interaction, and an embedded playable arcade cabinet. The result is both a technical graphics demo and an interactive virtual museum experience.
