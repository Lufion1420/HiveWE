---
description: OpenGL rendering, GPU resources, shaders, and debug overlay conventions
paths:
  - "src/resources/**"
  - "src/main_window/**"
  - "src/model_editor/**"
  - "data/shaders/**"
---

# HiveWE Rendering

## Key files

- `src/resources/` — textures, meshes, shaders, particles, skinned meshes.
- `src/base/render_manager.ixx`, `src/main_window/glwidget.cpp` — render loop and viewport.
- `data/shaders/` — GLSL sources.

## Rules

- Load assets through `ResourceManager` — cache is intentional and thread-safe.
- `ResourceManager::load<GroundTexture>` / `load<Texture>` take bare paths: no extension and no `_diffuse` suffix. The loader adds `_diffuse` for HD and probes `.tga`/`.blp`/`.dds`; passing a suffixed path doubles it. Each probe goes through the whole `Hierarchy`, so a map file overrides a stock tile only with the stock extension (`.blp` in SD) or `.tga`; a DDS import has no effect in SD.
- `ResourceManager` path keys are path + `T::name` + id, so a `load_keyed` key that starts with a NUL byte never meets one. Model-folder textures use this (`src/resources/model_texture_source.ixx`, also the seam where a `.wmpack` reader goes, plan `.claude/plans/wmpack_reader.md`).
- `GLThreadPool` shared contexts + explicit sync — do not remove casually.
- `Map::update()` / `Map::render()` are hot paths.
- Debug overlay (`glwidget.cpp`): distinguish HiveWE terrain-space vs Warcraft world-space; user readouts prefer Warcraft coordinates.
- Treat debug overlays as user-facing tools — trim low-signal entries.

## Image decoding and fallbacks

- `Hierarchy::open_file` can return another format than the requested extension (a `filealiases.json` target gets a `.dds` retry, `.blp`/`.tga` targets only): image decoders choose by content (`blp::has_blp1_magic`), never by `path.extension()`.
- An undecodable image gives a placeholder and one log line in `Texture` and `GroundTexture`; `PathingTexture` returns an error. `ResourceManager::load` turns a loader throw into an error result and many callers use `.value()`, so check every caller before making any loader stricter.
- Decode images through `decode_image` (`src/resources/texture.ixx`). The one other `SOIL_load*` call, in `GPUTexture`, is guarded by `image_header_is_safe`: add no direct calls. SOIL picks its decoder from the bytes.
- `stbi_info` is not equivalent to the stb decoder: for a BMP it gives the signed stored height, and the DDS decoder reports `req_comp` as the channel count where `stbi_info` would not.
- The linked SOIL2 library has no `SOIL_free_image_data` (declared in the header, link error): free SOIL buffers with `std::free`, BLP buffers with `delete[]`.
- `tjDecompress2` returns -1 for harmless warnings too: tell them from fatal errors with `tjGetErrorCode` (a warning on cut-short input still counts as failed). With a target width and height and pitch 0 it never writes past w*h*4.

## Model Editor and preview

