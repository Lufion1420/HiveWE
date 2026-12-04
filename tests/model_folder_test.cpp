#define DOCTEST_CONFIG_USE_STD_HEADERS
#include <doctest/doctest.h>
#include <zlib.h>

import std;
import BinaryReader;
import BinaryWriter;
import no_init_allocator;
import types;
import MDX;
import ModelCatalog;
import ModelFolder;
import SkeletalModelInstance;
import Utilities;
import <glm/glm.hpp>;
import <glm/gtc/quaternion.hpp>;

#include "wmpack_builder.h"

namespace fs = std::filesystem;

// Asana 1220964773977292: the Folder source of the Model Browser.

namespace {
	struct ScratchFolder {
		fs::path root = fs::temp_directory_path() / "hivewe_model_folder_test";

		ScratchFolder() {
			std::error_code ec;
			fs::remove_all(root, ec);
			for (const char* file : { "fire/FI105/Fireball.mdx", "fire/smoke.MDL", "fire/FI105/glow.blp", "_build/old.mdx",
				"water/_backups/wave.mdx", "water/Wave.mdx", "top.mdx" }) {
				const fs::path path = root / file;
				fs::create_directories(path.parent_path());
				std::ofstream(path, std::ios::binary) << "x";
			}
			fs::create_directories(root / "empty");
		}
		~ScratchFolder() {
			std::error_code ec;
			fs::remove_all(root, ec);
		}
		ScratchFolder(const ScratchFolder&) = delete;
		ScratchFolder& operator=(const ScratchFolder&) = delete;
	};

	std::vector<std::string> listed(const ModelFolderScan& scan, const std::vector<std::size_t>& indices) {
		std::vector<std::string> names;
		for (const std::size_t i : indices) {
			names.push_back(utf8_from_path(scan.models[i].path));
		}
		return names;
	}
}

TEST_CASE("model folder: the walk lists folders and model files, relative and sorted without regard to case") {
	const ScratchFolder scratch;
	std::atomic<std::size_t> found = 0;
	const ModelFolderScan scan = scan_model_folder(scratch.root, nullptr, &found);

	CHECK(scan.error.empty());
	CHECK(found == 6);
	std::vector<std::string> folders;
	for (const fs::path& folder : scan.folders) {
		folders.push_back(utf8_from_path(folder));
	}
	CHECK(folders == std::vector<std::string> { "_build", "empty", "fire", "fire/FI105", "water", "water/_backups" });
	std::vector<std::size_t> all(scan.models.size());
	std::iota(all.begin(), all.end(), std::size_t { 0 });
	CHECK(listed(scan, all)
		== std::vector<std::string> { "_build/old.mdx", "fire/FI105/Fireball.mdx", "fire/smoke.MDL", "top.mdx", "water/_backups/wave.mdx",
			"water/Wave.mdx" });
}

TEST_CASE("model folder: counts include subfolders and leave out _ folders unless asked for") {
	const ScratchFolder scratch;
	const ModelFolderScan scan = scan_model_folder(scratch.root);

	auto hidden = folder_model_counts(scan, false);
	CHECK(hidden[""] == 4);
	CHECK(hidden["fire"] == 2);
	CHECK(hidden["water"] == 1);
	CHECK(!hidden.contains("_build"));
	CHECK(!hidden.contains("empty"));

	auto shown = folder_model_counts(scan, true);
	CHECK(shown[""] == 6);
	CHECK(shown["water"] == 2);
	CHECK(shown["_build"] == 1);
}

TEST_CASE("model folder: filtering by folder, subfolders, _ folders and search") {
	const ScratchFolder scratch;
	const ModelFolderScan scan = scan_model_folder(scratch.root);
	const auto filtered = [&](const fs::path& folder, const bool subfolders, const bool underscore, const std::string_view query) {
		return listed(scan, filter_folder_models(scan.models, folder, subfolders, underscore, query));
	};

	CHECK(filtered("fire", true, false, "") == std::vector<std::string> { "fire/FI105/Fireball.mdx", "fire/smoke.MDL" });
	CHECK(filtered("fire", false, false, "") == std::vector<std::string> { "fire/smoke.MDL" });
	CHECK(filtered("", false, false, "") == std::vector<std::string> { "top.mdx" });
	CHECK(filtered("water", true, false, "") == std::vector<std::string> { "water/Wave.mdx" });
	CHECK(filtered("water", true, true, "wave").size() == 2);
	CHECK(filtered("", true, false, "FIREBALL") == std::vector<std::string> { "fire/FI105/Fireball.mdx" });
	CHECK(filtered("water", true, false, "fireball").empty());
}

