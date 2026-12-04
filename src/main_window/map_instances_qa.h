#pragma once

#include <QString>

class QWidget;

/// --qa-map-instances <spec file> --qa-script-out <log> (needs --qa-offscreen): draws placed instances of models with the map's
/// renderer (RenderManager and SkinnedMesh), into a framebuffer of its own in the viewport's GL context except where noted. Nothing is
/// saved, and only `particles` adds to the open map (in memory, removed again). One command per spec line, fields split by ';' ('#' starts a comment); pictures go beside the log:
///   shot;<name.png>;<model .mdx>;<sequence index>;<ms>[;<count>;<ms step>;<yaw deg>;<pitch deg>]  instance i is posed at ms + i * step
///   bench;<model .mdx>;<count>;<frames>        median CPU time of queue_render + render, and with glFinish
///   skin;<model .mdx>                          reads the model and logs node slots, bones, the bone_count its skinning needs
///     (editor_skin::pack_for_map), the most influences of a vertex and the LOD 0 geosets that would fall back to node 0
///   pick;<name.png>;<model .mdx>;<sequence index>;<ms>[;<yaw deg>;<pitch deg>]   draws one instance's geosets on magenta
///     (<name>-drawn.png) and with the picking shader (<name>.png), and logs the covered pixels of both. Fails unless the pixels in
///     both are above 95 percent of the pixels in either (meant for an opaque model: picking ignores textures and blending)
///   viewport;<name.png>;<frames>               median time of a grabFramebuffer() of the map viewport
///   cycles;<model .mdx>;<n>                    n times: load the mesh, draw it, destroy it; private memory is logged
///   facing;<model .mdx>;<sequence index>;<ms>;<yaw deg>;<pitch deg>   poses one instance, placed as an object turned by 37 degrees,
///     and logs how many camera-facing nodes were checked and their minimum SkeletalModelInstance::billboard_facing against the camera.
///     Fails below 0.999 or with no node checked
///   particles;<name>;<count>;<ms1>;<ms2>;[<kind>=]<model .mdx>[;...]   puts each model on the open map, side by side, and captures the
///     map view before and ms1 and ms2 after (<name>-before.png, -t1.png, -t2.png). Kinds: destructible (default; `count` placed
///     LTlt records with the model), unit (`count` placed units), selected (`count` selected doodads with their selection circle),
///     unitbrush and doodadbrush (the brush preview; at most one of the two per line, and not with selected). Fails unless placed
///     particles live (not asked of a line with a brush) and the picture changes both times by more than twice what it changes without
///     the objects; also logs the median frame time with and without the placed objects
/// Ends the program: exit code 0 when every line ran without a failure or GL error, 1 otherwise.
void run_map_instances_qa(QWidget& window, const QString& spec_file, const QString& log_file);
