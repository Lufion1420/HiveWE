#define DOCTEST_CONFIG_USE_STD_HEADERS
#include <doctest/doctest.h>

import std;
import BinaryReader;
import BinaryWriter;
import Hierarchy;
import JSON;
import MapImportPaths;
import MDX;
import MdxTexturePaths;
import ModelImport;

namespace fs = std::filesystem;

// Asana 1220970799990460, Import to Map: the planner (it writes nothing) and the game lookup it compares textures with. The model and
// the files beside it are untrusted.

namespace {
	using model_import::Bytes;
	using model_import::ImportFile;
	using model_import::ImportPlan;
	using model_import::ImportRequest;
	using model_import::ImportRow;
	using model_import::Origin;
	using model_import::RowAction;
	using model_import::RowKind;
	using model_import::RowState;

	Bytes bytes_of(const std::string_view text) {
		return Bytes(text.begin(), text.end());
	}

	Bytes blp(const std::string_view content = "") {
		return bytes_of("BLP1" + std::string(content));
	}

	Bytes dds(const std::string_view content = "") {
		return bytes_of("DDS " + std::string(content));
	}

	void push_u32(Bytes& out, const std::uint32_t value) {
		for (int shift = 0; shift < 32; shift += 8) {
			out.push_back(static_cast<std::uint8_t>(value >> shift));
		}
	}

	void push_chunk(Bytes& out, const std::string_view tag, const Bytes& body) {
		out.insert(out.end(), tag.begin(), tag.end());
		push_u32(out, static_cast<std::uint32_t>(body.size()));
		out.insert(out.end(), body.begin(), body.end());
	}

	struct Entry {
		std::uint32_t replaceable_id;
		std::string name;
	};

	Bytes model_with_entries(const std::vector<Entry>& entries) {
		Bytes out = bytes_of("MDLX");
		Bytes version;
		push_u32(version, 800);
		push_chunk(out, "VERS", version);
		Bytes textures;
		for (const Entry& entry : entries) {
			push_u32(textures, entry.replaceable_id);
			textures.insert(textures.end(), entry.name.begin(), entry.name.end());
			textures.resize(textures.size() + 260 - entry.name.size(), 0);
			push_u32(textures, 3);
		}
		push_chunk(out, "TEXS", textures);
		return out;
	}

	Bytes model_naming(const std::vector<std::string>& names) {
		std::vector<Entry> entries;
		for (const std::string& name : names) {
			entries.push_back({ 0, name });
		}
		return model_with_entries(entries);
	}

	std::vector<std::string> names_in(const Bytes& model) {
		const auto entries = mdx::scan_textures(model);
		REQUIRE(entries.has_value());
		std::vector<std::string> names;
		for (const mdx::RawTexture& entry : *entries) {
			names.push_back(entry.name_bytes);
		}
		return names;
	}

	/// The model folder, the map and the game as plain tables, keyed like the planner's lookups.
	struct World {
		std::map<std::string, Bytes> folder;
		std::map<std::string, Bytes> map;
		std::map<std::string, Bytes> sd;
		std::map<std::string, Bytes> hd;
		/// Every key the planner asked the map or the game for.
		std::set<std::string> asked;

		static ImportFile file(const Bytes& bytes) {
			return ImportFile {
				.size = bytes.size(),
				.read = [bytes]() -> std::expected<Bytes, std::string> {
					return bytes;
				},
			};
		}

		model_import::MapLookup lookup() {
			return model_import::MapLookup {
				.map_file = [this](const std::string& key) -> std::optional<ImportFile> {
					asked.insert(key);
					const auto found = map.find(key);
					return found == map.end() ? std::nullopt : std::optional(file(found->second));
				},
				.game_file = [this](const std::string& key, const bool hd_view) -> std::optional<Bytes> {
					asked.insert(key);
					const auto& view = hd_view ? hd : sd;
					const auto found = view.find(key);
					return found == view.end() ? std::nullopt : std::optional(found->second);
				},
			};
		}

		ImportRequest request(Bytes model, const std::string& name = "effect.mdx") {
			ImportRequest result;
			result.model_name = name;
			result.model_bytes = std::move(model);
			result.source.find = [this](const map_import::MapPath& path) -> std::expected<std::optional<ImportFile>, std::string> {
				const auto found = folder.find(path.key);
				return found == folder.end() ? std::nullopt : std::optional(file(found->second));
			};
			return result;
		}

		ImportPlan plan(const ImportRequest& request) {
			auto result = model_import::plan_import(request, lookup());
			REQUIRE_MESSAGE(result.has_value(), (result ? std::string() : result.error()));
			return std::move(*result);
		}

		/// What a successful import of `plan` leaves in the map.
		void apply(const ImportPlan& plan) {
			for (const ImportRow& row : plan.rows) {
				if (row.copy) {
					std::string key = row.target;
					std::ranges::transform(key, key.begin(), [](const char c) {
						return static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
					});
					map[key] = row.source->read().value();
				}
			}
		}
	};

	const ImportRow& row_of(const ImportPlan& plan, const std::string& key) {
		const auto found = std::ranges::find(plan.rows, key, &ImportRow::key);
		REQUIRE_MESSAGE(found != plan.rows.end(), key);
		return *found;
	}

	Bytes written_model(const ImportPlan& plan) {
		REQUIRE_FALSE(plan.rows.empty());
		REQUIRE(plan.rows.front().kind == RowKind::model);
		return plan.rows.front().source->read().value();
	}

	struct ScratchFolder {
		fs::path root;

		explicit ScratchFolder(const std::string& name) : root(fs::temp_directory_path() / "hivewe_model_import_plan_test" / name) {
			std::error_code ec;
			fs::remove_all(root, ec);
			fs::create_directories(root);
		}
		~ScratchFolder() {
			std::error_code ec;
			fs::remove_all(root, ec);
		}
		ScratchFolder(const ScratchFolder&) = delete;
		ScratchFolder& operator=(const ScratchFolder&) = delete;

		void write(const fs::path& relative, const Bytes& bytes) const {
			fs::create_directories((root / relative).parent_path());
			std::ofstream out(root / relative, std::ios::binary);
			out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
		}

		/// Every file and folder below the root, with the files' contents.
		std::map<std::wstring, std::string> snapshot() const {
			std::map<std::wstring, std::string> result;
			for (const auto& entry : fs::recursive_directory_iterator(root)) {
				std::string content = "<folder>";
				if (entry.is_regular_file()) {
					std::ifstream in(entry.path(), std::ios::binary);
					content.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
				}
				result[entry.path().wstring()] = content;
			}
			return result;
		}
	};
}