// Effect packs in a folder the user picked: one row for each model of a pack.
TEST_CASE("model folder: a walk that lists packs has a row for each model of each readable pack") {
	const fs::path root = fs::temp_directory_path() / "hivewe_model_folder_pack_test";
	const fs::path fixtures = fs::path(WMPACK_FIXTURES_DIR);
	std::error_code ec;
	fs::remove_all(root, ec);
	const auto copy = [&](const char* fixture, const char* to) {
		fs::create_directories((root / to).parent_path());
		fs::copy_file(fixtures / fixture, root / to);
	};
	copy("full.wmpack", "fire/Full.WmPack");
	copy("full.wmpack", "fire/_old/hidden.wmpack");
	copy("full.wmpack", "_build/built.wmpack");
	copy("bad_magic.wmpack", "fire/refused.wmpack");
	// Nothing reaches a pack below a folder named like one: a path is split at the first such part.
	copy("full.wmpack", "y.wmpack/unreachable.wmpack");
	fs::create_directories(root / "fire");
	std::ofstream(root / "fire" / "loose.mdx", std::ios::binary) << "x";
	std::ofstream(root / "y.wmpack" / "Shot.mdx", std::ios::binary) << "x";

	std::atomic<std::size_t> found = 0;
	const ModelFolderScan scan = scan_model_folder(root, nullptr, &found, true);
	CHECK(scan.error.empty());
	CHECK(found == 5);
	std::vector<std::string> paths;
	std::vector<std::string> packs;
	std::vector<std::string> listed_folders;
	for (const ModelEntry& entry : scan.models) {
		paths.push_back(utf8_from_path(entry.path));
		packs.push_back(utf8_from_path(entry.pack));
		listed_folders.push_back(utf8_from_path(listing_folder(entry)));
	}
	CHECK(paths
		== std::vector<std::string> { "_build/built.wmpack/Shot.mdx", "fire/_old/hidden.wmpack/Shot.mdx", "fire/Full.WmPack/Shot.mdx",
			"fire/loose.mdx", "y.wmpack/Shot.mdx" });
	CHECK(packs
		== std::vector<std::string> { "_build/built.wmpack", "fire/_old/hidden.wmpack", "fire/Full.WmPack", "", "" });
	CHECK(listed_folders == std::vector<std::string> { "_build", "fire/_old", "fire", "fire", "y.wmpack" });
	// No folder row stands for a pack.
	std::vector<std::string> folders;
	for (const fs::path& folder : scan.folders) {
		folders.push_back(utf8_from_path(folder));
	}
	CHECK(folders == std::vector<std::string> { "_build", "fire", "fire/_old", "y.wmpack" });

	auto counts = folder_model_counts(scan, false);
	CHECK(counts[""] == 3);
	CHECK(counts["fire"] == 2);
	CHECK(counts["y.wmpack"] == 1);
	CHECK(!counts.contains("fire/Full.WmPack"));
	CHECK(!counts.contains("_build"));
	CHECK(folder_model_counts(scan, true)[""] == 5);

	const auto filtered = [&](const fs::path& folder, const bool subfolders, const bool underscore, const std::string_view query) {
		return listed(scan, filter_folder_models(scan.models, folder, subfolders, underscore, query));
	};
	CHECK(filtered("fire", false, false, "") == std::vector<std::string> { "fire/Full.WmPack/Shot.mdx", "fire/loose.mdx" });
	CHECK(filtered("fire", true, true, "wmpack")
		== std::vector<std::string> { "fire/_old/hidden.wmpack/Shot.mdx", "fire/Full.WmPack/Shot.mdx" });

	// The row's path is one the loader takes.
	const auto loaded = load_browser_model(root / scan.models[2].path);
	CHECK_MESSAGE(loaded.has_value(), (loaded ? std::string() : loaded.error()));

	// Without the flag no pack is listed.
	found = 0;
	const ModelFolderScan plain = scan_model_folder(root, nullptr, &found);
	CHECK(found == 2);
	REQUIRE(plain.models.size() == 2);
	CHECK(utf8_from_path(plain.models[0].path) == "fire/loose.mdx");
	CHECK(plain.models[0].pack.empty());

	fs::remove_all(root, ec);
}

