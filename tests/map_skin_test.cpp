#define DOCTEST_CONFIG_USE_STD_HEADERS
#include <doctest/doctest.h>

import std;
import BinaryReader;
import BinaryWriter;
import EditorSkin;
import MDX;
import ModelCatalog;
import ModelFolder;
import SkeletalModelInstance;
import Utilities;
import <glm/glm.hpp>;

namespace fs = std::filesystem;

// Asana 1220963821845299 (map effects draw like in the Model Editor): the map renderer's skin packing.

namespace {
	/// A geoset of `vertices` vertices, all in matrix group 0.
	mdx::Geoset sd_geoset(const std::size_t vertices, const std::vector<std::uint32_t>& group) {
		mdx::Geoset geoset;
		geoset.vertices.resize(vertices, glm::vec3(0.f));
		geoset.vertex_groups.resize(vertices, 0);
		geoset.matrix_groups = { static_cast<std::uint32_t>(group.size()) };
		geoset.matrix_indices = group;
		return geoset;
	}

	mdx::Geoset hd_geoset(const std::vector<std::uint16_t>& entries) {
		mdx::Geoset geoset;
		geoset.vertices.resize(entries.size() / 8, glm::vec3(0.f));
		geoset.skin = entries;
		return geoset;
	}

	void check_on_node_zero(const editor_skin::MapSkin& packed, const std::size_t vertices) {
		CHECK(packed.problem.has_value());
		CHECK(packed.bone_count == 1);
		CHECK(packed.average);
		REQUIRE(packed.skin.size() == vertices);
		for (const editor_skin::VertexSkin& vertex : packed.skin) {
			CHECK(vertex.indices == std::array<std::uint16_t, 8> {});
			CHECK(vertex.weights == std::array<std::uint8_t, 8> { 1, 0, 0, 0, 0, 0, 0, 0 });
		}
	}
}

TEST_CASE("map skin: SD keeps 8 influences and node indices above 255") {
	// Ten nodes in the group: the first 8 are used, so 900 (the ninth) does not count.
	const auto packed = editor_skin::pack_for_map(sd_geoset(3, { 1, 2, 3, 4, 5, 600, 7, 8, 900, 10 }), 1000, "test");
	CHECK(!packed.problem);
	CHECK(packed.average);
	CHECK(packed.bone_count == 601);
	REQUIRE(packed.skin.size() == 3);
	CHECK(packed.skin[2].indices == std::array<std::uint16_t, 8> { 1, 2, 3, 4, 5, 600, 7, 8 });
	CHECK(packed.skin[2].weights == std::array<std::uint8_t, 8> { 1, 1, 1, 1, 1, 1, 1, 1 });
}

TEST_CASE("map skin: HD keeps indices above 255 and ignores influences without weight") {
	const auto packed = editor_skin::pack_for_map(hd_geoset({ 300, 2, 450, 0, 200, 55, 0, 0 }), 500, "test");
	CHECK(!packed.problem);
	CHECK(!packed.average);
	CHECK(packed.bone_count == 301);
	REQUIRE(packed.skin.size() == 1);
	CHECK(packed.skin[0].indices[0] == 300);
	CHECK(packed.skin[0].weights == std::array<std::uint8_t, 8> { 200, 55, 0, 0, 0, 0, 0, 0 });
}

TEST_CASE("map skin: a matrix group no vertex uses does not raise bone_count") {
	mdx::Geoset geoset = sd_geoset(2, { 1 });
	geoset.matrix_groups.push_back(1);
	geoset.matrix_indices.push_back(40);
	CHECK(editor_skin::pack_for_map(geoset, 50, "test").bone_count == 2);
}

TEST_CASE("map skin: a geoset without vertex groups follows node 0") {
	mdx::Geoset geoset;
	geoset.vertices.resize(3, glm::vec3(0.f));
	const auto packed = editor_skin::pack_for_map(geoset, 4, "test");
	CHECK(!packed.problem);
	CHECK(packed.bone_count == 1);
	REQUIRE(packed.skin.size() == 3);
	CHECK(packed.skin[1].weights[0] == 1);
}

