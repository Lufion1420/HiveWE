#define DOCTEST_CONFIG_USE_STD_HEADERS
#include <doctest/doctest.h>

import std;
import types;
import no_init_allocator;
import AssetUsage;
import BinaryReader;
import Doodads;
import Hierarchy;
import INI;
import ImportObject;
import ModificationTables;
import ObjectIds;
import SLK;

namespace fs = std::filesystem;

// Asana 1220970799990460, Import to Map: the new doodad or destructible, its id, and the readers of its model path.

namespace {
	using model_import::NewObject;
	using model_import::ObjectKind;
	using Fields = std::vector<std::pair<std::string, std::string>>;

	/// A stock-like table: every column the import writes, with base values it has to override, and one it must keep.
	slk::SLK base_table(const std::string& id, const std::string& category) {
		slk::SLK table;
		table.add_row(id);
		for (const auto& [column, value] : Fields {
				 { "name", "Base" },
				 { "file", "Doodads\\Base\\Base" },
				 { "numvar", "3" },
				 { "category", category },
				 { "tilesets", "L" },
				 { "texid", "31" },
				 { "texfile", "ReplaceableTextures\\Base\\Base" },
				 { "lightweight", "1" },
				 { "pathtex", "PathTextures\\2x2Default.tga" },
			 }) {
			table.add_column(column);
			table.base_data[id][column] = value;
		}
		return table;
	}

	ini::INI categories() {
		ini::INI world;
		world.set_whole_data("DoodadCategories", "O", "Props");
		world.set_whole_data("DoodadCategories", "E", "Environment");
		world.set_whole_data("DestructibleCategories", "D", "Destructibles");
		return world;
	}

	/// The meta rows of the fields the import writes, with the ids of the stock meta tables.
	slk::SLK meta_table(const ObjectKind kind) {
		const bool doodad = kind == ObjectKind::doodad;
		std::vector<std::array<std::string, 3>> rows = {
			{ doodad ? "dnam" : "bnam", "Name", "string" },
			{ doodad ? "dfil" : "bfil", "file", "model" },
			{ doodad ? "dvar" : "bvar", "numVar", "int" },
			{ doodad ? "dcat" : "bcat", "category", doodad ? "doodadCategory" : "destructableCategory" },
			{ doodad ? "dtil" : "btil", "tilesets", "tilesetList" },
		};
		if (!doodad) {
			rows.push_back({ "btxi", "texID", "int" });
			rows.push_back({ "btxf", "texFile", "texture" });
			rows.push_back({ "blit", "lightweight", "bool" });
		}
		slk::SLK meta;
		for (const auto& [id, field, type] : rows) {
			meta.add_row(id);
			meta.set_shadow_data("field", id, field);
			meta.set_shadow_data("type", id, type);
			// The doodad reader numbers the column of a repeating field; the stock rows of these fields do not repeat.
			meta.set_shadow_data("repeat", id, "0");
		}
		meta.build_meta_map();
		return meta;
	}

	struct Tables {
		slk::SLK doodads = base_table("LOsp", "O");
		slk::SLK destructibles = base_table("LTbr", "D");
		ini::INI world = categories();
		int inserts = 0;

		std::expected<void, std::string> create(const NewObject& object) {
			return model_import::create_imported_object(object, doodads, destructibles, world, [this](const std::function<void()>& add) {
				inserts++;
				add();
			});
		}

		std::string state() const {
			return std::format(
				"{} {} {} {}",
				doodads.rows(),
				destructibles.rows(),
				doodads.serialized_shadow_data(),
				destructibles.serialized_shadow_data()
			);
		}
	};

	NewObject new_object(const ObjectKind kind, const std::string& id) {
		return NewObject {
			.kind = kind,
			.id = id,
			.base_id = kind == ObjectKind::doodad ? "LOsp" : "LTbr",
			.model_path = "war3mapImported\\Fire.v2.mdx",
			.name = "Fire v2",
			.category = kind == ObjectKind::doodad ? "E" : "D",
		};
	}

