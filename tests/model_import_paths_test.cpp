#define DOCTEST_CONFIG_USE_STD_HEADERS
#include <doctest/doctest.h>

import std;
import BinaryReader;
import Imports;
import MapImportPaths;
import MDX;
import MdxTexturePaths;
import ModelTextureSource;

namespace fs = std::filesystem;

// Asana 1220970799990460, Import to Map: the texture names read from and written into MDX bytes, and the paths an import may write in a
// map folder. Both inputs come from a model file, so both are untrusted.

namespace {
	using map_import::FileRole;
	using Refusal = map_import::PathRefusal::Kind;
	using Bytes = std::vector<std::uint8_t>;

	void push_u32(Bytes& out, const std::uint32_t value) {
		for (int shift = 0; shift < 32; shift += 8) {
			out.push_back(static_cast<std::uint8_t>(value >> shift));
		}
	}

	void push_text(Bytes& out, const std::string_view text) {
		out.insert(out.end(), text.begin(), text.end());
	}

	/// A chunk whose declared size need not match its body.
	Bytes chunk(const std::string_view tag, const std::uint32_t declared_size, const Bytes& body) {
		Bytes out;
		push_text(out, tag);
		push_u32(out, declared_size);
		out.insert(out.end(), body.begin(), body.end());
		return out;
	}

	Bytes chunk(const std::string_view tag, const Bytes& body) {
		return chunk(tag, static_cast<std::uint32_t>(body.size()), body);
	}

	Bytes mdx_file(const std::vector<Bytes>& chunks) {
		Bytes out;
		push_text(out, "MDLX");
		for (const Bytes& part : chunks) {
			out.insert(out.end(), part.begin(), part.end());
		}
		return out;
	}

	Bytes texture_entry(const std::uint32_t replaceable_id, const std::string_view name, const std::uint32_t flags = 0) {
		Bytes out;
		push_u32(out, replaceable_id);
		push_text(out, name);
		out.resize(4 + 260, 0);
		push_u32(out, flags);
		return out;
	}

	Bytes joined(const std::vector<Bytes>& parts) {
		Bytes out;
		for (const Bytes& part : parts) {
			out.insert(out.end(), part.begin(), part.end());
		}
		return out;
	}

	Bytes version_chunk() {
		Bytes body;
		push_u32(body, 800);
		return chunk("VERS", body);
	}

	/// The texture slots of an HD material (diffuse, normal, ORM, emissive, team colour, environment) between other chunks, one of
	/// them of odd size.
	Bytes hd_model() {
		return mdx_file({
			version_chunk(),
			chunk("ZZZZ", Bytes(5, 0xAB)),
			chunk(
				"TEXS",
				joined({
					texture_entry(0, "Textures\\Hero_diffuse.blp", 3),
					texture_entry(0, "Textures\\Hero_normal.dds"),
					texture_entry(0, "Textures\\Hero_orm.dds"),
					texture_entry(0, "Textures\\Hero_emissive.dds"),
					texture_entry(1, ""),
					texture_entry(0, "ReplaceableTextures\\EnvironmentMap.dds"),
				})
			),
			chunk("YYYY", Bytes {}),
		});
	}

	std::vector<std::string> model_reader_names(const Bytes& bytes, std::vector<std::uint32_t>& replaceable_ids) {
		BinaryReader reader(decltype(BinaryReader::buffer)(bytes.begin(), bytes.end()));
		const mdx::MDX model(reader);
		std::vector<std::string> names;
		for (const mdx::Texture& texture : model.textures) {
			names.push_back(texture.file_name.string());
			replaceable_ids.push_back(texture.replaceable_id);
		}
		return names;
	}

	void check_refused(const std::string& path, const Refusal kind, const FileRole role = FileRole::texture) {
		CAPTURE(path);
		const auto result = map_import::validate_map_path(path, role);
		REQUIRE_FALSE(result.has_value());
		CHECK(result.error().kind == kind);
		CHECK_FALSE(result.error().reason.empty());
	}
}