TEST_CASE("model folder: pack rows are named after pack and entry, found by search, and a damaged pack gets none") {
	const fs::path root = fs::temp_directory_path() / "hivewe_model_folder_pack_rows_test";
	const fs::path fixtures = fs::path(WMPACK_FIXTURES_DIR);
	std::error_code ec;
	fs::remove_all(root, ec);
	fs::create_directories(root / "sub");
	fs::copy_file(fixtures / "full.wmpack", root / "sub" / "One.wmpack");
	fs::copy_file(fixtures / "full.wmpack", root / "Two.wmpack");
	std::ofstream(root / "loose.mdx", std::ios::binary) << "x";
	// Damaged: refused by the tables, cut short, not a pack at all, empty.
	for (const char* refused : { "bad_magic", "encrypted_opaque", "truncated", "newer_major" }) {
		fs::copy_file(fixtures / (std::string(refused) + ".wmpack"), root / (std::string(refused) + ".wmpack"));
	}
	fs::copy_file(fixtures / "full.wmpack", root / "cut.wmpack");
	fs::resize_file(root / "cut.wmpack", fs::file_size(root / "cut.wmpack") / 2);
	std::ofstream(root / "text.wmpack", std::ios::binary) << "not a pack";
	std::ofstream(root / "empty.wmpack", std::ios::binary);

	const ModelFolderScan scan = scan_model_folder(root, nullptr, nullptr, true);
	CHECK(scan.error.empty());
	std::vector<std::string> names;
	for (const ModelEntry& entry : scan.models) {
		names.push_back(utf8_from_path(listing_name(entry)));
	}
	CHECK(names == std::vector<std::string> { "loose.mdx", "One.wmpack/Shot.mdx", "Two.wmpack/Shot.mdx" });

	const auto found = [&](const std::string_view query) {
		return listed(scan, filter_folder_models(scan.models, "", true, false, query));
	};
	CHECK(found("shot") == std::vector<std::string> { "sub/One.wmpack/Shot.mdx", "Two.wmpack/Shot.mdx" });
	CHECK(found("two.wmpack shot") == std::vector<std::string> { "Two.wmpack/Shot.mdx" });
	CHECK(found("sub shot") == std::vector<std::string> { "sub/One.wmpack/Shot.mdx" });
	CHECK(found("refused").empty());

	// An entry below a folder inside the pack keeps that folder in its name, so equal file names stay apart.
	const ModelEntry nested { fs::path("sub/Deep.wmpack") / "a/Shot.mdx", ModelCategory::Map, fs::path("sub/Deep.wmpack") };
	CHECK(utf8_from_path(listing_name(nested)) == "Deep.wmpack/a/Shot.mdx");
	CHECK(utf8_from_path(listing_folder(nested)) == "sub");

	fs::remove_all(root, ec);
}

TEST_CASE("model folder: the thumbnail stamp of a pack entry follows the pack file, a loose model keeps its own") {
	const fs::path root = fs::temp_directory_path() / "hivewe_model_folder_stamp_test";
	const fs::path fixtures = fs::path(WMPACK_FIXTURES_DIR);
	std::error_code ec;
	fs::remove_all(root, ec);
	fs::create_directories(root / "folder.wmpack");
	const fs::path pack = root / "shot.wmpack";
	fs::copy_file(fixtures / "full.wmpack", pack);
	std::ofstream(root / "loose.mdx", std::ios::binary) << "x";
	std::ofstream(root / "folder.wmpack" / "Shot.mdx", std::ios::binary) << "x";

	const auto time_of = [](const fs::path& file) { return std::to_string(fs::last_write_time(file).time_since_epoch().count()); };

	const auto first = model_file_stamp(pack / "Shot.mdx", {});
	REQUIRE(first.has_value());
	CHECK(*first == std::to_string(fs::file_size(pack)) + "-" + time_of(pack));
	// An absolute pack path does not depend on the open map.
	CHECK(model_file_stamp(pack / "Shot.mdx", root / "map") == first);

	// Repacked at the same size: the time changes the stamp.
	fs::last_write_time(pack, fs::last_write_time(pack) + std::chrono::seconds(5));
	const auto touched = model_file_stamp(pack / "Shot.mdx", {});
	REQUIRE(touched.has_value());
	CHECK(touched != first);

	// Repacked at the same time: the size changes the stamp.
	const auto kept = fs::last_write_time(pack);
	std::ofstream(pack, std::ios::binary | std::ios::app) << "more";
	fs::last_write_time(pack, kept);
	const auto grown = model_file_stamp(pack / "Shot.mdx", {});
	REQUIRE(grown.has_value());
	CHECK(grown != touched);

	// Files keep the stamp they had: their modification time, below the map folder for a relative path.
	CHECK(model_file_stamp(root / "loose.mdx", {}) == time_of(root / "loose.mdx"));
	CHECK(model_file_stamp("loose.mdx", root) == time_of(root / "loose.mdx"));
	CHECK(model_file_stamp(root / "folder.wmpack" / "Shot.mdx", {}) == time_of(root / "folder.wmpack" / "Shot.mdx"));

	// Nothing on disk: no stamp.
	CHECK(!model_file_stamp(root / "gone.mdx", {}).has_value());
	CHECK(!model_file_stamp(root / "gone.wmpack" / "Shot.mdx", {}).has_value());
	CHECK(!model_file_stamp(pack, {}).value_or("").contains('-')); // a bare pack path names no entry: the file's own time
	CHECK(!model_file_stamp("units/footman.mdx", root).has_value());

	fs::remove_all(root, ec);
}