	/// Writes the table's object data and loads it over a fresh copy of the base table.
	std::vector<u8> check_round_trip(
		const slk::SLK& table,
		const slk::SLK& base,
		const slk::SLK& meta,
		const NewObject& object,
		const bool optional_ints
	) {
		CHECK(collect_save_modification_file_errors(table, meta, optional_ints).empty());
		const std::vector<u8> bytes = build_modification_file_buffer(table, meta, optional_ints, false);
		slk::SLK loaded = base;
		BinaryReader reader(decltype(BinaryReader::buffer)(bytes.begin(), bytes.end()));
		REQUIRE(load_modification_file_reader(reader, loaded, meta, optional_ints).has_value());
		REQUIRE(loaded.row_headers.contains(object.id));
		CHECK(loaded.data("oldid", object.id) == object.base_id);
		for (const auto& [field, value] :
			 model_import::new_object_fields(object.kind, object.model_path, object.name, object.category)) {
			CAPTURE(field);
			CHECK(loaded.data(field, object.id) == value);
		}
		return bytes;
	}
}

TEST_CASE("import object: the suggested id follows the Object Editor and can skip a second table") {
	slk::SLK table;
	CHECK(next_sequential_custom_id(table) == "A000");
	CHECK(next_sequential_custom_id(table, "LOsp") == "L000");
	CHECK(next_sequential_custom_id(table, "h005") == "h000");
	CHECK(next_sequential_custom_id(table, "") == "A000");

	for (const char* id : { "h000", "B000", "B001", "B003", "L000" }) {
		table.add_row(id);
	}
	// h000 and L000 are rows without an oldid, so only B002 and h007 name a letter.
	table.shadow_data["h007"]["oldid"] = "hfoo";
	table.shadow_data["B003"]["oldid"] = "hfoo";
	table.shadow_data["A000"]["name"] = "no oldid";
	CHECK(next_sequential_custom_id(table) == "B002");
	// The lowest custom letter wins over the source's, unless the source is such an id itself.
	CHECK(next_sequential_custom_id(table, "LOsp") == "B002");
	CHECK(next_sequential_custom_id(table, "h000") == "h001");

	slk::SLK other;
	other.add_row("B002");
	other.add_row("B004");
	CHECK(next_sequential_custom_id(table, std::nullopt, &other) == "B005");
	CHECK(next_sequential_custom_id(table) == "B002");

	slk::SLK full;
	for (int i = 0; i < 1000; i++) {
		full.add_row(std::format("A{:03d}", i));
	}
	CHECK(next_sequential_custom_id(full).empty());
	CHECK(next_sequential_custom_id(slk::SLK(), "AEfk", &full).empty());
}

TEST_CASE("import object: an id has to be unknown to doodads and destructibles") {
	Tables tables;
	CHECK(id_free_for_doodads("L000", tables.doodads, tables.destructibles));
	for (const std::string id : { "LOsp", "LTbr", "L00", "L0000", "L-00", "L 00", "\xC3\x84" "B12", "" }) {
		CAPTURE(id);
		CHECK_FALSE(id_free_for_doodads(id, tables.doodads, tables.destructibles));
	}
	for (slk::SLK* table : { &tables.doodads, &tables.destructibles }) {
		slk::SLK before = *table;
		table->add_row("L000");
		CHECK_FALSE(id_free_for_doodads("L000", tables.doodads, tables.destructibles));
		*table = before;
		table->shadow_data["L000"]["name"] = "left over";
		CHECK_FALSE(id_free_for_doodads("L000", tables.doodads, tables.destructibles));
		*table = before;
		table->raw_modifications["L000"] = {};
		CHECK_FALSE(id_free_for_doodads("L000", tables.doodads, tables.destructibles));
		*table = before;
	}
	CHECK(id_free_for_doodads("L000", tables.doodads, tables.destructibles));
}