TEST_CASE("import plan: an effect folder goes into an empty map and nothing is written") {
	const ScratchFolder effect("effect");
	const ScratchFolder map("effect_map");
	std::vector<std::string> names;
	for (int i = 0; i < 18; i++) {
		names.push_back("FI105_fire" + std::to_string(i) + "_1.blp");
		effect.write(names.back(), blp(std::to_string(i)));
	}
	const Bytes model = model_naming(names);
	effect.write("Fire_FI105_Fireball.mdx", model);
	const auto effect_before = effect.snapshot();
	const auto map_before = map.snapshot();

	// The production lookup, with no game data open.
	const Hierarchy game;
	ImportRequest request;
	request.model_name = "Fire_FI105_Fireball.mdx";
	request.model_bytes = model;
	request.source = model_import::folder_file_source(effect.root);
	const auto plan = model_import::plan_import(request, model_import::hierarchy_lookup(map.root, game));
	REQUIRE(plan.has_value());

	REQUIRE(plan->rows.size() == 19);
	CHECK(plan->files_to_copy == 19);
	CHECK(plan->object_model_path == "war3mapImported\\Fire_FI105_Fireball.mdx");
	CHECK(plan->rows[0].kind == RowKind::model);
	CHECK(plan->rows[0].target == "war3mapImported\\Fire_FI105_Fireball.mdx");
	CHECK(written_model(*plan) == model);
	std::uint64_t total = model.size();
	for (std::size_t i = 0; i < names.size(); i++) {
		const ImportRow& row = plan->rows[i + 1];
		CAPTURE(row.name);
		CHECK(row.kind == RowKind::texture);
		CHECK(row.state == RowState::will_copy);
		CHECK(row.copy);
		CHECK(row.target == names[i]);
		CHECK_FALSE(row.action.has_value());
		CHECK(row.texture_entries == std::vector<std::size_t> { i });
		CHECK(row.source->read().value() == blp(std::to_string(i)));
		total += row.source->size;
	}
	CHECK(plan->bytes_to_copy == total);
	CHECK(effect.snapshot() == effect_before);
	CHECK(map.snapshot() == map_before);
}

TEST_CASE("import plan: the production lookup compares with the map folder") {
	const ScratchFolder effect("production");
	const ScratchFolder map("production_map");
	effect.write("same.blp", blp("same"));
	effect.write("Textures\\other.blp", blp("mine"));
	effect.write("folder.blp", blp("file"));
	map.write("Same.BLP", blp("same"));
	map.write("textures\\Other.blp", blp("theirs"));
	fs::create_directories(map.root / "folder.blp");
	const auto before = map.snapshot();

	const Hierarchy game;
	ImportRequest request;
	request.model_name = "m.mdx";
	request.model_bytes = model_naming({ "same.blp", "Textures\\other.blp", "folder.blp" });
	request.source = model_import::folder_file_source(effect.root);
	const auto plan = model_import::plan_import(request, model_import::hierarchy_lookup(map.root, game));
	REQUIRE(plan.has_value());

	CHECK(row_of(*plan, "same.blp").state == RowState::same_in_map);
	CHECK_FALSE(row_of(*plan, "same.blp").copy);
	const ImportRow& other = row_of(*plan, "textures\\other.blp");
	CHECK(other.state == RowState::other_file);
	CHECK(other.target == "Textures\\other_2.blp");
	CHECK(other.copy);
	// A folder at the destination takes the name.
	CHECK(row_of(*plan, "folder.blp").state == RowState::other_file);
	CHECK(row_of(*plan, "folder.blp").target == "folder_2.blp");
	CHECK(map.snapshot() == before);
}

TEST_CASE("import plan: a texture the map already has is kept, or renamed, replaced or skipped") {
	World world;
	world.folder = { { "same.blp", blp("same") }, { "x.blp", blp("mine") } };
	world.map = { { "same.blp", blp("same") }, { "x.blp", blp("theirs") } };
	ImportRequest request = world.request(model_naming({ "same.blp", "X.blp" }));

	ImportPlan plan = world.plan(request);
	CHECK(row_of(plan, "same.blp").state == RowState::same_in_map);
	CHECK_FALSE(row_of(plan, "same.blp").copy);
	CHECK(row_of(plan, "same.blp").target == "same.blp");
	CHECK_FALSE(row_of(plan, "same.blp").action.has_value());
	{
		const ImportRow& row = row_of(plan, "x.blp");
		CHECK(row.state == RowState::other_file);
		CHECK(row.action == RowAction::rename);
		CHECK(row.rename_path == "X_2.blp");
		CHECK(row.target == "X_2.blp");
		CHECK(row.copy);
		CHECK(names_in(written_model(plan)) == std::vector<std::string> { "same.blp", "X_2.blp" });
		CHECK(plan.files_to_copy == 2);
	}

	// _2 is taken in the map, and the model itself names _3.
	world.map["x_2.blp"] = blp("also theirs");
	request.model_bytes = model_naming({ "same.blp", "X.blp", "x_3.BLP" });
	plan = world.plan(request);
	CHECK(row_of(plan, "x.blp").target == "X_4.blp");
	CHECK(row_of(plan, "x_3.blp").state == RowState::missing);

	request.actions["x.blp"] = RowAction::replace;
	plan = world.plan(request);
	CHECK(row_of(plan, "x.blp").action == RowAction::replace);
	CHECK(row_of(plan, "x.blp").target == "X.blp");
	CHECK(row_of(plan, "x.blp").rename_path == "X_4.blp");
	CHECK(row_of(plan, "x.blp").copy);
	CHECK(written_model(plan) == request.model_bytes);

	request.actions["x.blp"] = RowAction::skip;
	plan = world.plan(request);
	CHECK(row_of(plan, "x.blp").action == RowAction::skip);
	CHECK(row_of(plan, "x.blp").target == "X.blp");
	CHECK_FALSE(row_of(plan, "x.blp").copy);
	CHECK(written_model(plan) == request.model_bytes);
	CHECK(plan.files_to_copy == 1);

	// An earlier import left these bytes under _2.
	request.actions.clear();
	world.map["x_2.blp"] = blp("mine");
	plan = world.plan(request);
	CHECK(row_of(plan, "x.blp").state == RowState::other_file);
	CHECK(row_of(plan, "x.blp").target == "X_2.blp");
	CHECK_FALSE(row_of(plan, "x.blp").copy);
	CHECK(names_in(written_model(plan))[1] == "X_2.blp");
}

TEST_CASE("import plan: the model's own destination") {
	World world;
	world.folder = { { "x.blp", blp("mine") } };
	world.map = { { "x.blp", blp("theirs") }, { "war3mapimported\\effect.mdx", model_naming({ "x.blp" }) } };
	ImportRequest request = world.request(model_naming({ "x.blp" }));

	// The map's model equals the source but not what would be written, which names the renamed texture.
	ImportPlan plan = world.plan(request);
	CHECK(plan.rows[0].state == RowState::other_file);
	CHECK(plan.rows[0].action == RowAction::rename);
	CHECK(plan.rows[0].target == "war3mapImported\\effect_2.mdx");
	CHECK(plan.object_model_path == "war3mapImported\\effect_2.mdx");
	CHECK(plan.rows[0].copy);

	request.actions["war3mapimported\\effect.mdx"] = RowAction::replace;
	plan = world.plan(request);
	CHECK(plan.object_model_path == "war3mapImported\\effect.mdx");
	CHECK(plan.rows[0].copy);
	CHECK(names_in(written_model(plan)) == std::vector<std::string> { "x_2.blp" });

	request.actions["war3mapimported\\effect.mdx"] = RowAction::skip;
	plan = world.plan(request);
	CHECK(plan.object_model_path == "war3mapImported\\effect.mdx");
	CHECK_FALSE(plan.rows[0].copy);

	// With the texture skipped the model is the map's own.
	request.actions = { { "x.blp", RowAction::skip } };
	plan = world.plan(request);
	CHECK(plan.rows[0].state == RowState::same_in_map);
	CHECK_FALSE(plan.rows[0].copy);
	CHECK(plan.files_to_copy == 0);
}