TEST_CASE("model folder: a cancelled walk and a missing folder say so, an unreadable model is an error") {
	const ScratchFolder scratch;
	const std::atomic<bool> cancel = true;
	CHECK(scan_model_folder(scratch.root, &cancel).error == "cancelled");
	CHECK(!scan_model_folder(scratch.root / "nowhere").error.empty());

	CHECK(!load_model_from_disk(scratch.root / "missing.mdx").has_value());
	CHECK(load_model_from_disk(scratch.root / "fire" / "FI105" / "glow.blp").error() == "Unsupported file type");
}

namespace {
	void write_bytes(const fs::path& path, const std::span<const std::uint8_t> bytes) {
		std::ofstream(path, std::ios::binary | std::ios::trunc).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
	}

	/// Loads `bytes` as a file named `name`; returns whether it was read. Must never throw.
	bool loads(const fs::path& folder, const std::string& name, const std::span<const std::uint8_t> bytes) {
		const fs::path path = folder / name;
		write_bytes(path, bytes);
		bool read = false;
		CHECK_NOTHROW(read = load_model_from_disk(path).has_value());
		return read;
	}

	/// What the preview and the thumbnails do with an accepted model besides the GL upload: build the skeleton and play every sequence
	/// (at most 4) for a second. A model render_problem lets through must survive this.
	void play_skeleton(const std::shared_ptr<mdx::MDX>& model) {
		SkeletalModelInstance skeleton(model);
		skeleton.update_location(glm::vec3(0.f), glm::quat(1.f, 0.f, 0.f, 0.f), glm::vec3(1.f));
		for (int sequence = 0; sequence < static_cast<int>(std::min<std::size_t>(model->sequences.size(), 4)); ++sequence) {
			skeleton.set_sequence(sequence);
			for (int step = 0; step < 5; ++step) {
				skeleton.update(0.25);
			}
		}
	}

	/// Parses `bytes` as MDX in memory (the loader's own parse and check), and every 32nd call also through the browser's loader from disk.
	bool parses(const fs::path& folder, const std::span<const std::uint8_t> bytes) {
		static std::size_t calls = 0;
		bool read = false;
		try {
			BinaryReader reader(std::vector<u8, default_init_allocator<u8>>(bytes.begin(), bytes.end()));
			const auto model = parse_drawable_mdx(reader);
			read = model.has_value();
			if (read) {
				play_skeleton(model.value());
			}
		} catch (const std::exception&) {
			read = false; // what load_model_from_disk turns into the unreadable state
		}
		if (calls++ % 32 == 0) {
			CHECK(loads(folder, "sample.mdx", bytes) == read);
		}
		return read;
	}
}

