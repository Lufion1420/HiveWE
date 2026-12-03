#pragma once

#include <QString>

class QWidget;

/// --qa-map-instances <spec file> --qa-script-out <log> (needs --qa-offscreen): draws placed instances of models with the map's
/// renderer (RenderManager and SkinnedMesh) into a framebuffer of its own in the viewport's GL context. Nothing is added to the map
/// and nothing is saved. One command per spec line, fields split by ';' ('#' starts a comment); pictures go beside the log:
///   shot;<name.png>;<model .mdx>;<sequence index>;<ms>[;<count>;<ms step>;<yaw deg>;<pitch deg>]  instance i is posed at ms + i * step
///   bench;<model .mdx>;<count>;<frames>        median CPU time of queue_render + render, and with glFinish
///   viewport;<name.png>;<frames>               median time of a grabFramebuffer() of the map viewport
///   cycles;<model .mdx>;<n>                    n times: load the mesh, draw it, destroy it; private memory is logged
/// Ends the program: exit code 0 when every line ran without a load or GL error, 1 otherwise.
void run_map_instances_qa(QWidget& window, const QString& spec_file, const QString& log_file);
