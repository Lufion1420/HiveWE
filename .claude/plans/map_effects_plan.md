# Plan: map effects draw like in the Model Editor (Asana 1220963821845299)

Read-only plan, 2026-12-04, from HEAD 7a4d3211. Nothing was built or run. One UI change, decided after the planning run: the map view warning (section C).

## Status (2026-12-04)

Asana 1220963821845299. Approved by the user 2026-12-04. Not started.

User decisions 2026-12-04:
1. Accept about 64 MB more GPU memory for the map skin buffer.
2. A map model with broken skin data stays drawn (bad geoset on node 0, one log line) AND shows a warning at the bottom of the map view: mockup `designs/proposals/map-view-warnings/`, version A with its default answers, including: the warning stays after the last object using the model is deleted; the warning box blocks clicks under it. The mockup is approved (gate 1); the gate 2 Qt prototype screenshot is still needed.

## Already done (do not repeat)

| Item | Commit | Where |
|---|---|---|
| Draw order (WarMash `layer_animation::draw_order`), per-draw state, batching that keeps each model's order | b8965713 | `src/resources/skinned_mesh.ixx:425-509`, `src/base/render_manager.ixx:560-674` |
| Alpha test / visibility cull per filter mode | b8965713 | `skinned_mesh.ixx:402-405`, `render_manager.ixx:263-275`, `:704` |
| Texture animation (TXAN, SD) and KMTF flipbooks, per instance | b8965713 | `skinned_mesh.ixx:470-473, 619-635`, `render_manager.ixx:277-289`, `data/shaders/skinned_mesh_sd.vert:150-171`, both `.frag` |
| ParticleEmitter2 on the map | 0f786ccf | `render_manager.ixx:406-431` |

HD UV animation is missing in both renderers (`skinned_mesh.ixx:623`), so it is parity, not part of this ticket.

## Remaining

### A. Billboards (user decision 2026-11-28)

Current:
- `src/resources/skinned_mesh/skeletal_model_instance.ixx:240` `warmash_billboards_without_camera_basis = false`.
- `:462-510` old path: only the full billboard flag, ignores the local KGRT rotation and lock X/Y/Z.
- `:515-540` WarMash path; `:248-250` falls back to `camera.view_inverse` when no `camera_basis`.
- Editor views, thumbnails, object grid and VFX sandbox set `camera_basis`; only map instances, brush previews and click helpers do not.
- `map.ixx:759` updates the camera before the skeletons (`:795-821`); brushes re-pose each frame (`doodad_brush.cpp:547,620`, `unit_brush.cpp:341,387`). `instance_rotation` is set by `update_location` for every placed object. No new plumbing needed.

Change:
- Use the WarMash path for all instances. Recommended: delete the switch, the old path (`:462-510`) and `uses_warmash_billboards` (simplify `billboard_facing` `:569`) instead of leaving dead code behind a `true` constant.
- Tests: replace `tests/billboard_test.cpp:320-399` (they assert the switch is false and pin the old math, including `earlier_pose` `:112-148`).
- QA hook bug that must be fixed first: `src/main_window/map_instances_qa.cpp` `place()` poses instances (`:100`) BEFORE it sets the camera (`:103-108`), so billboard shots would face the previous camera. Move the camera block above the loop (needs radius/half only).

Risk:
- Non-billboard models: both paths build the same matrices (same TRS call, same parent multiply). Pin with a test.
- Billboard models change on the map, on purpose: local rotation now applies, lock axes now turn. Emitters on billboarded nodes change spawn direction.
- Performance: one quaternion product per node more, no per-instance matrix inverse; allocates nothing. Verify with `bench`.
- Non-uniformly scaled objects: facing cannot be exact (`billboard_facing` returns nothing). Expected, not chased.
- Special doodads are never updated (`Map::update`), unchanged.

Proof:
- Unit: instance without basis, global camera set (`MapCamera` helper), `update_map_location` with rotation and 1/128 scale, `billboard_facing > 0.999` at two cameras for full and lock X/Y/Z; model without billboard flags equals a plain TRS pose.
- Hook: new `--qa-map-instances` command `facing;<model>;<seq>;<ms>;<yaw>;<pitch>` logs checked nodes and the minimum facing of the placed instance; FAIL below 0.999 or with 0 nodes. Plus `shot;` pictures old exe vs new exe (Storm VFX billboard model), and one `particles;` line (goes through the real `Map::update`).