// The browser hands every .mdx and .mdl of a folder to the readers: damaged files must come back as an error (the unreadable state).
TEST_CASE("model folder: cut short and damaged MDX files are errors, never a crash or a hang") {
	const ScratchFolder scratch;
	const auto started = std::chrono::steady_clock::now();
	std::size_t refused = 0;
	for (const char* fixture : { "minimal_v800.mdl", "minimal_v900.mdl", "minimal_v1000.mdl" }) {
		CAPTURE(fixture);
		const std::string mdl = read_text_file(fs::path(MDL_FIXTURES_DIR) / fixture);
		auto parsed = mdx::MDX::from_mdl(mdl);
		REQUIRE(parsed.has_value());
		const auto buffer = parsed.value().to_mdx(parsed.value().version).buffer;
		const std::vector<std::uint8_t> good(buffer.begin(), buffer.end());
		REQUIRE(loads(scratch.root, "good.mdx", good));

		// Every length short of the whole file.
		for (std::size_t length = 0; length < good.size(); ++length) {
			CAPTURE(length);
			refused += !parses(scratch.root, std::span(good).first(length));
		}
		// Every byte flipped, and every aligned dword set to a huge count.
		std::vector<std::uint8_t> damaged = good;
		for (std::size_t i = 0; i < good.size(); ++i) {
			CAPTURE(i);
			damaged[i] = static_cast<std::uint8_t>(good[i] ^ 0xFF);
			refused += !parses(scratch.root, damaged);
			damaged[i] = good[i];
		}
		for (std::size_t i = 0; i + 4 <= good.size(); i += 4) {
			CAPTURE(i);
			std::fill_n(damaged.begin() + static_cast<std::ptrdiff_t>(i), 4, std::uint8_t { 0xFF });
			refused += !parses(scratch.root, damaged);
			std::copy_n(good.begin() + static_cast<std::ptrdiff_t>(i), 4, damaged.begin() + static_cast<std::ptrdiff_t>(i));
		}
	}
	CHECK(refused > 0);
	// A hang would stop the test run; a slow reader (huge forged counts) shows up here.
	CHECK(std::chrono::steady_clock::now() - started < std::chrono::seconds(90));
}

TEST_CASE("model folder: cut short MDL files are errors, never a crash") {
	const ScratchFolder scratch;
	std::size_t refused = 0;
	for (const char* fixture : { "minimal_v800.mdl", "minimal_v900.mdl", "minimal_v1000.mdl" }) {
		CAPTURE(fixture);
		const std::string mdl = read_text_file(fs::path(MDL_FIXTURES_DIR) / fixture);
		// Every length in memory (a cut inside a block used to read past the last token), every 64th through the browser's loader.
		for (std::size_t length = 0; length < mdl.size(); ++length) {
			CAPTURE(length);
			bool read = false;
			CHECK_NOTHROW([&] {
				auto parsed = mdx::MDX::from_mdl(std::string_view(mdl).substr(0, length));
				read = parsed.has_value() && !parsed.value().render_problem();
				if (read) {
					play_skeleton(std::make_shared<mdx::MDX>(std::move(parsed.value())));
				}
			}());
			refused += !read;
			if (length % 64 == 0) {
				const auto* text = reinterpret_cast<const std::uint8_t*>(mdl.data());
				CHECK(loads(scratch.root, "cut.mdl", std::span(text, length)) == read);
			}
		}
	}
	CHECK(refused > 0);
}

namespace {
	mdx::MDX minimal_model(const char* fixture = "minimal_v800.mdl") {
		auto parsed = mdx::MDX::from_mdl(read_text_file(fs::path(MDL_FIXTURES_DIR) / fixture));
		REQUIRE(parsed.has_value());
		return std::move(parsed.value());
	}
}