TEST_CASE("import paths: staying inside the model folder is not enough to write into a map") {
	const fs::path root = fs::temp_directory_path() / "hivewe_model_import_paths_test";
	// The prefix makes Windows take device and short-name spellings literally, so the files can be made and removed.
	const fs::path literal = fs::path(L"\\\\?\\" + root.wstring());
	std::error_code ec;
	fs::remove_all(literal, ec);
	fs::create_directories(root);
	std::ofstream(literal / "WAR3MA~1.W3I", std::ios::binary) << "short name";
	std::ofstream(literal / "CON.blp", std::ios::binary) << "device";

	// The preview's containment rule serves both names.
	const ModelTextureSource source = ModelTextureSource::beside(root / "effect.mdx");
	CHECK(source.find("WAR3MA~1.W3I").has_value());
	if (fs::is_regular_file(root / "CON.blp", ec)) {
		CHECK(source.find("CON.blp").has_value());
	} else {
		MESSAGE("skipped: this Windows resolves CON.blp in a folder to the console device");
	}

	CHECK_FALSE(map_import::validate_map_path("WAR3MA~1.W3I", FileRole::texture).has_value());
	CHECK_FALSE(map_import::validate_map_path("CON.blp", FileRole::texture).has_value());

	fs::remove_all(literal, ec);
}

TEST_CASE("import paths: accepted paths are backslash separated and have a lowercase key") {
	struct Accepted {
		std::string input;
		std::string display;
		std::string key;
		FileRole role = FileRole::texture;
	};
	const std::vector<Accepted> accepted = {
		{ "FI105_fire01_1.blp", "FI105_fire01_1.blp", "fi105_fire01_1.blp" },
		{ "Textures\\x.blp", "Textures\\x.blp", "textures\\x.blp" },
		{ "war3mapImported\\a.mdx", "war3mapImported\\a.mdx", "war3mapimported\\a.mdx", FileRole::model },
		{ "WAR3MAPIMPORTED/Sub/a.Blp", "WAR3MAPIMPORTED\\Sub\\a.Blp", "war3mapimported\\sub\\a.blp" },
		{ "a/b.dds", "a\\b.dds", "a\\b.dds" },
		{ "A.TGA", "A.TGA", "a.tga" },
		{ "Fire Ball.MDX", "Fire Ball.MDX", "fire ball.mdx", FileRole::model },
		{ "x (1)[2]+,'&!#@$%=-_.v2.blp", "x (1)[2]+,'&!#@$%=-_.v2.blp", "x (1)[2]+,'&!#@$%=-_.v2.blp" },
		// Not device names and not map files, only close to them.
		{ "console.blp", "console.blp", "console.blp" },
		{ "com10.blp", "com10.blp", "com10.blp" },
		{ "nul_.blp", "nul_.blp", "nul_.blp" },
		{ "my war3map.blp", "my war3map.blp", "my war3map.blp" },
	};
	for (const Accepted& entry : accepted) {
		CAPTURE(entry.input);
		const auto result = map_import::validate_map_path(entry.input, entry.role);
		REQUIRE(result.has_value());
		CHECK(result->display == entry.display);
		CHECK(result->key == entry.key);
	}
}