TEST_CASE("map skin: damaged skinning falls back to node 0 without throwing") {
	{
		mdx::Geoset empty_group = sd_geoset(3, { 1 });
		empty_group.matrix_groups = { 0 };
		check_on_node_zero(editor_skin::pack_for_map(empty_group, 5, "test"), 3);
	}
	{
		check_on_node_zero(editor_skin::pack_for_map(sd_geoset(3, { 5 }), 5, "test"), 3);
	}
	{
		mdx::Geoset short_indices = sd_geoset(3, { 1 });
		short_indices.matrix_groups = { 0xFFFFFFFF };
		check_on_node_zero(editor_skin::pack_for_map(short_indices, 5, "test"), 3);
	}
	{
		mdx::Geoset group_out_of_range = sd_geoset(3, { 1 });
		group_out_of_range.vertex_groups[2] = 200;
		check_on_node_zero(editor_skin::pack_for_map(group_out_of_range, 5, "test"), 3);
	}
	{
		mdx::Geoset short_groups = sd_geoset(3, { 1 });
		short_groups.vertex_groups.resize(1);
		check_on_node_zero(editor_skin::pack_for_map(short_groups, 5, "test"), 3);
	}
	{
		check_on_node_zero(editor_skin::pack_for_map(hd_geoset({ 5, 0, 0, 0, 255, 0, 0, 0 }), 5, "test"), 1);
		check_on_node_zero(editor_skin::pack_for_map(hd_geoset({ 1, 0, 0, 0, 256, 0, 0, 0 }), 5, "test"), 1);
		mdx::Geoset short_skin = hd_geoset({ 1, 0, 0, 0, 255, 0, 0, 0 });
		short_skin.vertices.resize(2, glm::vec3(0.f));
		check_on_node_zero(editor_skin::pack_for_map(short_skin, 5, "test"), 2);
	}
	{
		check_on_node_zero(editor_skin::pack_for_map(sd_geoset(3, { 1 }), editor_skin::max_nodes + 1, "test"), 3);
		check_on_node_zero(editor_skin::pack_for_map(sd_geoset(3, { 0 }), 0, "test"), 3);
	}
}

TEST_CASE("map skin: an ordinary model needs no more matrices than its bones") {
	std::ifstream file(fs::path(MDL_FIXTURES_DIR) / "minimal_v800.mdl", std::ios::binary);
	const std::string text { std::istreambuf_iterator<char>(file), {} };
	auto parsed = mdx::MDX::from_mdl(text);
	REQUIRE(parsed.has_value());
	const mdx::MDX model = std::move(parsed.value());
	REQUIRE(!model.geosets.empty());
	for (const mdx::Geoset& geoset : model.geosets) {
		const auto packed = editor_skin::pack_for_map(geoset, skeleton_node_count(model), "minimal");
		CHECK(!packed.problem);
		CHECK(packed.bone_count >= 1);
		CHECK(packed.bone_count <= model.bones.size());
		CHECK(packed.skin.size() == geoset.vertices.size());
	}
}

namespace {
	mdx::MDX minimal_model() {
		std::ifstream file(fs::path(MDL_FIXTURES_DIR) / "minimal_v800.mdl", std::ios::binary);
		const std::string text { std::istreambuf_iterator<char>(file), {} };
		auto parsed = mdx::MDX::from_mdl(text);
		REQUIRE(parsed.has_value());
		return std::move(parsed.value());
	}

	/// `model` written as MDX and read back as the map reads a model file, with the load's validation.
	mdx::MDX reloaded(const mdx::MDX& model) {
		const BinaryWriter writer = model.to_mdx(800);
		BinaryReader reader(writer.buffer);
		return mdx::MDX(reader);
	}
}

TEST_CASE("map skin: a loaded model's empty or oversized matrix group falls back to node 0") {
	// Both ended the program in the old map packing (divide by zero, access violation).
	for (const std::vector<std::uint32_t>& groups : { std::vector<std::uint32_t> { 0 }, std::vector<std::uint32_t> { 0xFFFFFFFF, 1 } }) {
		mdx::MDX damaged = minimal_model();
		damaged.geosets[0].matrix_groups = groups;
		const mdx::MDX model = reloaded(damaged);
		REQUIRE(model.geosets[0].matrix_groups == groups);
		check_on_node_zero(editor_skin::pack_for_map(model.geosets[0], skeleton_node_count(model), "damaged"), 3);
	}
}

TEST_CASE("map skin: a vertex skinned to a helper needs more matrices than the model has bones") {
	mdx::MDX source = minimal_model();
	REQUIRE(!source.help_bones.empty());
	const int helper = source.help_bones[0].id;
	source.geosets[0].matrix_groups = { 1 };
	source.geosets[0].matrix_indices = { static_cast<std::uint32_t>(helper) };
	const mdx::MDX model = reloaded(source);
	REQUIRE(model.help_bones[0].id == helper);
	REQUIRE(static_cast<std::size_t>(helper) >= model.bones.size());
	const auto packed = editor_skin::pack_for_map(model.geosets[0], skeleton_node_count(model), "helper");
	CHECK(!packed.problem);
	CHECK(packed.bone_count == static_cast<std::size_t>(helper) + 1);
	CHECK(packed.bone_count > model.bones.size());
}