TEST_CASE("import plan: importing the same model again copies nothing") {
	World world;
	world.folder = { { "clash.blp", blp("mine") }, { "stock.blp", blp("my stock") }, { "new.blp", blp("new") } };
	world.map = { { "clash.blp", blp("theirs") }, { "war3mapimported\\effect.mdx", bytes_of("another model") } };
	world.sd = { { "stock.blp", blp("the game's") } };
	const ImportRequest request = world.request(model_naming({ "clash.blp", "stock.blp", "new.blp" }));

	const ImportPlan first = world.plan(request);
	CHECK(first.files_to_copy == 4);
	CHECK(first.object_model_path == "war3mapImported\\effect_2.mdx");
	world.apply(first);

	const ImportPlan second = world.plan(request);
	CHECK(second.files_to_copy == 0);
	CHECK(second.bytes_to_copy == 0);
	CHECK(second.object_model_path == first.object_model_path);
	CHECK(row_of(second, "stock.blp").state == RowState::same_in_map);
	CHECK(row_of(second, "stock.blp").target == "stock_2.blp");
	CHECK(row_of(second, "new.blp").state == RowState::same_in_map);
	CHECK(row_of(second, "clash.blp").target == "clash_2.blp");
	CHECK(written_model(second) == written_model(first));
}

TEST_CASE("import plan: a texture in the folder and in the game is compared in the SD and the HD view") {
	const Bytes mine = blp("mine");
	const Bytes theirs = blp("theirs");
	struct Case {
		const char* what;
		std::optional<Bytes> sd;
		std::optional<Bytes> hd;
		RowState expected;
	};
	const std::vector<Case> cases = {
		{ "in neither view", std::nullopt, std::nullopt, RowState::will_copy },
		{ "SD only, equal", mine, std::nullopt, RowState::same_as_game },
		{ "HD only, equal", std::nullopt, mine, RowState::same_as_game },
		{ "both equal", mine, mine, RowState::same_as_game },
		{ "SD only, different", theirs, std::nullopt, RowState::differs_from_game },
		{ "HD only, different", std::nullopt, theirs, RowState::differs_from_game },
		{ "SD equal, HD different", mine, theirs, RowState::differs_from_game },
		{ "SD different, HD equal", theirs, mine, RowState::differs_from_game },
		{ "both different", theirs, theirs, RowState::differs_from_game },
		{ "same size, other bytes", blp("MINE"), std::nullopt, RowState::differs_from_game },
	};
	for (const Case& entry : cases) {
		CAPTURE(entry.what);
		World world;
		world.folder = { { "textures\\x.blp", mine } };
		if (entry.sd) {
			world.sd["textures\\x.blp"] = *entry.sd;
		}
		if (entry.hd) {
			world.hd["textures\\x.blp"] = *entry.hd;
		}
		const ImportRequest request = world.request(model_naming({ "Textures\\x.blp" }));
		const ImportPlan plan = world.plan(request);
		const ImportRow& row = row_of(plan, "textures\\x.blp");
		CHECK(row.state == entry.expected);
		CHECK_FALSE(row.action.has_value());
		if (entry.expected == RowState::differs_from_game) {
			CHECK(row.copy);
			CHECK(row.target == "Textures\\x_2.blp");
			CHECK(names_in(written_model(plan)) == std::vector<std::string> { "Textures\\x_2.blp" });
		} else {
			CHECK(row.copy == (entry.expected == RowState::will_copy));
			CHECK(row.target == "Textures\\x.blp");
			CHECK(written_model(plan) == request.model_bytes);
		}
	}
}

TEST_CASE("import plan: the game is probed as .dds, .blp and .tga when a view misses the exact name") {
	{
		// The game holds the texture only under another extension: its bytes differ from the .blp in the folder.
		World world;
		world.folder = { { "x.blp", blp("mine") } };
		world.hd = { { "x.dds", dds("theirs") } };
		CHECK(row_of(world.plan(world.request(model_naming({ "x.blp" }))), "x.blp").state == RowState::differs_from_game);
	}
	{
		// The exact name wins over the others.
		World world;
		world.folder = { { "x.blp", blp("mine") } };
		world.sd = { { "x.blp", blp("mine") }, { "x.dds", dds("other") } };
		CHECK(row_of(world.plan(world.request(model_naming({ "x.blp" }))), "x.blp").state == RowState::same_as_game);
	}
	{
		// .dds before .blp: a .tga reference whose folder file equals the game's .dds.
		World world;
		world.folder = { { "x.tga", bytes_of("DDS same") } };
		world.sd = { { "x.dds", bytes_of("DDS same") }, { "x.blp", blp("other") } };
		CHECK(row_of(world.plan(world.request(model_naming({ "x.tga" }))), "x.tga").state == RowState::same_as_game);
	}
	{
		// One view by the exact name, the other by fallback, only one of them equal.
		World world;
		world.folder = { { "x.blp", blp("mine") } };
		world.sd = { { "x.blp", blp("mine") } };
		world.hd = { { "x.tga", bytes_of("theirs") } };
		CHECK(row_of(world.plan(world.request(model_naming({ "x.blp" }))), "x.blp").state == RowState::differs_from_game);
	}
}

TEST_CASE("import plan: a renamed copy is free in the map and the game and every entry of the name is patched") {
	World world;
	world.folder = { { "textures\\glow.blp", blp("mine") }, { "other.blp", blp("other") } };
	world.sd = { { "textures\\glow.blp", blp("game") }, { "textures\\glow_2.dds", dds("only SD") } };
	world.hd = { { "textures\\glow_3.blp", blp("only HD") } };
	world.map = { { "textures\\glow_5.blp", blp("map") } };
	const ImportRequest request = world.request(model_with_entries({
		{ 0, "Textures\\Glow.blp" },
		{ 0, "textures/GLOW.blp" },
		{ 1, "" },
		{ 0, "other.blp" },
		{ 0, ".\\Textures\\glow.BLP" },
		{ 0, "textures\\glow_4.blp" },
	}));
	const Bytes original = request.model_bytes;

	const ImportPlan plan = world.plan(request);
	const ImportRow& row = row_of(plan, "textures\\glow.blp");
	CHECK(row.state == RowState::differs_from_game);
	CHECK(row.path == "Textures\\Glow.blp");
	CHECK(row.target == "Textures\\Glow_6.blp");
	CHECK(row.texture_entries == std::vector<std::size_t> { 0, 1, 4 });
	CHECK(row.source->read().value() == blp("mine"));

	const Bytes written = written_model(plan);
	CHECK(
		names_in(written)
		== std::vector<std::string> { "Textures\\Glow_6.blp", "Textures\\Glow_6.blp", "", "other.blp", "Textures\\Glow_6.blp",
									  "textures\\glow_4.blp" }
	);
	CHECK(request.model_bytes == original);
	REQUIRE(written.size() == original.size());
	const auto entries = mdx::scan_textures(original);
	for (std::size_t i = 0; i < written.size(); i++) {
		const bool patched = std::ranges::any_of(row.texture_entries, [&](const std::size_t index) {
			return i >= (*entries)[index].offset + 4 && i < (*entries)[index].offset + 4 + 260;
		});
		if (!patched) {
			REQUIRE(written[i] == original[i]);
		}
	}
	BinaryReader reader(decltype(BinaryReader::buffer)(written.begin(), written.end()));
	const mdx::MDX loaded(reader);
	CHECK(loaded.textures[0].file_name == fs::path("Textures\\Glow_6.blp"));
}