// QA crashes (2026-11-28): listing or selecting damaged files reached EditableMesh and SkeletalModelInstance, which read past their
// arrays. Every index and size those read is checked before a model is drawn.
TEST_CASE("model folder: render_problem refuses what the mesh and skeleton would read past, and passes the fixtures") {
	for (const char* fixture : { "minimal_v800.mdl", "minimal_v900.mdl", "minimal_v1000.mdl" }) {
		CAPTURE(fixture);
		const auto model = std::make_shared<mdx::MDX>(minimal_model(fixture));
		CHECK(!model->render_problem());
		play_skeleton(model);
	}

	const std::vector<std::pair<std::string, std::function<void(mdx::MDX&)>>> damages {
		{ "no UV set", [](mdx::MDX& m) { m.geosets[0].uv_sets.clear(); } },
		{ "fewer UVs than vertices", [](mdx::MDX& m) { m.geosets[0].uv_sets[0].pop_back(); } },
		{ "fewer normals than vertices", [](mdx::MDX& m) { m.geosets[0].normals.pop_back(); } },
		{ "fewer tangents than vertices", [](mdx::MDX& m) { m.geosets[0].tangents.assign(1, glm::vec4(0.f)); } },
		{ "a face past the vertices", [](mdx::MDX& m) { m.geosets[0].faces[2] = 3; } },
		{ "fewer vertex groups than vertices", [](mdx::MDX& m) { m.geosets[0].vertex_groups.pop_back(); } },
		{ "a vertex group past the matrix groups", [](mdx::MDX& m) { m.geosets[0].vertex_groups[1] = 1; } },
		{ "no matrix groups", [](mdx::MDX& m) { m.geosets[0].matrix_groups.clear(); } },
		{ "an empty matrix group", [](mdx::MDX& m) { m.geosets[0].matrix_groups[0] = 0; } },
		{ "matrix groups past the indices", [](mdx::MDX& m) { m.geosets[0].matrix_groups[0] = 2; } },
		{ "skin of the wrong size", [](mdx::MDX& m) { m.geosets[0].skin.assign(8, 0); } },
		{ "an unknown replaceable id", [](mdx::MDX& m) { m.textures[0].replaceable_id = 7; } },
		{ "a negative node id", [](mdx::MDX& m) { m.bones[0].node.id = -5; } },
		{ "a node id past the nodes", [](mdx::MDX& m) { m.help_bones[0].id = 2000000000; } },
		{ "two nodes with one id", [](mdx::MDX& m) { m.help_bones[0].id = m.bones[0].node.id; } },
		{ "a parent past the nodes", [](mdx::MDX& m) { m.help_bones[0].parent_id = 1999999999; } },
		{ "a negative parent", [](mdx::MDX& m) { m.help_bones[0].parent_id = -7; } },
		{ "fewer pivots than nodes", [](mdx::MDX& m) { m.pivots.pop_back(); } },
		{ "a global sequence past the list", [](mdx::MDX& m) { m.bones[0].node.KGTR.global_sequence_ID = 5; } },
		{ "a track id past the tracks", [](mdx::MDX& m) { m.bones[0].node.KGTR.id = m.unique_tracks; } },
		{ "layer alpha and geoset animation tracks without sequences", [](mdx::MDX& m) { m.sequences.clear(); } },
		{ "a damaged LOD 0 geoset next to a LOD 1 one", [](mdx::MDX& m) {
			 m.geosets.push_back(m.geosets[0]);
			 m.geosets[1].lod = 1;
			 m.geosets[0].faces[2] = 3;
		 } },
		{ "a particle pool too large", [](mdx::MDX& m) {
			 m.emitters2[0].emission_rate = 1e9f;
			 m.emitters2[0].life_span = 10.f;
		 } },
	};
	const mdx::MDX good = minimal_model();
	for (const auto& [name, damage] : damages) {
		CAPTURE(name);
		mdx::MDX damaged = good;
		damage(damaged);
		const auto problem = damaged.render_problem();
		CHECK(problem.has_value());
		MESSAGE(name << ": " << problem.value_or("none"));
	}

	// Through the loader from bytes: validate() does not mend a face past the vertices, so the file comes back as an error.
	const ScratchFolder scratch;
	mdx::MDX damaged = good;
	damaged.geosets[0].faces[2] = 9;
	const auto buffer = damaged.to_mdx(damaged.version).buffer;
	const fs::path path = scratch.root / "face.mdx";
	write_bytes(path, std::vector<std::uint8_t>(buffer.begin(), buffer.end()));
	const auto loaded = load_model_from_disk(path);
	REQUIRE(!loaded.has_value());
	CHECK(loaded.error().contains("damaged"));
}

// Review (2026-11-28): only the tracks EditableMesh::layer_state samples whatever the sequence (geoset animation colour and alpha, layer
// alpha) need a sequence; node and emitter tracks are sampled in SkeletalModelInstance::update, which returns early without one.
TEST_CASE("model folder: a model without sequences whose node and emitter tracks are animated is drawn and played") {
	auto model = std::make_shared<mdx::MDX>(minimal_model());
	model->sequences.clear();
	for (mdx::GeosetAnimation& animation : model->animations) {
		animation.KGAC = {};
		animation.KGAO = {};
	}
	for (mdx::Material& material : model->materials) {
		for (mdx::Layer& layer : material.layers) {
			layer.KMTA = {};
		}
	}
	REQUIRE(model->bones[0].node.KGTR.id != -1); // the fixture's bone keeps its translation track
	CHECK(!model->render_problem());

	// What the Model Editor view does each frame: pick a preview sequence (none), update, and sample what layer_state samples.
	SkeletalModelInstance skeleton(model);
	SkeletalModelInstance::pick_preview_sequence(skeleton, *model);
	skeleton.update_location(glm::vec3(0.f), glm::quat(1.f, 0.f, 0.f, 0.f), glm::vec3(1.f));
	for (int step = 0; step < 5; ++step) {
		skeleton.update(0.25, false, step == 0);
		for (const mdx::GeosetAnimation& animation : model->animations) {
			CHECK(skeleton.get_geoset_animation_visiblity(animation) == doctest::Approx(animation.alpha));
			(void)skeleton.get_geoset_animation_color(animation);
		}
		for (const mdx::Material& material : model->materials) {
			for (const mdx::Layer& layer : material.layers) {
				CHECK(skeleton.get_layer_visiblity(layer) == doctest::Approx(layer.alpha));
			}
		}
	}
	play_skeleton(model);
}