### B. Bone limit / skinning

Current (map) versus Model Editor (`src/resources/editor_skin.ixx`):
1. One byte per bone index: `skinned_mesh.ixx:254-258`, `utilities.cpp:147-193`. SD indices above 255 are silently truncated; HD above 255 throws, so the model fails to load (`skinned_mesh.ixx:213-215`).
2. 4 influences, editor 8 (`utilities.cpp:156`).
3. Only `mdx->bones.size()` matrices uploaded per instance (`render_manager.ixx:255-261, 581, 697`; picking `skinned_mesh.ixx:674`). `validate()` numbers bones first, helpers and other nodes after, so a vertex skinned to a non-bone node reads the next instance's (or mesh's) matrices.
4. Robustness: empty `matrix_groups` entry divides by zero (`utilities.cpp:156-159`); a geoset without vertex groups uploads `vertices * 8` bytes from an empty vector (`skinned_mesh.ixx:308-313`); matrix indices are not range checked on the map (map models never pass `render_problem`).
5. Picking shader `skinned_mesh_instance_color_coded.vert`: `int(x & 0xFF000000) >> 24` sign-extends for indices of 128 and up (from reading, not run).

Change:
- `SkinnedMesh` packs with `editor_skin::pack` (24-byte `VertexSkin`: 8 u16 indices, 8 u8 weights). Add a GL-free helper in `EditorSkin` returning the packed skin plus "highest node used + 1", and a fallback (whole geoset to node 0, one log line) when `geoset_problem` reports something, so a model that draws today does not become an invalid-model box.
- Per mesh `bone_count` = highest node used + 1 (at least 1), not all node slots: ordinary models upload no more than today. Use it at the four places in item 3.
- `skinned_mesh_globals.ixx:72-73` weight buffer stride 8 -> 24 bytes (4M vertices: 32 MB -> 96 MB, immutable storage). `skinned_mesh.ixx:308-313` offsets.
- `DrawInfo` gets `skin_average` (SD average sum/total, HD sum/255): `skinned_mesh_globals.ixx:30-41`, `DrawEntry`, `render_manager.ixx:592-601, 714-725`, and the struct in `skinned_mesh_sd.vert` and `skinned_mesh_hd.vert`. Port `skin_matrix()` from `editable_mesh_sd.vert:62-76`.
- Picking shader: same layout and loop; `skin_average` as a uniform set per geoset in `render_color_coded`.
- Remove `matrix_groups_as_skin_weights`, `skin_as_u8_weights`, `skin_fits_u8` if no user remains (grep first, including tests); update `mdx.ixx:381-383` comment.

Risk:
- Touches every map model. SD groups of 1-4 bones: today integer weights (e.g. 128/127), new exact average; sub-pixel differences possible.
- Vertex shader cost: loop over 8 with weight test instead of 4 fixed reads. Measure `bench` (1000+ instances) and `viewport` before and after.
- +64 MB GPU memory (NEEDS_DECISION 1).
- A `DrawInfo` layout mismatch between C++ and GLSL breaks everything: check stride in all three places.
- `.ixx` struct layout change: build with `--clean-first` and smoke-run (build policy, stale incremental link).

Proof:
- Unit (GL-free): helper keeps indices above 255, 8 influences, non-bone nodes counted in bone_count; empty group / no vertex groups / out-of-range index fall back without throwing; ordinary model gives bone_count <= bones.size().
- Sweep: with `HIVEWE_BROWSER_MODEL_DIR` / `HIVEWE_STORM_VFX_DIR`, count geosets that would take the fallback and models whose bone_count exceeds `bones.size()` (print counts; this also measures how common item 3 is, unknown today).
- Hook: `skin;<model>` logs node slots, bones, uploaded bone_count, max influences, fallback geosets. `pick;<model>;<seq>;<ms>` renders `render_color_coded` into the hook framebuffer and compares covered pixels with the `shot` silhouette (PASS above e.g. 95 percent overlap on an opaque model).
- `shot;` with count 1 and count 4 of a large-skeleton or helper-skinned model (Storm VFX, copied into the sandbox `data\overrides`), old exe vs new; stock skeletal models (footman, an HD unit if present) old vs new near-identical (differing-pixel count).