TEST_CASE("import plan: a rename that does not fit the path limits") {
	const std::string longest = std::string(96, 'a') + ".blp";
	{
		World world;
		world.folder = { { longest, blp("mine") } };
		world.sd = { { longest, blp("game") } };
		const ImportRequest request = world.request(model_naming({ longest }));
		const ImportPlan plan = world.plan(request);
		CHECK(row_of(plan, longest).state == RowState::differs_from_game);
		CHECK_FALSE(row_of(plan, longest).copy);
		CHECK(row_of(plan, longest).target.empty());
		CHECK_FALSE(row_of(plan, longest).note.empty());
		CHECK(written_model(plan) == request.model_bytes);
	}
	{
		World world;
		world.folder = { { longest, blp("mine") } };
		world.map = { { longest, blp("map") } };
		ImportRequest request = world.request(model_naming({ longest }));
		ImportPlan plan = world.plan(request);
		CHECK(row_of(plan, longest).action == RowAction::skip);
		CHECK(row_of(plan, longest).rename_path.empty());
		CHECK_FALSE(row_of(plan, longest).copy);
		request.actions[longest] = RowAction::rename;
		CHECK(row_of(world.plan(request), longest).action == RowAction::skip);
		request.actions[longest] = RowAction::replace;
		plan = world.plan(request);
		CHECK(row_of(plan, longest).action == RowAction::replace);
		CHECK(row_of(plan, longest).copy);
	}
}

TEST_CASE("import plan: textures that are not in the model folder") {
	World world;
	world.folder = { { "folder.tif", bytes_of("II") } };
	world.map = { { "in_map.blp", blp() } };
	world.sd = { { "sd.blp", blp() }, { "in_map.blp", blp("game") }, { "stock_hd.dds", dds() } };
	world.hd = { { "hd.blp", blp() }, { "fallback.dds", dds() } };
	const ImportPlan plan = world.plan(world.request(
		model_naming({ "sd.blp", "HD.blp", "fallback.blp", "in_map.blp", "nowhere.blp", "Stock_HD.tif", "folder.tif", "noextension" })
	));

	for (const char* key : { "sd.blp", "hd.blp", "fallback.blp", "stock_hd.tif" }) {
		CAPTURE(key);
		CHECK(row_of(plan, key).state == RowState::game_file);
		CHECK(row_of(plan, key).target == row_of(plan, key).path);
	}
	CHECK(row_of(plan, "in_map.blp").state == RowState::in_map);
	CHECK(row_of(plan, "nowhere.blp").state == RowState::missing);
	CHECK(row_of(plan, "folder.tif").state == RowState::not_supported);
	CHECK(row_of(plan, "noextension").state == RowState::not_supported);
	CHECK(plan.files_to_copy == 1);
}

TEST_CASE("import plan: hostile texture names are bad paths and are never looked up") {
	const std::vector<std::string> names = {
		"..\\..\\shared\\glow.blp",
		"../evil.blp",
		"C:\\Windows\\evil.blp",
		"\\\\server\\share\\evil.blp",
		"\\evil.blp",
		".\\..\\other.blp",
		".\\.\\evil.blp",
		".\\",
		"CON.blp",
		"WAR3MA~1.W3I",
		"war3map.w3i",
		"scripts\\war3map.lua",
		"(listfile)",
		"x.blp:stream",
		"_hd.w3mod\\x.blp",
		std::string(255, 'a') + ".blp",
		"\xC3\xB6.blp",
		"\xF6.blp",
	};
	World world;
	// Even if the folder, the map and the game all answered to them.
	for (const std::string& name : names) {
		world.folder[name] = blp("evil");
		world.map[name] = blp("map");
		world.sd[name] = blp("game");
	}
	const ImportRequest request = world.request(model_naming(names));
	const ImportPlan plan = world.plan(request);
	REQUIRE(plan.rows.size() == names.size() + 1);
	for (std::size_t i = 1; i < plan.rows.size(); i++) {
		const ImportRow& row = plan.rows[i];
		CAPTURE(row.name);
		CHECK(row.state == RowState::bad_path);
		CHECK_FALSE(row.copy);
		CHECK(row.target.empty());
		CHECK_FALSE(row.source.has_value());
		CHECK_FALSE(row.note.empty());
	}
	CHECK(plan.files_to_copy == 1);
	CHECK(written_model(plan) == request.model_bytes);
	// The model's own destination, in the game also as .mdl.
	CHECK(world.asked == std::set<std::string> { "war3mapimported\\effect.mdl", "war3mapimported\\effect.mdx" });
}

TEST_CASE("import plan: a same size edit makes a different plan") {
	World world;
	world.folder = { { "x.blp", blp("mine") } };
	const ImportRequest request = world.request(model_naming({ "x.blp" }));
	const auto first = model_import::plan_import(request, world.lookup());
	CHECK(model_import::same_plan(first, model_import::plan_import(request, world.lookup())));

	world.folder["x.blp"] = blp("MINE");
	CHECK_FALSE(model_import::same_plan(first, model_import::plan_import(request, world.lookup())));

	world.folder["x.blp"] = blp("mine");
	ImportRequest edited = request;
	// The flags of the texture entry: the model keeps its size.
	edited.model_bytes.back() ^= 1;
	CHECK_FALSE(model_import::same_plan(first, model_import::plan_import(edited, world.lookup())));
}

TEST_CASE("import plan: a model destination the game has is not copied over it") {
	World world;
	const Bytes model = model_naming({});
	ImportRequest request = world.request(model, "Footman.mdx");
	request.model_folder = "Units\\Human\\Footman";
	const std::string key = "units\\human\\footman\\footman.mdx";
	const std::string text_key = "units\\human\\footman\\footman.mdl";

	// Exactly the game's file in every view that has it.
	world.sd[key] = model;
	ImportPlan plan = world.plan(request);
	CHECK(plan.rows[0].state == RowState::same_as_game);
	CHECK_FALSE(plan.rows[0].copy);
	CHECK(plan.object_model_path == "Units\\Human\\Footman\\Footman.mdx");
	CHECK(plan.files_to_copy == 0);
	world.hd[key] = model;
	CHECK(world.plan(request).rows[0].state == RowState::same_as_game);

	// Another file in one view.
	world.hd[key] = bytes_of("the HD model");
	plan = world.plan(request);
	CHECK(plan.rows[0].state == RowState::differs_from_game);
	CHECK(plan.rows[0].copy);
	CHECK(plan.rows[0].path == "Units\\Human\\Footman\\Footman.mdx");
	CHECK(plan.rows[0].target == "Units\\Human\\Footman\\Footman_2.mdx");
	CHECK(plan.object_model_path == "Units\\Human\\Footman\\Footman_2.mdx");

	// The game has the stem only as .mdl, which the same object path reaches.
	world.sd = { { text_key, bytes_of("a text model") } };
	world.hd.clear();
	plan = world.plan(request);
	CHECK(plan.rows[0].state == RowState::differs_from_game);
	CHECK(plan.object_model_path == "Units\\Human\\Footman\\Footman_2.mdx");

	// The new name is free in the game, as .mdx and .mdl, and in the map.
	world.hd["units\\human\\footman\\footman_2.mdl"] = bytes_of("taken");
	world.sd["units\\human\\footman\\footman_3.mdx"] = bytes_of("taken");
	world.map["units\\human\\footman\\footman_4.mdx"] = bytes_of("taken");
	plan = world.plan(request);
	CHECK(plan.object_model_path == "Units\\Human\\Footman\\Footman_5.mdx");
	CHECK(plan.files_to_copy == 1);

	// Imported again, the earlier copy answers.
	world.apply(plan);
	plan = world.plan(request);
	CHECK(plan.rows[0].state == RowState::same_in_map);
	CHECK(plan.object_model_path == "Units\\Human\\Footman\\Footman_5.mdx");
	CHECK(plan.files_to_copy == 0);

	// A map file at the path comes first.
	world.map[key] = model;
	plan = world.plan(request);
	CHECK(plan.rows[0].state == RowState::same_in_map);
	CHECK(plan.object_model_path == "Units\\Human\\Footman\\Footman.mdx");
	world.map[key] = bytes_of("the map's own");
	plan = world.plan(request);
	CHECK(plan.rows[0].state == RowState::other_file);
	CHECK(plan.rows[0].action == RowAction::rename);
	CHECK(plan.object_model_path == "Units\\Human\\Footman\\Footman_5.mdx");
}