// Review (2026-11-28): EditableMesh uploads only LOD 0 geosets, so a damaged geoset of another LOD is never read.
TEST_CASE("model folder: render_problem ignores geosets that are not LOD 0") {
	mdx::MDX model = minimal_model();
	model.geosets.push_back(model.geosets[0]);
	model.geosets[1].lod = 1;
	model.geosets[1].faces[2] = 9;
	model.geosets[1].uv_sets.clear();
	CHECK(!model.render_problem());
}

// QA: a text file renamed .mdx showed an empty model (MDX::load returns quietly on a wrong magic number).
TEST_CASE("model folder: a file that is not MDX is an error, not an empty model") {
	const ScratchFolder scratch;
	const std::string text = "this is not a model";
	CHECK(!loads(scratch.root, "text.mdx", std::span(reinterpret_cast<const std::uint8_t*>(text.data()), text.size())));
	CHECK(!loads(scratch.root, "empty.mdx", {}));
	CHECK(load_model_from_disk(scratch.root / "text.mdx").error() == "This is not an MDX file.");
}

// QA: a /* */ comment made the tokenizer push empty tokens forever (4.4 GB in 3 s), and a forged count reserved 50 GB.
TEST_CASE("model folder: MDL block comments are skipped and forged counts reserve nothing they cannot hold") {
	const auto started = std::chrono::steady_clock::now();
	const std::string commented = "/* made by a tool */ Version { FormatVersion 800, } /* two\nlines */ Model \"m\" { BlendTime 150, }";
	auto parsed = mdx::MDX::from_mdl(commented);
	REQUIRE(parsed.has_value());
	CHECK(parsed.value().version == 800);
	CHECK(parsed.value().blend_time == 150);

	auto unterminated = mdx::MDX::from_mdl("Version { FormatVersion 800, } /* never closed");
	REQUIRE(!unterminated.has_value());
	CHECK(unterminated.error().contains("Unterminated comment"));

	for (const char* forged : {
			 "Version { FormatVersion 800, } Model \"m\" { } Geoset { Vertices 4294967295 { } }",
			 "Version { FormatVersion 800, } Model \"m\" { } Geoset { Normals 4294967295 { } }",
			 "Version { FormatVersion 800, } Model \"m\" { } Geoset { TVertices 4294967295 { } }",
			 "Version { FormatVersion 800, } Model \"m\" { } Geoset { Tangents 4294967295 { } }",
			 "Version { FormatVersion 1000, } Model \"m\" { } Geoset { SkinWeights 536870912 { } }",
			 "Version { FormatVersion 800, } Model \"m\" { } Bone \"a\" { ObjectId 0, Translation 4294967295 { Linear, 0: {0,0,0}, } }",
			 "Version { FormatVersion 800, } Model \"m\" { } BindPose { Matrices 4294967295 { } }",
			 "Version { FormatVersion 800, } Model \"m\" { } PivotPoints 4294967295 { ",
		 }) {
		const std::string text = forged;
		CAPTURE(text);
		bool read = true;
		CHECK_NOTHROW(read = mdx::MDX::from_mdl(text).has_value());
		CHECK(!read);
	}
	// The face count is only a size hint: the listed faces are read, without reserving room for 4294967295 of them.
	bool faces_read = false;
	CHECK_NOTHROW(faces_read = mdx::MDX::from_mdl("Version { FormatVersion 800, } Model \"m\" { } Geoset { Faces 1 4294967295 { Triangles { } } }")
							.has_value());
	CHECK(faces_read);
	CHECK(std::chrono::steady_clock::now() - started < std::chrono::seconds(10));
}

// Filed one-liner: BPOS read count * 12 in 32 bits, so 0x15555556 wrapped to 8 floats and passed the bounds check.
TEST_CASE("model folder: a forged bind pose count is refused, not wrapped") {
	BinaryWriter writer;
	writer.write_string("MDLX");
	writer.write_string("BPOS");
	writer.write<std::uint32_t>(36);
	writer.write<std::uint32_t>(0x15555556);
	for (int i = 0; i < 8; ++i) {
		writer.write<float>(0.f);
	}
	BinaryReader reader(std::vector<u8, default_init_allocator<u8>>(writer.buffer.begin(), writer.buffer.end()));
	CHECK_THROWS_AS(mdx::MDX { reader }, std::out_of_range);
}