TEST_CASE("import paths: paths that may not be written are refused") {
	const std::vector<std::string> refused = {
		// Leaving the map folder, or not a plain relative path.
		"",
		"..\\x.blp",
		"a\\..\\x.blp",
		"a\\.\\x.blp",
		".\\x.blp",
		"a\\...\\x.blp",
		"C:\\x.blp",
		"C:x.blp",
		"\\x.blp",
		"/x.blp",
		"\\\\srv\\s\\x.blp",
		"\\\\?\\C:\\x.blp",
		"x.blp:ads",
		"x.blp::$DATA",
		"a\\\\b.blp",
		"a//b.blp",
		"x.blp\\",
		// Spellings Windows changes.
		"x.blp.",
		"x.blp ",
		" x.blp",
		"a\\ y\\x.blp",
		"a \\x.blp",
		"a.\\x.blp",
		"WAR3MA~1.W3I",
		"FIREBA~1.BLP",
		// Device names.
		"CON.blp",
		"con .blp",
		"Con.tar.blp",
		"PRN.tga",
		"AUX",
		"NUL.mdx",
		"COM0.blp",
		"com9.blp",
		"Lpt9.dds",
		"CONIN$.blp",
		"conout$.blp",
		"CLOCK$.blp",
		"nul\\x.blp",
		"a\\aux.d\\x.blp",
		// Characters outside the allowed set.
		"x*.blp",
		"x?.blp",
		"x\".blp",
		"x<.blp",
		"x>.blp",
		"x|.blp",
		"x^.blp",
		"x;.blp",
		"x{.blp",
		"x\t.blp",
		"x\n.blp",
		"x\x7F.blp",
		"\xC3\xB6.blp", // o-umlaut, UTF-8
		"\xF6.blp", // o-umlaut, code page byte
		std::string("x.blp\0y.blp", 11),
		std::string("x.blp\0", 6),
		// Files of the map itself.
		"war3map.w3e",
		"War3Map.LUA",
		"scripts\\war3map.lua",
		"war3mapSkin.txt",
		"sub\\war3map.j",
		"sub/war3map.blp",
		"war3mapMap.blp",
		"war3mapPreview.tga",
		"war3mapImported.blp",
		"war3mapImported2\\a.blp",
		"war3mapImported\\war3map.w3i",
		"a\\war3mapImported\\b.blp",
		"(listfile)",
		"(Attributes)",
		"a\\(signature)",
		"conversation.JSON",
		"a\\conversation.json",
		".git\\config",
		"a\\.SVN\\b.blp",
		"x.hivewe-tmp",
		"x.blp.HIVEWE-TMP",
		"a.hivewe-tmp\\x.blp",
		// Game data overrides.
		"_hd.w3mod\\x.blp",
		"Custom_V1.W3MOD\\x.blp",
	};
	for (const std::string& path : refused) {
		check_refused(path, Refusal::bad_path);
	}
	check_refused("..\\x.mdx", Refusal::bad_path, FileRole::model);
	check_refused("war3map.mdx", Refusal::bad_path, FileRole::model);
}

TEST_CASE("import paths: every name HiveWE keeps out of war3map.imp is refused") {
	const Imports imports;
	CHECK_FALSE(imports.blacklist.empty());
	for (const std::string& name : imports.blacklist) {
		check_refused(name, Refusal::bad_path);
		check_refused("war3mapImported\\" + name, Refusal::bad_path);
	}
}

TEST_CASE("import paths: only models and textures of the supported types") {
	for (const std::string path : { "x.tif", "x.exe", "x", ".blp", "a\\.mdx", "x.blp.exe", "x.mdx", "x.mdl", "x.blpx", "a.blp\\x" }) {
		check_refused(path, Refusal::not_supported, FileRole::texture);
	}
	for (const std::string path : { "x.blp", "x.dds", "x.tga", "x.mdl", "x", ".mdx", "x.mdx.exe" }) {
		check_refused(path, Refusal::not_supported, FileRole::model);
	}
}

TEST_CASE("import paths: length and depth limits") {
	const auto accepts = [](const std::string& path) {
		return map_import::validate_map_path(path, FileRole::texture).has_value();
	};

	const std::string longest_name = std::string(96, 'b') + ".blp";
	CHECK(accepts(longest_name));
	check_refused("b" + longest_name, Refusal::bad_path);
	CHECK(accepts(std::string(100, 'a') + "\\x.blp"));
	check_refused(std::string(101, 'a') + "\\x.blp", Refusal::bad_path);

	const std::string longest_path = std::string(99, 'a') + "\\" + longest_name;
	REQUIRE(longest_path.size() == 200);
	CHECK(accepts(longest_path));
	check_refused("a" + longest_path, Refusal::bad_path);

	std::string deepest;
	for (int i = 0; i < 7; i++) {
		deepest += "a\\";
	}
	CHECK(accepts(deepest + "x.blp"));
	check_refused("a\\" + deepest + "x.blp", Refusal::bad_path);
}