TEST_CASE("import plan: a copy of the game's file is used even when its content does not match its extension") {
	World world;
	// Some stock textures are DDS data under a .blp name.
	world.folder = { { "textures\\same.blp", dds("stock") }, { "textures\\changed.blp", dds("mine") } };
	world.sd = { { "textures\\same.blp", dds("stock") }, { "textures\\changed.blp", dds("stock") } };
	const ImportRequest request = world.request(model_naming({ "Textures\\Same.blp", "Textures\\Changed.blp" }));
	ImportPlan plan = world.plan(request);
	CHECK(row_of(plan, "textures\\same.blp").state == RowState::same_as_game);
	CHECK_FALSE(row_of(plan, "textures\\same.blp").copy);
	CHECK(row_of(plan, "textures\\same.blp").target == "Textures\\Same.blp");
	CHECK(row_of(plan, "textures\\changed.blp").state == RowState::not_an_image);
	CHECK_FALSE(row_of(plan, "textures\\changed.blp").copy);
	CHECK(row_of(plan, "textures\\changed.blp").target.empty());

	// A map file at the path shadows the game, and the folder's file is no image to put over it or beside it.
	world.map = { { "textures\\same.blp", blp("map") } };
	plan = world.plan(request);
	CHECK(row_of(plan, "textures\\same.blp").state == RowState::not_an_image);
	CHECK_FALSE(row_of(plan, "textures\\same.blp").copy);
}

TEST_CASE("import plan: one leading dot folder is dropped from the destination and from the copied model") {
	World world;
	world.folder = { { "glow.blp", blp() }, { "a\\b.blp", blp() } };
	world.sd = { { "stock.blp", blp() } };
	const ImportRequest request = world.request(model_naming({ ".\\Glow.blp", "./a/b.blp", "glow.blp", ".\\stock.blp" }));
	const ImportPlan plan = world.plan(request);
	CHECK(row_of(plan, "glow.blp").target == "Glow.blp");
	CHECK(row_of(plan, "a\\b.blp").target == "a\\b.blp");
	CHECK(plan.files_to_copy == 3);
	// An entry without the dot keeps its spelling, and so does one for a file that is not from the model's folder.
	CHECK(names_in(written_model(plan)) == std::vector<std::string> { "Glow.blp", "a\\b.blp", "glow.blp", ".\\stock.blp" });

	// The map's copies are then recognised, the patched model among them.
	world.apply(plan);
	const ImportPlan second = world.plan(request);
	CHECK(second.files_to_copy == 0);
	CHECK(second.rows[0].state == RowState::same_in_map);
	CHECK(written_model(second) == written_model(plan));
}

TEST_CASE("import plan: a file that is not an image is not copied") {
	struct Case {
		const char* name;
		Bytes content;
		bool image;
	};
	const std::vector<Case> cases = {
		{ "dds_inside.blp", dds("x"), false },
		{ "empty.blp", {}, false },
		{ "short.blp", bytes_of("BL"), false },
		{ "empty.tga", {}, false },
		{ "empty.dds", {}, false },
		{ "blp_inside.dds", blp("x"), false },
		{ "one.blp", blp("x"), true },
		{ "two.blp", bytes_of("BLP2x"), true },
		{ "good.dds", dds("x"), true },
		{ "any.tga", bytes_of("x"), true },
	};
	World world;
	std::vector<std::string> names;
	for (const Case& entry : cases) {
		world.folder[entry.name] = entry.content;
		names.push_back(entry.name);
	}
	const ImportPlan plan = world.plan(world.request(model_naming(names)));
	for (const Case& entry : cases) {
		CAPTURE(entry.name);
		const ImportRow& row = row_of(plan, entry.name);
		CHECK(row.state == (entry.image ? RowState::will_copy : RowState::not_an_image));
		CHECK(row.copy == entry.image);
		CHECK(row.target.empty() != entry.image);
	}
}

TEST_CASE("import plan: replaceable and unnamed entries are left out and one name is one row") {
	World world;
	world.folder = { { "a\\b.blp", blp() }, { "team.blp", blp() } };
	const ImportPlan plan = world.plan(
		world.request(model_with_entries({ { 1, "" }, { 2, "team.blp" }, { 0, "" }, { 0, "A\\b.blp" }, { 0, "a/B.BLP" } }))
	);
	REQUIRE(plan.rows.size() == 2);
	CHECK(plan.rows[1].path == "A\\b.blp");
	CHECK(plan.rows[1].texture_entries == std::vector<std::size_t> { 3, 4 });
}

TEST_CASE("import plan: models named by the model are listed and not imported") {
	mdx::MDX source;
	source.textures.push_back(mdx::Texture { .replaceable_id = 0, .file_name = "x.blp", .flags = 0 });
	const std::vector<std::string> emitters = { "Units\\Spark.mdl", "", "Units\\Spark.mdl" };
	for (const std::string& path : emitters) {
		decltype(source.emitters1)::value_type emitter {};
		emitter.node.id = static_cast<int>(source.emitters1.size());
		emitter.node.parent_id = -1;
		emitter.path = path;
		source.emitters1.push_back(emitter);
	}
	decltype(source.attachments)::value_type attachment {};
	attachment.node.id = static_cast<int>(source.emitters1.size());
	attachment.node.parent_id = -1;
	attachment.path = "..\\Birth.mdl";
	source.attachments.push_back(attachment);
	const auto written = source.to_mdx(800);

	World world;
	const ImportPlan plan = world.plan(world.request(Bytes(written.buffer.begin(), written.buffer.end())));
	REQUIRE(plan.rows.size() == 4);
	CHECK(plan.rows[2].kind == RowKind::nested_model);
	CHECK(plan.rows[2].state == RowState::nested_model);
	CHECK(plan.rows[2].name == "Units\\Spark.mdl");
	CHECK(plan.rows[3].name == "..\\Birth.mdl");
	for (const std::size_t i : { 2, 3 }) {
		CHECK_FALSE(plan.rows[i].copy);
		CHECK(plan.rows[i].target.empty());
	}
	CHECK_FALSE(world.asked.contains("units\\spark.mdl"));
}