// .wmpack 1.1 (Asana 1221176080680463): MDXR model entries are read by their own VERS, like a loose file.
TEST_CASE("model folder: the MDXR test packs load through the loader with their own version") {
	const fs::path fixtures = fs::path(WMPACK_FIXTURES_DIR);
	const std::vector<std::pair<const char*, std::uint32_t>> packs { { "mdxr_model.wmpack", 1000 }, { "mdxr_payload_v800.wmpack", 800 } };
	for (const auto& [pack, version] : packs) {
		CAPTURE(pack);
		const auto loaded = load_model_from_disk(fixtures / pack / "Shot.mdx");
		REQUIRE_MESSAGE(loaded.has_value(), (loaded ? std::string() : loaded.error()));
		CHECK(loaded->mdx->version == version);
	}

	const auto loaded = load_model_from_disk(fixtures / "mdxr_model.wmpack" / "Shot.mdx");
	REQUIRE(loaded.has_value());
	CHECK(std::ranges::any_of(loaded->mdx->textures, [](const mdx::Texture& texture) { return texture.file_name == fs::path("Spark.dds"); }));
	const auto names = list_pack_models(fixtures / "mdxr_model.wmpack");
	REQUIRE(names.has_value());
	CHECK(*names == std::vector<std::string> { "Shot.mdx" });
}

// The container does not look into the payload: the same bytes load as MDXR and as MDX8.
TEST_CASE("model folder: Reforged version models in a pack load as MDXR and as MDX8") {
	const ScratchFolder scratch;
	const mdx::MDX model = minimal_model("minimal_v1000.mdl");
	for (const std::uint32_t version : { 1000u, 1100u, 1200u }) {
		const auto buffer = model.to_mdx(version).buffer;
		const wmpack_build::Bytes bytes(buffer.begin(), buffer.end());
		for (const std::string format : { "MDXR", "MDX8" }) {
			CAPTURE(version);
			CAPTURE(format);
			wmpack_build::Item item = wmpack_build::model_item("Shot.mdx", bytes);
			item.format = format;
			const fs::path pack = scratch.root / std::format("{}_{}.wmpack", format, version);
			wmpack_build::write_bytes(pack, wmpack_build::build({ item }));

			const auto loaded = load_model_from_disk(pack / "Shot.mdx");
			REQUIRE_MESSAGE(loaded.has_value(), (loaded ? std::string() : loaded.error()));
			CHECK(loaded->mdx->version == version);
			CHECK(loaded->mdx->geosets.size() == 1);
			CHECK(loaded->mdx->materials.size() == 1);
		}
	}
}

// Optional sweep (prints counts, asserts no crash): set HIVEWE_BROWSER_MODEL_DIR to a folder of models (read only). "parsed" is what the
// browser accepted before render_problem existed, "drawable" what it accepts now; every drawable model plays its skeleton.
TEST_CASE("model folder: every model in HIVEWE_BROWSER_MODEL_DIR is read, checked and played without a crash") {
#pragma warning(suppress : 4996) // getenv: read once on a single-threaded test.
	const char* root = std::getenv("HIVEWE_BROWSER_MODEL_DIR");
	if (!root || !*root) {
		return;
	}
	const ModelFolderScan scan = scan_model_folder(fs::path(root));
	std::size_t parsed = 0;
	std::size_t drawable = 0;
	for (const ModelEntry& entry : scan.models) {
		const fs::path path = fs::path(root) / entry.path;
		CAPTURE(utf8_from_path(entry.path));
		bool parsed_before = false;
		try {
			if (model_catalog_key(utf8_from_path(path.extension())) == ".mdl") {
				parsed_before = mdx::MDX::from_mdl(read_text_file(path)).has_value();
			} else if (auto reader = read_file(path)) {
				const mdx::MDX model(reader.value());
				parsed_before = true;
			}
		} catch (const std::exception&) {
		}
		parsed += parsed_before;
		std::expected<LoadedModel, std::string> loaded = std::unexpected(std::string());
		CHECK_NOTHROW(loaded = load_model_from_disk(path));
		if (loaded) {
			++drawable;
			CHECK_NOTHROW(play_skeleton(loaded->mdx));
		} else if (parsed_before) {
			MESSAGE("refused, parsed before: " << utf8_from_path(entry.path) << ": " << loaded.error());
		}
	}
	MESSAGE("browser model sweep: " << scan.models.size() << " files, " << parsed << " parsed, " << drawable << " drawable");
	CHECK(drawable <= parsed);
}