TEST_CASE("import object: the fields a new object does not take from its base") {
	CHECK(model_import::default_object_base(ObjectKind::doodad) == "LOsp");
	CHECK(model_import::default_object_base(ObjectKind::destructible) == "LTbr");
	CHECK(
		model_import::new_object_fields(ObjectKind::doodad, "war3mapImported/Fire.v2.MDX", "Fire v2", "E")
		== Fields {
			{ "name", "Fire v2" },
			{ "file", "war3mapImported\\Fire.v2.mdl" },
			{ "numvar", "1" },
			{ "category", "E" },
			{ "tilesets", "*" },
		}
	);
	CHECK(
		model_import::new_object_fields(ObjectKind::destructible, "war3mapImported\\a.mdx", "a", "D")
		== Fields {
			{ "name", "a" },
			{ "file", "war3mapImported\\a.mdl" },
			{ "numvar", "1" },
			{ "category", "D" },
			{ "tilesets", "*" },
			{ "texid", "0" },
			{ "texfile", "" },
			{ "lightweight", "0" },
		}
	);
	// A model the map already names .mdl keeps its spelling.
	CHECK(model_import::new_object_fields(ObjectKind::doodad, "x\\y.mdl", "y", "E")[1].second == "x\\y.mdl");
}

TEST_CASE("import object: a doodad and a destructible are copies of their base with the import's fields") {
	for (const ObjectKind kind : { ObjectKind::doodad, ObjectKind::destructible }) {
		const bool doodad = kind == ObjectKind::doodad;
		CAPTURE(doodad);
		Tables tables;
		const NewObject object = new_object(kind, "L000");
		slk::SLK& table = doodad ? tables.doodads : tables.destructibles;
		const slk::SLK base = table;
		const auto result = model_import::create_imported_object(
			object,
			tables.doodads,
			tables.destructibles,
			tables.world,
			[&](const std::function<void()>& add) {
				tables.inserts++;
				// A view reads the row as soon as the insert ends: nothing before, everything after.
				CHECK_FALSE(table.row_headers.contains("L000"));
				add();
				CHECK(table.data("category", "L000") == object.category);
				CHECK(table.data("oldid", "L000") == object.base_id);
				CHECK(table.shadow_data.at("L000").contains("file"));
			}
		);
		REQUIRE_MESSAGE(result.has_value(), (result ? std::string() : result.error()));
		CHECK(tables.inserts == 1);
		CHECK((doodad ? tables.destructibles : tables.doodads).rows() == 1);
		CHECK(table.rows() == 2);
		CHECK(table.column_headers.size() == base.column_headers.size());
		CHECK(table.data("name", "L000") == "Fire v2");
		CHECK(table.data("file", "L000") == "war3mapImported\\Fire.v2.mdl");
		CHECK(table.data("numvar", "L000") == "1");
		CHECK(table.data("tilesets", "L000") == "*");
		CHECK(table.data("pathtex", "L000") == "PathTextures\\2x2Default.tga");
		CHECK(table.data("texid", "L000") == (doodad ? "31" : "0"));
		CHECK(table.data("texfile", "L000") == (doodad ? "ReplaceableTextures\\Base\\Base" : ""));
		CHECK(table.data("lightweight", "L000") == (doodad ? "1" : "0"));
		// The base is untouched.
		CHECK(table.base_data.at(object.base_id) == base.base_data.at(object.base_id));
		CHECK_FALSE(table.shadow_data.contains(object.base_id));

		const std::vector<u8> bytes = check_round_trip(table, base, meta_table(kind), object, doodad);
		const std::string_view text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
		using Ids = std::vector<std::string_view>;
		for (const std::string_view id : doodad ? Ids { "dnam", "dfil", "dvar", "dcat", "dtil" }
												: Ids { "bnam", "bfil", "bvar", "btil", "btxi", "btxf", "blit" }) {
			CAPTURE(id);
			CHECK(text.contains(id));
		}

		// The model the object names is the file the import copied, dot in its name and all.
		CHECK(variation_model_path(table.data("file", "L000"), table.data("numvar", "L000"), 0) == fs::path(object.model_path));
	}
}