### C. Map view warning for broken skin data (user decision 2026-12-04)

- Look and behaviour: the mockup named in Status (version A).
- Detection must run before the clamp: `MDX::validate` (`src/file_formats/mdx/validator.cpp`, "Fix vertex groups that reference non existent matrix groups") clamps out-of-range vertex groups at load and adds a matrix group where none exists, so a check on the loaded model (the section B fallback included) does not see them (designer finding).
- Gate 2: the first cpp-dev step of this part is a real Qt prototype of the warning on the map view with theme QSS, screenshotted with `.claude/tools/ui-capture/`; the user approves it before the wiring.

## Other differences found (file in Asana, do not fix here)
- Map positions are packed with a fixed 8192 extent (`skinned_mesh.ixx:262`); the editor uses floats. Clamp behaviour not checked.
- HD frag: map `sqrt(1 - dot)` (`skinned_mesh_hd.frag`) vs editor `sqrt(max(0, ...))`. One-line fix, may ride along with step 3.
- Same in both renderers, so not parity: HD UV animation, ribbons, KMTA unkeyed default, `dont_inherit_*` node flags.

## Steps

Estimates are cpp-dev totals (reading, edits, clean build, ctest, hook runs), already scaled up for the known 3x underestimate. QA plus review per step add about 100-200k. HiveWE startup in a hook run takes up to about 80 s.

| Step | Content | Estimate |
|---|---|---|
| 1 | Billboards: switch + remove old path, tests, `place()` camera fix, `facing` command | 220k |
| 2 | Skinning proof first: `skin` and `pick` commands, GL-free helper + tests + sweep counts, baseline pictures/bench from the unchanged renderer (keep a copy of the exe) | 220k |
| 3 | Switch the map to the new skin layout, shaders, bone_count, picking; compare against step 2 baseline | 280k |

| 4 | Warning (section C): Qt prototype and screenshot, stop for gate 2 | not estimated |
| 5 | Warning wiring: detection before the clamp, tests | not estimated |

Steps 1 to 3 total about 720k, plus QA/review about 400k. Each step is one commit. Step 1 is independent of 2 and 3. If step 2 sweep shows no affected models, step 3 still stands (Storm VFX large skeletons are the stated reason), but tell the user.

### Brief 1 (cpp-dev): billboards on the map
Read `.claude/rules/hivewe-rendering.md`, `hivewe-core.md`, `hivewe-cpp-modules.md`, `hivewe-build-policy.md`; section A above; ui-capture README "Offscreen QA runs". Do: section A change, tests, hook fix and `facing` command (document in `map_instances_qa.h`). Do not touch `billboard_rotation` itself. Done when: ctest green, `facing` PASS on a Storm VFX billboard model in a sandbox, old/new `shot` pictures saved, `bench` before/after reported. Offscreen, no input, no sound; build lock; Agent preset only; build and ctest on separate lines.

### Brief 2 (cpp-dev): skinning checks and baseline
Section B "Proof" and the helper. No renderer behaviour change. `pick`/`shot` must record the current results (expected to FAIL or look wrong for affected models: record, do not fix). Report sweep counts and baseline numbers; save the old exe copy in the scratchpad.

### Brief 3 (cpp-dev, consider opus only if a first attempt fails): map skin layout
Section B "Change". Clean-first build plus smoke run. Done when: ctest green, `skin`/`pick`/`shot` PASS, stock models near-identical to baseline, `bench` within about 10 percent (report if not), no GL errors. Reviewer: check C++/GLSL struct stride and every `bones.size()` use.

Steps 4 and 5 have no briefs yet.

After the steps: release-manager CHANGELOG; docs-keeper updates `hivewe-rendering.md` camera-facing and bone-matrix bullets and `hivewe-file-formats.md:144`.