TEST_CASE("import paths: the TEXS scan reads what the model reader reads") {
	const Bytes bytes = hd_model();
	const auto textures = mdx::scan_textures(bytes);
	REQUIRE(textures.has_value());
	REQUIRE(textures->size() == 6);

	std::vector<std::uint32_t> replaceable_ids;
	const std::vector<std::string> names = model_reader_names(bytes, replaceable_ids);
	REQUIRE(names.size() == textures->size());
	for (std::size_t i = 0; i < names.size(); i++) {
		CAPTURE(i);
		const mdx::RawTexture& texture = (*textures)[i];
		CHECK(texture.name_bytes == names[i]);
		CHECK(texture.replaceable_id == replaceable_ids[i]);
		// MDLX, VERS (12 bytes), the 5 byte chunk (13 bytes) and the TEXS header come first.
		CHECK(texture.offset == 4 + 12 + 13 + 8 + i * 268);
	}
	CHECK((*textures)[0].name_bytes == "Textures\\Hero_diffuse.blp");
	CHECK((*textures)[4].replaceable_id == 1);
	CHECK((*textures)[4].name_bytes.empty());
}

TEST_CASE("import paths: the TEXS scan keeps name bytes and accepts a model without textures") {
	const std::string full(259, 'n');
	const auto textures = mdx::scan_textures(mdx_file({ chunk("TEXS", joined({ texture_entry(0, "\xF6.blp"), texture_entry(0, full) })) }));
	REQUIRE(textures.has_value());
	REQUIRE(textures->size() == 2);
	CHECK((*textures)[0].name_bytes == "\xF6.blp");
	CHECK((*textures)[1].name_bytes == full);

	for (const Bytes& bytes : { mdx_file({}), mdx_file({ version_chunk() }), mdx_file({ chunk("TEXS", Bytes {}) }) }) {
		const auto none = mdx::scan_textures(bytes);
		REQUIRE(none.has_value());
		CHECK(none->empty());
	}
}

TEST_CASE("import paths: the TEXS scan refuses damaged files") {
	const Bytes entry = texture_entry(0, "a.blp");
	Bytes short_entry = entry;
	short_entry.pop_back();
	Bytes long_entry = entry;
	long_entry.push_back(0);
	Bytes endless_name = entry;
	std::fill(endless_name.begin() + 4, endless_name.begin() + 4 + 260, std::uint8_t { 'a' });
	Bytes wrong_magic = mdx_file({ chunk("TEXS", entry) });
	wrong_magic[3] = 'Y';
	Bytes cut_header = mdx_file({});
	push_text(cut_header, "TEXS");
	cut_header.push_back(0);

	const std::vector<std::pair<std::string, Bytes>> damaged = {
		{ "empty file", {} },
		{ "shorter than the magic", { 'M', 'D', 'L' } },
		{ "not MDLX", wrong_magic },
		{ "TEXS size 267", mdx_file({ chunk("TEXS", short_entry) }) },
		{ "TEXS size 269", mdx_file({ chunk("TEXS", long_entry) }) },
		{ "TEXS past the end", mdx_file({ chunk("TEXS", 268, Bytes(100, 0)) }) },
		{ "TEXS one entry past the end", mdx_file({ chunk("TEXS", 536, entry) }) },
		{ "TEXS size 0xFFFFFFFF", mdx_file({ chunk("TEXS", 0xFFFFFFFF, entry) }) },
		{ "other chunk size 0xFFFFFFFF", mdx_file({ chunk("ZZZZ", 0xFFFFFFFF, entry), chunk("TEXS", entry) }) },
		{ "chunk past the end after TEXS", mdx_file({ chunk("TEXS", entry), chunk("ZZZZ", 1, Bytes {}) }) },
		{ "truncated chunk header", cut_header },
		{ "name without an end", mdx_file({ chunk("TEXS", endless_name) }) },
		{ "two TEXS chunks", mdx_file({ chunk("TEXS", entry), chunk("TEXS", entry) }) },
		{ "an empty and a full TEXS chunk", mdx_file({ chunk("TEXS", Bytes {}), chunk("TEXS", entry) }) },
	};
	for (const auto& [what, bytes] : damaged) {
		CAPTURE(what);
		const auto result = mdx::scan_textures(bytes);
		REQUIRE_FALSE(result.has_value());
		CHECK_FALSE(result.error().empty());
	}
}