TEST_CASE("import object: a base value that the import also wants stays, and a custom base passes its edits on") {
	Tables tables;
	tables.destructibles.base_data["LTbr"]["numvar"] = "1";
	NewObject object = new_object(ObjectKind::destructible, "L000");
	REQUIRE(tables.create(object).has_value());
	CHECK_FALSE(tables.destructibles.shadow_data.at("L000").contains("numvar"));
	CHECK(tables.destructibles.data("numvar", "L000") == "1");

	tables.destructibles.set_shadow_data("pathtex", "L000", "none");
	object.id = "L001";
	object.base_id = "L000";
	object.name = "Second";
	REQUIRE(tables.create(object).has_value());
	CHECK(tables.destructibles.data("pathtex", "L001") == "none");
	CHECK(tables.destructibles.data("name", "L001") == "Second");
	// As the Object Editor does it, the stock base stays on record.
	CHECK(tables.destructibles.data("oldid", "L001") == "LTbr");
}

TEST_CASE("import object: refusals change nothing") {
	Tables tables;
	tables.destructibles.add_row("L001");
	tables.doodads.add_row("L002");
	const std::string before = tables.state();
	std::vector<NewObject> refused;
	for (const std::string id : { "L00", "L0000", "L-00", "\xC3\x84" "B12", "", "LOsp", "LTbr", "L001", "L002" }) {
		refused.push_back(new_object(ObjectKind::doodad, id));
		refused.push_back(new_object(ObjectKind::destructible, id));
	}
	const auto with = [&](const ObjectKind kind, std::string NewObject::* member, const std::string& value) {
		NewObject object = new_object(kind, "L000");
		object.*member = value;
		refused.push_back(object);
	};
	with(ObjectKind::doodad, &NewObject::base_id, "none");
	// A base from the other table.
	with(ObjectKind::doodad, &NewObject::base_id, "LTbr");
	with(ObjectKind::destructible, &NewObject::base_id, "LOsp");
	with(ObjectKind::doodad, &NewObject::category, "");
	with(ObjectKind::doodad, &NewObject::category, "Ox");
	with(ObjectKind::doodad, &NewObject::category, "D");
	with(ObjectKind::destructible, &NewObject::category, "O");
	with(ObjectKind::destructible, &NewObject::category, "Dx");
	with(ObjectKind::doodad, &NewObject::model_path, "");
	with(ObjectKind::doodad, &NewObject::model_path, "a.blp");

	for (const NewObject& object : refused) {
		CAPTURE(object.id);
		CAPTURE(object.base_id);
		CAPTURE(object.category);
		CAPTURE(object.model_path);
		const auto result = tables.create(object);
		REQUIRE_FALSE(result.has_value());
		CHECK_FALSE(result.error().empty());
	}
	CHECK(tables.inserts == 0);
	CHECK(tables.state() == before);

	// Without the category section there is no category.
	tables.world = ini::INI();
	CHECK_FALSE(tables.create(new_object(ObjectKind::doodad, "L000")).has_value());
	CHECK(tables.inserts == 0);
}

TEST_CASE("import object: a variation's model path ends in .mdx whatever the file field says") {
	CHECK(variation_model_path("a\\b.mdl", "1", 0) == fs::path("a\\b.mdx"));
	CHECK(variation_model_path("a\\b.mdx", "1", 3) == fs::path("a\\b.mdx"));
	CHECK(variation_model_path("a\\b", "1", 0) == fs::path("a\\b.mdx"));
	CHECK(variation_model_path("a\\b", "3", 2) == fs::path("a\\b2.mdx"));
	CHECK(variation_model_path("a\\b.mdl", "3", 0) == fs::path("a\\b0.mdx"));
	// A dot inside the name is part of the name.
	CHECK(variation_model_path("war3mapImported\\Fire.v2.mdl", "1", 0) == fs::path("war3mapImported\\Fire.v2.mdx"));
	CHECK(variation_model_path("a\\Fire.v2.mdl", "3", 1) == fs::path("a\\Fire.v21.mdx"));
}