TEST_CASE("import plan: size limits") {
	const model_import::ImportLimits defaults;
	CHECK(defaults.model == 256ull * 1024 * 1024);
	CHECK(defaults.texture == 128ull * 1024 * 1024);
	CHECK(defaults.total == 1024ull * 1024 * 1024);

	World world;
	ImportRequest request = world.request(model_naming({ "x.blp" }));
	int reads = 0;
	std::uint64_t claimed = 0xFFFFFFFFull;
	Bytes content = blp("0123456789");
	request.source.find = [&](const map_import::MapPath&) -> std::expected<std::optional<ImportFile>, std::string> {
		return std::optional(ImportFile {
			.size = claimed,
			.read = [&]() -> std::expected<Bytes, std::string> {
				reads++;
				return content;
			},
		});
	};

	ImportPlan plan = world.plan(request);
	CHECK(row_of(plan, "x.blp").state == RowState::too_large);
	CHECK_FALSE(row_of(plan, "x.blp").copy);
	CHECK(reads == 0);

	// It grew after its size was taken.
	request.limits.texture = content.size() - 1;
	claimed = 4;
	CHECK(row_of(world.plan(request), "x.blp").state == RowState::too_large);
	request.limits.texture = content.size();
	claimed = content.size();
	CHECK(row_of(world.plan(request), "x.blp").state == RowState::will_copy);

	request.limits.model = request.model_bytes.size();
	CHECK(model_import::plan_import(request, world.lookup()).has_value());
	request.limits.model--;
	CHECK_FALSE(model_import::plan_import(request, world.lookup()).has_value());

	request.limits = {};
	request.limits.total = request.model_bytes.size() + content.size();
	CHECK(model_import::plan_import(request, world.lookup()).has_value());
	request.limits.total--;
	CHECK_FALSE(model_import::plan_import(request, world.lookup()).has_value());

	request.limits = {};
	request.source.find = [](const map_import::MapPath&) -> std::expected<std::optional<ImportFile>, std::string> {
		return std::optional(ImportFile {
			.size = 4,
			.read = []() -> std::expected<Bytes, std::string> {
				return std::unexpected("locked");
			},
		});
	};
	plan = world.plan(request);
	CHECK(row_of(plan, "x.blp").state == RowState::unreadable);
	CHECK_FALSE(row_of(plan, "x.blp").copy);
}

TEST_CASE("import plan: a map or game model is not copied") {
	ImportRequest request;
	request.model_name = "x.mdx";
	request.model_bytes = bytes_of("not even read");
	request.existing_path = "units/Human\\x.mdx";
	// Empty functions: a call would throw.
	for (const Origin origin : { Origin::map, Origin::game }) {
		request.origin = origin;
		const auto plan = model_import::plan_import(request, {});
		REQUIRE(plan.has_value());
		CHECK(plan->rows.empty());
		CHECK(plan->files_to_copy == 0);
		CHECK(plan->object_model_path == "units\\Human\\x.mdx");
	}
	request.existing_path.clear();
	CHECK_FALSE(model_import::plan_import(request, {}).has_value());
}

TEST_CASE("import plan: a model in memory has no files of its own") {
	World world;
	world.map = { { "m.blp", blp() } };
	ImportRequest request = world.request(model_naming({ "m.blp", "gone.blp" }));
	request.origin = Origin::memory;
	request.source = {};
	const ImportPlan plan = world.plan(request);
	CHECK(row_of(plan, "m.blp").state == RowState::in_map);
	CHECK(row_of(plan, "gone.blp").state == RowState::missing);
	CHECK(plan.files_to_copy == 1);
}

TEST_CASE("import plan: the model's file name and folder") {
	World world;
	const auto target = [&](const std::string& name, const std::string& folder) {
		ImportRequest request = world.request(model_naming({}), name);
		request.model_folder = folder;
		return world.plan(request).object_model_path;
	};
	const std::vector<std::pair<std::string, std::string>> names = {
		{ "Fire Ball (v2)\xC3\xB6.mdx", "Fire Ball (v2)_.mdx" },
		{ "\xE7\x81\xAB\xE7\x81\xAB.MDX", "__.MDX" },
		{ "a~b:c\\d/e.mdx", "a_b_c_d_e.mdx" },
		{ "CON.mdx", "_CON.mdx" },
		{ "war3map.mdx", "_war3map.mdx" },
		{ "war3mapImported.mdx", "_war3mapImported.mdx" },
		{ "  x.mdx", "x.mdx" },
		{ ".mdx", "model.mdx" },
		{ std::string(150, 'n') + ".mdx", std::string(96, 'n') + ".mdx" },
		{ "con." + std::string(150, 'n') + ".mdx", "_con." + std::string(91, 'n') + ".mdx" },
	};
	for (const auto& [name, expected] : names) {
		CAPTURE(name);
		CHECK(target(name, "war3mapImported") == "war3mapImported\\" + expected);
	}
	CHECK(target("x.mdx", "") == "x.mdx");
	CHECK(target("x.mdx", "a/b") == "a\\b\\x.mdx");

	for (const std::string folder : { "..", "a\\..", "C:\\x", "\\x", "a\\", "war3map", "x.w3mod", "nul", "a~1" }) {
		CAPTURE(folder);
		ImportRequest request = world.request(model_naming({}), "x.mdx");
		request.model_folder = folder;
		CHECK_FALSE(model_import::plan_import(request, world.lookup()).has_value());
	}
	for (const std::string name : { "x.mdl", "x", "x.mdx.exe", "" }) {
		CAPTURE(name);
		CHECK_FALSE(model_import::plan_import(world.request(model_naming({}), name), world.lookup()).has_value());
	}
}

TEST_CASE("import plan: damaged and cut models are refused without a lookup") {
	mdx::MDX source;
	source.textures.push_back(mdx::Texture { .replaceable_id = 0, .file_name = "x.blp", .flags = 0 });
	source.global_sequences = { 100, 200 };
	decltype(source.attachments)::value_type attachment {};
	attachment.node.parent_id = -1;
	attachment.path = "Birth.mdl";
	source.attachments.push_back(attachment);
	const auto written = source.to_mdx(800);
	const Bytes whole(written.buffer.begin(), written.buffer.end());

	World world;
	for (std::size_t length = 0; length <= whole.size(); length++) {
		CAPTURE(length);
		world.asked.clear();
		const Bytes cut(whole.begin(), whole.begin() + length);
		const auto plan = model_import::plan_import(world.request(cut), world.lookup());
		// A cut between two chunks is still a model.
		CHECK(plan.has_value() == mdx::scan_textures(cut).has_value());
		if (!plan) {
			CHECK_FALSE(plan.error().empty());
			CHECK(world.asked.empty());
		}
	}

	Bytes wrong_magic = whole;
	wrong_magic[0] = 'X';
	Bytes two_chunks = model_naming({ "a.blp" });
	push_chunk(two_chunks, "TEXS", Bytes(268, 0));
	Bytes odd_size = bytes_of("MDLX");
	push_chunk(odd_size, "TEXS", Bytes(267, 0));
	// Its chunks add up, but the attachment inside the last one reads past the end.
	Bytes broken_chunk = model_naming({ "a.blp" });
	push_chunk(broken_chunk, "ATCH", Bytes(8, 0x7F));
	REQUIRE(mdx::scan_textures(broken_chunk).has_value());

	for (const Bytes& damaged : { Bytes(), bytes_of("MDL"), wrong_magic, two_chunks, odd_size, broken_chunk }) {
		world.asked.clear();
		const auto plan = model_import::plan_import(world.request(damaged), world.lookup());
		REQUIRE_FALSE(plan.has_value());
		CHECK_FALSE(plan.error().empty());
		CHECK(world.asked.empty());
	}
}