- The Model Editor and the main-window sidebar Model Preview share `ModelEditorGLWidget`: a playback change there also changes the preview.
- Squirt emitters never stream: they burst on KP2E keys (rule: `mdx::squirt_window` in `mdx.ixx`), not on the sequence wrap, so the `wrapped` / `sequence_just_wrapped` plumbing is unused by them. A lone key fires once and not on later loops (user observation in Blizzard's World Editor, NCOW_SFX_SlashAreaYellow). Two or more equal keys are silent in HiveWE; the game's behaviour is unknown (Needs verification).
- `ParticleEmitter2` area: MDX length (KP2N) spans local X, width (KP2W) local Y.
- WarMash, mdx-m3-viewer and Retera's Model Studio share ancestry on emitter behaviour: their agreement counts as one source and does not prove game behaviour. Blizzard's World Editor preview does.
- A global-sequence track whose first key is past the sequence's end holds that key's value (WarMash `SdSequence`). `SkeletalModelInstance` and `layer_animation.ixx` each implement track windows: check both.
- A frame exactly on a key reads that key on every track, stepped to or jumped to (`SkeletalModelInstance::advance_keyframes`). Only duplicate-frame keys still differ: `advance_keyframes` and `layer_animation::sample_track` can read different ones (from reading the code; Needs verification).
- Model views set `SkeletalModelInstance::freeze_globals_without_sequences`, which holds the global tracks of a model without sequences at time 0: set it on every new view instance. The map never sets it.
- `mdx::empty_file_problem` refuses an `.mdx` without model data at viewer entry points only: `MDX::load` stays lenient for its other callers.
- The `ParticleEmitter2` renderer does not keep head/tail cell indices inside the texture atlas, so a black particle capture can be correct: check the filter mode (Modulate is invisible on black) and the intervals against rows x columns first.
- `SkeletalModelInstance::sequence_index` stays 0 when a model has no sequences (only MDX load adds one, MDL does not), so `sequence_index >= 0` is no guard.
- OpenGL vertex arrays are per context and keep deleted buffers alive. Every `EditableMesh` owner must destroy it with the context it was built in current: a wrong-context delete removes another context's array of the same name.
- ADS float/dock gives a `QOpenGLWidget` a new context (Needs verification: `src/main.cpp` sets `AA_ShareOpenGLContexts`, and QA saw `initializeGL` apparently not rerun on 2026-11-28), so `ModelEditorGLWidget` releases on `aboutToBeDestroyed`. `ModelGridGLWidget` has no such handler. The `GLWidget` destructor does not make its context current.
- Camera-facing nodes: every instance poses with the one WarMash billboard path. Views with their own camera set `SkeletalModelInstance::camera_basis` before `update()`; instances without one (map objects, brush previews, click helpers) face the global map camera, so move the camera before posing.
- The map and the Model Editor share one skin layout (`src/resources/editor_skin.ixx`: 24 bytes per vertex, 8 influences, u16 node indices; the map packs with `pack_for_map`, where damaged skinning follows node 0). On the map a mesh uploads `SkinnedMesh::bone_count` matrices per instance, which can exceed `mdx->bones.size()`; skin shaders, picking included, read only indices with a weight above 0.
- `glm::quat()` is all zeros in this build (no `GLM_FORCE_CTOR_INIT`): treat a zero quaternion as identity.
- `from_rotation_translation_scale_origin` scales after rotating, the reverse of gl-matrix/WarMash, so a ported negative scale mirrors the wrong axis (see `mirror_own_z`).
- `SkeletalModelInstance::render_nodes` slots can be empty: loops over them skip a null `node`.
- The map view draws `ParticleEmitter2` only, no ribbons or v1 `ParticleEmitter`. Its instance matrix includes 1/128, so particles need a unit factor (`particle_unit_scale`) separate from `particle_scale`: place instances with `update_map_location`.
- `Map::update` never animates `doodads.special_doodads`.
- `mdx` extents are not always the authored ones: at load, `MDX::validate` recalculates an all-zero model extent, which grows it from emitter values.
- The `ParticleEmitter2` pool size comes from file values (peak emission rate times life span); `MDX::render_problem` caps it for untrusted models.
- `EditableMesh::geosets` skips `lod != 0` geosets, so its indices differ from `mdx->geosets`. Key per-geoset UI state on `MeshEntry::source_index`.
- The Model Editor viewport uses the default orbit camera, not the model's CAMS.
- `ModelThumbnailCache` caches each model's file key (its file stamp) until the browser's Reload (`forget()`): a file changed on disk keeps its key until then.
- `glm::perspective` takes radians. The preview views' vertical field of view is `preview_fov_y` (50.7 degrees, `src/model_editor/preview_view.ixx`), while compact previews still frame with 70 degrees so they look unchanged: do not unify the two as a cleanup.
- WarMash rule: a track with keys but none in the current sequence window gives the table default (texture 0, alpha 1), not the layer's static field. `src/resources/layer_animation.ixx` does this for KMTF; layer alpha (KMTA) goes through `SkeletalModelInstance::interpolate_keyframes`, which still returns the static alpha. The alpha 1 default: Needs verification.
- Offscreen hooks (HD setting, script steps, which are separated by `;`): `.claude/tools/ui-capture/README.md` "Offscreen QA runs".
- Model Editor Save MDX is a modal `QFileDialog`, not drivable offscreen: cover the save path with an in-process test.
- Storm VFX (the user's converted Naruto Storm effects, read only, in the Desktop folder `Model -Conversions WIP\Storm_VFX`) use no particles or ribbons. The measured brief and acceptance set are linked in the notes of Asana ticket 1220963798672494.
- To compare with the Storm VFX preview GIFs: orthographic, pitch 56, yaw 0, background 0.18, a 184-unit figure at screen-left (defaults of `vfx_gif.py`, renderer `vfx_preview.py`, in `C:\Users\mauri\Desktop\Model -Conversions WIP\scripts\tools\vfx\`, read only). Single effects can differ: see the GIF bullet in `.claude/tools/ui-capture/README.md`.

## Bug-fix order

Resource loading → GL context/thread assumptions → render toggles → shaders last.

## Profiling

Use `ReleaseTracing` preset (Tracy) for startup, loading, or render performance work.
