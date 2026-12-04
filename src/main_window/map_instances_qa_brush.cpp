// The brushes of the --qa-map-instances hook, see map_instances_qa_brush.h.

// The order of glwidget.cpp: the brush headers come first.
#include "brush/doodad_brush.h"
#include "brush/unit_brush.h"
#include "map_instances_qa_brush.h"

import std;
import MapGlobal;
import ResourceManager;
import SkinnedMesh;

namespace {
	std::shared_ptr<SkinnedMesh> preview_mesh(const std::string& model_path) {
		auto mesh = resource_manager.load<SkinnedMesh>(model_path, "", std::nullopt);
		if (!mesh) {
			throw std::runtime_error(mesh.error());
		}
		return *mesh;
	}
}

struct QaMapBrush::State {
	Brush* saved = nullptr;
	std::unique_ptr<UnitBrush> unit;
	std::unique_ptr<DoodadBrush> doodad;
};

QaMapBrush::QaMapBrush(): state(std::make_unique<State>()) {
	state->saved = map->brush;
	map->brush = nullptr;
}

QaMapBrush::~QaMapBrush() {
	map->brush = state->saved;
}

void QaMapBrush::unit_preview(const std::string& model_path) {
	clear();
	state->unit = std::make_unique<UnitBrush>();
	state->unit->set_unit("hfoo");
	state->unit->qa_set_preview_mesh(preview_mesh(model_path));
	map->brush = state->unit.get();
}

void QaMapBrush::doodad_preview(const std::string& doodad_id, const std::string& model_path) {
	clear();
	state->doodad = std::make_unique<DoodadBrush>();
	state->doodad->random_variation = false;
	state->doodad->random_rotation = false;
	state->doodad->random_scale = false;
	state->doodad->set_doodad(doodad_id);
	state->doodad->qa_set_preview_mesh(preview_mesh(model_path));
	map->brush = state->doodad.get();
}

void QaMapBrush::select(const std::vector<std::size_t>& doodad_indices) {
	clear();
	state->doodad = std::make_unique<DoodadBrush>();
	state->doodad->switch_mode();
	for (const std::size_t i : doodad_indices) {
		state->doodad->selections.insert(&map->doodads.doodads[i]);
	}
	map->brush = state->doodad.get();
}

void QaMapBrush::clear() {
	map->brush = nullptr;
	state->unit.reset();
	state->doodad.reset();
}