TEST_CASE("import plan: links and folders in the model folder are not read") {
	const ScratchFolder scratch("hostile");
	const fs::path folder = scratch.root / "model";
	scratch.write("outside\\secret.blp", blp("secret"));
	scratch.write("model\\plain.blp", blp("plain"));
	scratch.write("model\\big.blp", blp(std::string(100, 'b')));
	fs::create_directories(folder / "directory.blp");
	std::vector<std::string> names = { "plain.blp", "big.blp", "directory.blp" };
	std::vector<fs::path> links;

	const fs::path junction = folder / "junction";
	const std::string command = "mklink /J \"" + junction.string() + "\" \"" + (scratch.root / "outside").string() + "\" >nul 2>nul";
	if (std::system(command.c_str()) == 0) {
		links.push_back(junction);
		names.push_back("junction\\secret.blp");
	} else {
		WARN_MESSAGE(false, "skipped: no junction could be made");
	}
	std::error_code ec;
	fs::create_symlink(scratch.root / "outside" / "secret.blp", folder / "link.blp", ec);
	if (!ec) {
		links.push_back(folder / "link.blp");
		names.push_back("link.blp");
	} else {
		MESSAGE("skipped: no file symlink without the privilege");
	}
	fs::create_directory_symlink(scratch.root / "outside", folder / "dirlink", ec);
	if (!ec) {
		links.push_back(folder / "dirlink");
		names.push_back("dirlink\\secret.blp");
	} else {
		MESSAGE("skipped: no folder symlink without the privilege");
	}

	World world;
	ImportRequest request = world.request(model_naming(names));
	request.source = model_import::folder_file_source(folder);
	request.limits.texture = 50;
	const ImportPlan plan = world.plan(request);
	CHECK(row_of(plan, "plain.blp").state == RowState::will_copy);
	CHECK(row_of(plan, "big.blp").state == RowState::too_large);
	CHECK(row_of(plan, "directory.blp").state == RowState::missing);
	for (std::size_t i = 3; i < names.size(); i++) {
		CAPTURE(names[i]);
		const ImportRow& row = row_of(plan, names[i]);
		CHECK(row.state == RowState::bad_path);
		CHECK_FALSE(row.copy);
		CHECK_FALSE(row.source.has_value());
	}

	// The model folder itself may be a link: it is the one the user opened.
	if (!links.empty() && links.front() == junction) {
		const auto through = model_import::folder_file_source(junction).find({ .display = "secret.blp", .key = "secret.blp" });
		REQUIRE(through.has_value());
		CHECK(through->has_value());
	}
	// Removes the links alone, never what they point at.
	for (const fs::path& link : links) {
		fs::remove(link, ec);
	}
	CHECK(fs::exists(scratch.root / "outside" / "secret.blp"));
}

TEST_CASE("import plan: game lookup tries the stock layers of one view in order") {
	CHECK(
		game_layer_names("a\\b.blp", 'L', "enus", false)
		== std::vector<std::string> {
			"war3.w3mod:_tilesets/L.w3mod:a\\b.blp",
			"war3.w3mod:_locales/enus.w3mod:a\\b.blp",
			"war3.w3mod:a\\b.blp",
			"war3.w3mod:_deprecated.w3mod:a\\b.blp",
		}
	);
	CHECK(
		game_layer_names("x", 'A', "dede", true)
		== std::vector<std::string> {
			"war3.w3mod:_hd.w3mod:_tilesets/A.w3mod:x",
			"war3.w3mod:_hd.w3mod:x",
			"war3.w3mod:_tilesets/A.w3mod:x",
			"war3.w3mod:_locales/dede.w3mod:x",
			"war3.w3mod:x",
			"war3.w3mod:_deprecated.w3mod:x",
		}
	);

	const json::JSON no_aliases;
	std::vector<std::string> opened;
	const auto open = [&](const std::string& name) -> std::expected<BinaryReader, std::string> {
		opened.push_back(name);
		if (name == "war3.w3mod:_hd.w3mod:x") {
			return BinaryReader({ 1, 2, 3 });
		}
		return std::unexpected("no");
	};
	const auto found = find_game_file("x", 'L', "enus", true, no_aliases, open);
	REQUIRE(found.has_value());
	CHECK(found->buffer.size() == 3);
	CHECK(opened == std::vector<std::string> { "war3.w3mod:_hd.w3mod:_tilesets/L.w3mod:x", "war3.w3mod:_hd.w3mod:x" });
}

TEST_CASE("import plan: game lookup follows aliases whatever the case and slashes") {
	const std::string text = "[\r\n"
							 "{\"src\":\"Textures/Old.blp\",\"dest\":\"Textures/New.blp\"},\r\n"
							 "{\"src\":\"loop/a.blp\",\"dest\":\"loop/b.blp\"},\r\n"
							 "{\"src\":\"loop/b.blp\",\"dest\":\"loop/a.blp\"},\r\n"
							 "]\r\n";
	json::JSON aliases;
	aliases.load(BinaryReader(decltype(BinaryReader::buffer)(text.begin(), text.end())));
	REQUIRE(aliases.exists("textures\\old.blp"));

	std::vector<std::string> opened;
	const auto open = [&](const std::string& name) -> std::expected<BinaryReader, std::string> {
		opened.push_back(name);
		// The alias target exists only as .dds, as most stock ones do.
		if (name == "war3.w3mod:Textures\\New.dds") {
			return BinaryReader({ 7 });
		}
		return std::unexpected("no");
	};
	for (const std::string name : { "textures\\OLD.BLP", "Textures/Old.blp" }) {
		CAPTURE(name);
		opened.clear();
		const auto found = find_game_file(name, 'L', "enus", false, aliases, open);
		REQUIRE(found.has_value());
		CHECK(found->buffer.size() == 1);
		// The name's own four layers, the target's four, then the .dds up to the third.
		REQUIRE(opened.size() == 11);
		CHECK(opened[2] == "war3.w3mod:" + name);
		CHECK(opened[6] == "war3.w3mod:Textures\\New.blp");
	}

	opened.clear();
	CHECK_FALSE(find_game_file("loop\\a.blp", 'L', "enus", false, aliases, open).has_value());
	CHECK_FALSE(opened.empty());
	CHECK(opened.size() < 200);
}

TEST_CASE("import plan: game lookup never reads the map") {
	const ScratchFolder map("game_lookup_map");
	map.write("x.blp", blp("map"));
	Hierarchy game;
	game.map_directory = map.root;
	for (const bool hd : { false, true }) {
		game.hd = hd;
		CHECK(game.open_file("x.blp").has_value());
		CHECK_FALSE(game.open_game_file("x.blp", false).has_value());
		CHECK_FALSE(game.open_game_file("x.blp", true).has_value());
	}
}