TEST_CASE("import object: the Asset Manager counts the copied .mdx as used by the object that names it .mdl") {
	const fs::path map = fs::temp_directory_path() / "hivewe_import_object_test";
	std::error_code ec;
	fs::remove_all(map, ec);
	fs::create_directories(map / "war3mapImported");
	for (const char* name : { "Fire.v2.mdx", "Other.mdx" }) {
		std::ofstream(map / "war3mapImported" / name, std::ios::binary) << "x";
	}
	for (const ObjectKind kind : { ObjectKind::doodad, ObjectKind::destructible }) {
		Tables tables;
		REQUIRE(tables.create(new_object(kind, "L000")).has_value());
		AssetUsageRequest request;
		request.map_folder = map / "";
		add_object_references(request.references, kind == ObjectKind::doodad ? tables.doodads : tables.destructibles, true);
		const std::vector<FileUsage> files = find_file_usage(request);
		REQUIRE(files.size() == 2);
		for (const FileUsage& file : files) {
			CAPTURE(file.path);
			CHECK(file.used_by.contains("L000") == (file.path == "war3mapImported/Fire.v2.mdx"));
		}
	}
	fs::remove_all(map, ec);
}

TEST_CASE("import object: stock tables of an installed game take the new object (HIVEWE_BODY_CHECK_CASC)") {
#pragma warning(suppress : 4996) // getenv: read once on a single-threaded test.
	const char* const root = std::getenv("HIVEWE_BODY_CHECK_CASC");
	if (root == nullptr) {
		MESSAGE("skipped: HIVEWE_BODY_CHECK_CASC is not set");
		return;
	}
	hierarchy.local_files = false;
	REQUIRE(hierarchy.open_casc(fs::path(root)));
	hierarchy.local_files = false;
	const ini::INI world("UI/WorldEditData.txt");

	// As stock_object_data loads them, without the string substitutions.
	slk::SLK doodads("Doodads/Doodads.slk");
	slk::SLK doodad_meta("Doodads/DoodadMetaData.slk");
	doodad_meta.build_meta_map();
	doodads.merge(ini::INI("Doodads/DoodadSkins.txt"), doodad_meta, true);
	slk::SLK destructibles("Units/DestructableData.slk");
	slk::SLK destructible_meta("Units/DestructableMetaData.slk");
	destructible_meta.build_meta_map();
	destructibles.merge(ini::INI("Units/DestructableSkin.txt"), destructible_meta, true);

	for (const ObjectKind kind : { ObjectKind::doodad, ObjectKind::destructible }) {
		const bool doodad = kind == ObjectKind::doodad;
		CAPTURE(doodad);
		slk::SLK& table = doodad ? doodads : destructibles;
		const slk::SLK base = table;
		// The suggested id is free in both tables: the second object does not take the first one's.
		const slk::SLK& other = doodad ? destructibles : doodads;
		NewObject object = new_object(kind, next_sequential_custom_id(table, model_import::default_object_base(kind), &other));
		CHECK(object.id == (doodad ? "L000" : "L001"));
		object.base_id = model_import::default_object_base(kind);
		REQUIRE(table.base_data.contains(object.base_id));
		object.category = table.data("category", object.base_id);
		const auto insert = [](const std::function<void()>& add) {
			add();
		};
		const auto result = model_import::create_imported_object(object, doodads, destructibles, world, insert);
		REQUIRE_MESSAGE(result.has_value(), (result ? std::string() : result.error()));
		// Every field is a stock column: none appears behind the table model's back.
		CHECK(table.column_headers.size() == base.column_headers.size());
		check_round_trip(table, base, doodad ? doodad_meta : destructible_meta, object, doodad);
		const std::string what = doodad ? "doodad " : "destructible ";
		MESSAGE(what << object.id << " created from " << object.base_id << ", category " << object.category);
	}
}