TEST_CASE("import paths: the TEXS scan of every cut of a model") {
	const Bytes whole = hd_model();
	// Cuts between two chunks leave a valid file.
	const std::set<std::size_t> boundaries = { 4, 16, 29, 29 + 8 + 6 * 268, whole.size() };
	for (std::size_t length = 0; length <= whole.size(); length++) {
		CAPTURE(length);
		// Its own allocation, so a read past the end leaves the buffer.
		const Bytes cut(whole.begin(), whole.begin() + length);
		CHECK(mdx::scan_textures(cut).has_value() == boundaries.contains(length));
	}
}

TEST_CASE("import paths: patching a texture name changes only its name field") {
	const Bytes original = hd_model();
	const auto textures = mdx::scan_textures(original);
	REQUIRE(textures.has_value());
	const mdx::RawTexture& target = (*textures)[1];

	// A shorter and a longer name than before, and the longest one.
	for (const std::string& name : { std::string("a.dds"), std::string("war3mapImported\\Hero_normal_2.dds"), std::string(259, 'z') }) {
		CAPTURE(name);
		Bytes patched = original;
		REQUIRE(mdx::patch_texture_name(patched, target, name).has_value());
		REQUIRE(patched.size() == original.size());
		for (std::size_t i = 0; i < patched.size(); i++) {
			if (i < target.offset + 4 || i >= target.offset + 4 + 260) {
				REQUIRE(patched[i] == original[i]);
			} else {
				const std::size_t at = i - target.offset - 4;
				REQUIRE(patched[i] == (at < name.size() ? static_cast<std::uint8_t>(name[at]) : 0));
			}
		}

		const auto again = mdx::scan_textures(patched);
		REQUIRE(again.has_value());
		CHECK((*again)[1].name_bytes == name);
		CHECK((*again)[0].name_bytes == (*textures)[0].name_bytes);
		CHECK((*again)[2].name_bytes == (*textures)[2].name_bytes);
		std::vector<std::uint32_t> replaceable_ids;
		CHECK(model_reader_names(patched, replaceable_ids)[1] == name);
	}
}

TEST_CASE("import paths: a patch that does not fit writes nothing") {
	const Bytes original = mdx_file({ chunk("TEXS", texture_entry(0, "a.blp", 3)) });
	const auto textures = mdx::scan_textures(original);
	REQUIRE(textures.has_value());
	const mdx::RawTexture entry = textures->front();
	Bytes bytes = original;

	CHECK_FALSE(mdx::patch_texture_name(bytes, entry, std::string(260, 'z')).has_value());
	CHECK_FALSE(mdx::patch_texture_name(bytes, entry, std::string(1000, 'z')).has_value());
	CHECK_FALSE(mdx::patch_texture_name(bytes, entry, std::string_view("a\0b.blp", 7)).has_value());
	for (const std::size_t offset : { entry.offset + 1, original.size(), original.size() + 1, std::numeric_limits<std::size_t>::max() }) {
		CAPTURE(offset);
		mdx::RawTexture outside = entry;
		outside.offset = offset;
		CHECK_FALSE(mdx::patch_texture_name(bytes, outside, "b.blp").has_value());
	}
	CHECK(bytes == original);
}