TEST_CASE("import plan: game lookup does not read the game's local files") {
	const ScratchFolder install("local_install");
	install.write("Textures\\x.blp", blp("loose"));
	Hierarchy game;
	game.root_directory = install.root;
	game.local_files = true;
	CHECK(game.open_file("Textures\\x.blp").has_value());
	CHECK_FALSE(game.open_game_file("Textures\\x.blp", false).has_value());
	CHECK_FALSE(game.open_game_file("Textures\\x.blp", true).has_value());
}

TEST_CASE("import plan: game lookup agrees with open_file on an installed game (HIVEWE_BODY_CHECK_CASC)") {
#pragma warning(suppress : 4996) // getenv: read once on a single-threaded test.
	const char* const root = std::getenv("HIVEWE_BODY_CHECK_CASC");
	if (root == nullptr) {
		MESSAGE("skipped: HIVEWE_BODY_CHECK_CASC is not set");
		return;
	}
	const ScratchFolder map("installed_map");
	Hierarchy game;
	REQUIRE(game.open_casc(fs::path(root)));
	game.map_directory = map.root;
	game.local_files = false;
	game.teen = false;
	std::size_t found = 0;
	const std::vector<std::string> paths = {
		"Textures\\white.blp",
		"textures/WHITE.blp",
		"ReplaceableTextures\\TeamColor\\TeamColor00.blp",
		"ReplaceableTextures\\EnvironmentMap.dds",
		"Units\\Human\\Footman\\Footman.mdx",
		"Textures\\Cliff0.blp",
		"Textures\\GenericGlow1.blp",
		"war3mapImported\\nothing.blp",
	};
	for (const std::string& path : paths) {
		for (const bool hd : { false, true }) {
			CAPTURE(path);
			CAPTURE(hd);
			game.hd = hd;
			const auto expected = game.open_file(path);
			// The view asked for, not the setting.
			game.hd = !hd;
			const auto actual = game.open_game_file(path, hd);
			REQUIRE(actual.has_value() == expected.has_value());
			if (actual) {
				CHECK(actual->buffer == expected->buffer);
				found++;
			}
			const std::string result = actual ? std::to_string(actual->buffer.size()) + " bytes" : "absent";
			MESSAGE(path << (hd ? " HD: " : " SD: ") << result);
		}
	}
	MESSAGE("game files compared: " << found);
	CHECK(found > 0);

	// Through the production lookup: stock names, one of which 3.0.1 holds only as .dds and one only behind an alias.
	ImportRequest request;
	request.model_name = "m.mdx";
	request.model_bytes = model_naming({ "Textures\\GenericGlow1.blp", "Textures/Cliff0.blp", "Textures\\NoSuchTexture.blp" });
	const auto plan = model_import::plan_import(request, model_import::hierarchy_lookup(map.root, game));
	REQUIRE(plan.has_value());
	CHECK(row_of(*plan, "textures\\genericglow1.blp").state == RowState::game_file);
	CHECK(row_of(*plan, "textures\\cliff0.blp").state == RowState::game_file);
	CHECK(row_of(*plan, "textures\\nosuchtexture.blp").state == RowState::missing);

	// The local files and teen settings take no stock file away, so no folder copy is mistaken for a new file.
	const std::vector<std::string> stock = {
		"Textures\\Clouds8x8.blp", "Textures\\Cliff0.blp", "Textures\\GenericGlow1.dds",
		"Units\\Creeps\\GrizzlyBear\\BrownBear.dds", "Units\\Human\\Footman\\Footman.mdx",
	};
	for (const std::string& path : stock) {
		for (const bool view : { false, true }) {
			CAPTURE(path);
			CAPTURE(view);
			game.local_files = false;
			game.teen = false;
			const auto plain = game.open_game_file(path, view);
			REQUIRE(plain.has_value());
			for (const bool local : { false, true }) {
				for (const bool teen : { false, true }) {
					game.local_files = local;
					game.teen = teen;
					const auto other = game.open_game_file(path, view);
					REQUIRE(other.has_value());
					CHECK(other->buffer == plain->buffer);
				}
			}
		}
	}
}

TEST_CASE("import plan: planning time with an installed game (HIVEWE_BODY_CHECK_CASC)") {
#pragma warning(suppress : 4996) // getenv: read once on a single-threaded test.
	const char* const root = std::getenv("HIVEWE_BODY_CHECK_CASC");
	if (root == nullptr) {
		MESSAGE("skipped: HIVEWE_BODY_CHECK_CASC is not set");
		return;
	}
	Hierarchy game;
	REQUIRE(game.open_casc(fs::path(root)));

	// The first 20 textures that stock HD hero and unit models name, as .dds, which is how the game holds them.
	std::vector<std::string> names;
	std::set<std::string> listed;
	for (const char* unit : { "HeroPaladin", "HeroArchMage", "HeroMountainKing", "Footman", "Knight", "Rifleman", "Peasant", "Priest" }) {
		const auto file = game.open_game_file(std::format("Units\\Human\\{}\\{}.mdx", unit, unit), true);
		if (!file) {
			continue;
		}
		const auto entries = mdx::scan_textures(Bytes(file->buffer.begin(), file->buffer.end()));
		REQUIRE(entries.has_value());
		for (const mdx::RawTexture& entry : *entries) {
			std::string name = entry.name_bytes.substr(0, entry.name_bytes.rfind('.')) + ".dds";
			std::ranges::replace(name, '/', '\\');
			if (names.size() < 20 && entry.replaceable_id == 0 && !entry.name_bytes.empty() && game.open_game_file(name, true)
				&& listed.insert(name).second) {
				names.push_back(name);
			}
		}
	}
	REQUIRE(names.size() == 20);

	const ScratchFolder map("timing_map");
	const ScratchFolder none("timing_none");
	const ScratchFolder same("timing_same");
	const ScratchFolder changed("timing_changed");
	std::uint64_t total = 0;
	for (const std::string& name : names) {
		const auto file = game.open_game_file(name, true);
		Bytes bytes(file->buffer.begin(), file->buffer.end());
		total += bytes.size();
		same.write(name, bytes);
		bytes.back() ^= 1;
		changed.write(name, bytes);
	}
	MESSAGE("20 textures, " << total << " bytes");

	ImportRequest request;
	request.model_name = "m.mdx";
	request.model_bytes = model_naming(names);
	const std::vector<std::pair<std::string, const ScratchFolder*>> cases = {
		{ "none in the model folder", &none },
		{ "all in the folder, the game's HD bytes", &same },
		{ "all in the folder, other bytes", &changed },
	};
	for (const auto& [what, folder] : cases) {
		request.source = model_import::folder_file_source(folder->root);
		for (int run = 1; run <= 3; run++) {
			const auto start = std::chrono::steady_clock::now();
			const auto plan = model_import::plan_import(request, model_import::hierarchy_lookup(map.root, game));
			const std::chrono::duration<double, std::milli> elapsed = std::chrono::steady_clock::now() - start;
			REQUIRE(plan.has_value());
			MESSAGE(what << ", run " << run << ": " << elapsed.count() << " ms, " << plan->files_to_copy << " files to copy");
		}
	}
}
