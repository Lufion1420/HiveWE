# Plan: map effects draw like in the Model Editor (Asana 1220963821845299)

Read-only plan, 2026-12-04, from HEAD 7a4d3211. Nothing was built or run. One UI change, decided after the planning run: the map view warning (section C).

## Status (2026-12-04)

Asana 1220963821845299. Approved by the user 2026-12-04. Steps 1 (billboards) and 2 (skinning checks and baseline) done 2026-12-04; next is step 3; steps 4 and 5 not started.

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

### B. Bone limit / skinning

Current (map) versus Model Editor (`src/resources/editor_skin.ixx`):
1. One byte per bone index: `skinned_mesh.ixx:254-258`, `utilities.cpp:147-193`. SD indices above 255 are silently truncated; HD above 255 throws, so the model fails to load (`skinned_mesh.ixx:213-215`).
2. 4 influences, editor 8 (`utilities.cpp:156`).
3. Only `mdx->bones.size()` matrices uploaded per instance (`render_manager.ixx:255-261, 581, 697`; picking `skinned_mesh.ixx:674`). `validate()` numbers bones first, helpers and other nodes after, so a vertex skinned to a non-bone node reads the next instance's (or mesh's) matrices.
4. Robustness: empty `matrix_groups` entry divides by zero (`utilities.cpp:156-159`); a geoset without vertex groups uploads `vertices * 8` bytes from an empty vector (`skinned_mesh.ixx:308-313`); matrix indices are not range checked on the map (map models never pass `render_problem`).
5. Picking shader `skinned_mesh_instance_color_coded.vert`: `int(x & 0xFF000000) >> 24` sign-extends for indices of 128 and up (from reading, not run).

Change:
- `SkinnedMesh` packs with `editor_skin::pack_for_map` (`src/resources/editor_skin.ixx`, from step 2, not yet used by the renderer). It returns the 24-byte skin, `bone_count`, `average` (for `skin_average`) and the fallback reason, and logs the fallback line itself.
- Per mesh `bone_count` = the highest over its geosets, not all node slots: ordinary models upload no more than today. Use it at the four places in item 3.
- `skinned_mesh_globals.ixx:72-73` weight buffer stride 8 -> 24 bytes (4M vertices: 32 MB -> 96 MB, immutable storage). `skinned_mesh.ixx:308-313` offsets.
- `DrawInfo` gets `skin_average` (SD average sum/total, HD sum/255): `skinned_mesh_globals.ixx:30-41`, `DrawEntry`, `render_manager.ixx:592-601, 714-725`, and the struct in `skinned_mesh_sd.vert` and `skinned_mesh_hd.vert`. Port `skin_matrix()` from `editable_mesh_sd.vert:62-76`.
- Picking shader: same layout and loop; `skin_average` as a uniform set per geoset in `render_color_coded`.
- Draw and picking shaders both keep the `weight > 0` guard: HD keeps the indices of zero-weight influences, which `bone_count` does not cover.
- Fix and test two existing map renderer crashes on damaged models: an empty matrix group (0xC0000094, divide by zero) and a group size of 0xFFFFFFFF (0xC0000005).
- `pack_for_map` returns `bone_count` 1 when `node_count` is 0: state that precondition or guard the upload.
- Add a test where a helper-skinned vertex gives `bone_count > bones.size()`.
- `skin;` with an empty or missing path logs PASS with 0 nodes: make it FAIL.
- Remove the now unused `RenderNode::billboarded*` fields.
- Remove `matrix_groups_as_skin_weights`, `skin_as_u8_weights`, `skin_fits_u8` if no user remains (grep first, including tests); update `mdx.ixx:381-383` comment.

Risk:
- Touches every map model. SD groups of 1-4 bones: today integer weights (e.g. 128/127), new exact average; sub-pixel differences possible.
- Vertex shader cost: loop over 8 with weight test instead of 4 fixed reads. Measure `bench` (1000+ instances) and `viewport` before and after.
- +64 MB GPU memory (NEEDS_DECISION 1).
- A `DrawInfo` layout mismatch between C++ and GLSL breaks everything: check stride in all three places.
- `.ixx` struct layout change: build with `--clean-first` and smoke-run (build policy, stale incremental link).

Step 2 results (2026-12-04):

Sweep:

| Set | Read | LOD0 geosets | Fallback | bone_count > bones.size() | Index 128+ | Index 256+ | >4 influences |
|---|---|---|---|---|---|---|---|
| Stock SD | 2868 | 8320 | 0 | 0 | 20 | 4 | 137 |
| Stock HD sample | 83 | 672 | 0 | 0 | 40 | 0 | 0 |
| Storm VFX | 211 | 10452 | 0 | 0 | 45 | 20 | 4 |

No sampled model reads past the uploaded bones (item 3); the real defect is SD index truncation above 255 (item 1). Step 3 still stands; the user was told.

Baseline, from the unchanged renderer:
- `pick` PASS: footman 99.49, HD Arthas 100, HD Antonidas 99.84 percent. Storm models with transparent quads FAIL by design (29-66 percent): judge those by old/new `shot`.
- `bench`, median of 3, cpu / glFinish ms: footman x1000 0.90 / 1.20, x4000 3.88 / 4.87; HD Arthas x1000 5.19 / 8.49; M10 x200 12.48 / 12.65; A12 x200 35.29 / 37.54. `viewport` 1.95 ms. Spread is up to 35 percent: alternate old and new runs.
- The baseline exe and pictures are in a session scratchpad that may vanish. The baseline is the step 2 commit's build: before step 3's first build, copy it from `build/Agent` (or rebuild that commit).

Proof for step 3 (hook commands: `src/main_window/map_instances_qa.h`):
- `skin` and `pick` on the models above; the two damaged-model cases draw without crashing.
- `shot` with count 1 and count 4 of a large-skeleton Storm VFX model (index 256+, copied into the sandbox `data\overrides`), old exe vs new; stock skeletal models (footman, an HD unit) old vs new near-identical (differing-pixel count).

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
| 1 | Billboards on the map (done 2026-12-04) | 220k |
| 2 | Skinning checks and baseline (done 2026-12-04) | 220k |
| 3 | Switch the map to the new skin layout, shaders, bone_count, picking; compare against step 2 baseline; the section B extras (layout changes, `--clean-first`) | 280k |
| 4 | Warning (section C): Qt prototype and screenshot, stop for gate 2 | not estimated |
| 5 | Warning wiring: detection before the clamp, tests | not estimated |

Steps 1 to 3 total about 720k, plus QA/review about 400k. Each step is one commit.

### Brief 3 (cpp-dev, consider opus only if a first attempt fails): map skin layout
Read `.claude/rules/hivewe-rendering.md`, `hivewe-core.md`, `hivewe-cpp-modules.md`, `hivewe-build-policy.md`; section B; ui-capture README "Offscreen QA runs". Offscreen, no input, no sound; build lock; Agent preset only; build and ctest on separate lines. Section B "Change" and "Proof for step 3". Clean-first build plus smoke run. Done when: ctest green, `skin`/`pick`/`shot` as in "Proof for step 3", stock models near-identical to baseline, `bench` within about 10 percent (report if not), no GL errors. Reviewer: check C++/GLSL struct stride and every `bones.size()` use.

Steps 4 and 5 have no briefs yet.

After the steps: release-manager CHANGELOG; docs-keeper updates `hivewe-rendering.md` bone-matrix bullet and `hivewe-file-formats.md:144`.