namespace {
	/// Reads every .mdx below `root` the way the map does (no render_problem) and counts what the new packing would change.
	void sweep_map_skins(const fs::path& root, const bool skip_underscore_folders) {
		const ModelFolderScan scan = scan_model_folder(root);
		std::size_t read = 0;
		std::size_t unreadable = 0;
		std::size_t geosets = 0;
		std::size_t fallback_geosets = 0;
		std::size_t fallback_models = 0;
		std::size_t above_bones = 0;
		std::size_t above_127 = 0;
		std::size_t above_255 = 0;
		std::size_t hd_above_255 = 0;
		std::size_t over_4_influences = 0;
		for (const ModelEntry& entry : scan.models) {
			if ((skip_underscore_folders && is_underscore_folder(entry.path.parent_path()))
				|| model_catalog_key(utf8_from_path(entry.path.extension())) != ".mdx") {
				continue;
			}
			std::ifstream file(root / entry.path, std::ios::binary);
			const std::vector<char> bytes { std::istreambuf_iterator<char>(file), {} };
			std::optional<mdx::MDX> model;
			try {
				BinaryReader reader(decltype(BinaryWriter::buffer)(bytes.begin(), bytes.end()));
				model.emplace(reader);
			} catch (const std::exception&) {
				++unreadable;
				continue;
			}
			++read;
			const std::size_t node_count = skeleton_node_count(*model);
			std::size_t bone_count = 1;
			bool fallback = false;
			bool hd_wide = false;
			bool wide_group = false;
			for (const mdx::Geoset& geoset : model->geosets) {
				if (geoset.lod != 0) {
					continue;
				}
				++geosets;
				const auto packed = editor_skin::pack_for_map(geoset, node_count, utf8_from_path(entry.path));
				bone_count = std::max(bone_count, packed.bone_count);
				if (packed.problem) {
					++fallback_geosets;
					fallback = true;
					continue;
				}
				hd_wide = hd_wide || (!packed.average && packed.bone_count > 256);
				for (const editor_skin::VertexSkin& vertex : packed.skin) {
					wide_group = wide_group || vertex.weights[4] != 0;
				}
			}
			fallback_models += fallback;
			if (bone_count > model->bones.size()) {
				++above_bones;
				MESSAGE(
					"above bones: " << utf8_from_path(entry.path) << " needs " << bone_count << " of " << node_count << " nodes, has "
									<< model->bones.size() << " bones"
				);
			}
			if (bone_count > 256) {
				MESSAGE("node index 256 or higher: " << utf8_from_path(entry.path) << " needs " << bone_count << " matrices");
			}
			above_127 += bone_count > 128;
			above_255 += bone_count > 256;
			hd_above_255 += hd_wide;
			over_4_influences += wide_group;
		}
		MESSAGE(
			"map skin sweep of " << utf8_from_path(root) << ": " << read << " models read, " << unreadable << " unreadable, " << geosets
								 << " LOD 0 geosets; fallback " << fallback_geosets << " geosets in " << fallback_models
								 << " models; bone_count above bones.size() " << above_bones << " models; node index 128 or higher "
								 << above_127 << ", 256 or higher " << above_255 << " (HD " << hd_above_255 << "); more than 4 influences "
								 << over_4_influences
		);
		CHECK(read > 0);
	}
}

// Optional sweep (prints counts): set HIVEWE_BROWSER_MODEL_DIR to a folder of models (read only).
TEST_CASE("map skin: sweep of HIVEWE_BROWSER_MODEL_DIR") {
#pragma warning(suppress : 4996) // getenv: read once on a single-threaded test.
	const char* root = std::getenv("HIVEWE_BROWSER_MODEL_DIR");
	if (root && *root) {
		sweep_map_skins(fs::path(root), false);
	}
}

// Optional sweep (prints counts): set HIVEWE_STORM_VFX_DIR to the Storm_VFX folder (read only; _ folders are left out).
TEST_CASE("map skin: sweep of HIVEWE_STORM_VFX_DIR") {
#pragma warning(suppress : 4996) // getenv: read once on a single-threaded test.
	const char* root = std::getenv("HIVEWE_STORM_VFX_DIR");
	if (root && *root) {
		sweep_map_skins(fs::path(root), true);
	}
}
