# Plan: map effects draw like in the Model Editor (Asana 1220963821845299)

Planned 2026-12-04 from HEAD 7a4d3211.

## Status (2026-12-04)

Complete. Asana 1220963821845299, approved by the user 2026-12-04. Steps 1 to 3 done 2026-12-04. The user accepted about 64 MB more GPU memory for the map skin buffer.

Dropped by the user on 2026-12-04 as an edge case (the sweep below found no model that would trigger it): steps 4 and 5, the warning at the bottom of the map view for broken skin data (mockup `designs/proposals/map-view-warnings/`). Do not build it. A damaged geoset follows node 0 and logs one line.

## Done

| Item | Commit |
|---|---|
| Draw order (WarMash `layer_animation::draw_order`), per-draw state, batching that keeps each model's order; alpha test and cull per filter mode; texture animation (TXAN, SD) and KMTF flipbooks per instance | b8965713 |
| ParticleEmitter2 on the map | 0f786ccf |
| Billboards on the map (step 1) | dbdf756b |
| Skinning checks and baseline hook commands (step 2) | 0cbb1f95 |
| Map and picking use the Model Editor skin layout (step 3, 2026-12-04); includes the HD frag normal `sqrt` clamp | step 3 commit |

## Skinning sweep (step 2, 2026-12-04)

| Set | Read | LOD0 geosets | Fallback | bone_count > bones.size() | Index 128+ | Index 256+ | >4 influences |
|---|---|---|---|---|---|---|---|
| Stock SD | 2868 | 8320 | 0 | 0 | 20 | 4 | 137 |
| Stock HD sample | 83 | 672 | 0 | 0 | 40 | 0 | 0 |
| Storm VFX | 211 | 10452 | 0 | 0 | 45 | 20 | 4 |

No sampled model read past `bones.size()`; the real defect was SD index truncation above 255.

## Other differences found (file in Asana, do not fix here)
- Map positions are packed with a fixed 8192 extent (`skinned_mesh.ixx`); the editor uses floats. Clamp behaviour not checked.
- Same in both renderers, so not parity: HD UV animation, ribbons, KMTA unkeyed default, `dont_inherit_*` node flags.
