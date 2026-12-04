#define DOCTEST_CONFIG_USE_STD_HEADERS
#include <doctest/doctest.h>
#include <zlib.h>

import std;
import types;
import no_init_allocator;
import BinaryReader;
import MDX;
import ModelCatalog;
import ModelFolder;
import Utilities;
import WmPack;

#include "wmpack_builder.h"

namespace fs = std::filesystem;

// Asana 1220963798776370: the .wmpack effect pack reader. Spec: WarMash docs/formats/effect-pack.md.

namespace {
	using namespace wmpack_build;

	const fs::path fixtures = fs::path(WMPACK_FIXTURES_DIR);

	/// Every code a refusal or a failed unpack of damaged data may report (nothing else, in particular no I/O or memory code).
	const std::set<std::string> refuse_codes = { "short_file",       "bad_magic",         "bad_major",
												 "encrypted",        "unknown_flag",      "bad_header_size",
												 "bad_record_size",  "size_mismatch",     "too_many_entries",
												 "tables_out_of_file", "table_crc",       "raw_too_large",
												 "data_out_of_range", "misaligned_offset", "stored_raw_mismatch",
												 "bad_name",         "duplicate_name",    "required_unusable" };
	const std::set<std::string> unpack_codes = { "skipped",       "unknown_version",   "unknown_format", "unknown_compression",
												 "format_extension", "name_form",      "bad_zlib",       "raw_size_mismatch",
												 "crc_mismatch" };

	Bytes read_bytes(const fs::path& path) {
		std::ifstream in(path, std::ios::binary);
		REQUIRE(in.good());
		return Bytes(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
	}

	struct ScratchFolder {
		fs::path root;

		explicit ScratchFolder(const std::wstring& name) {
			root = fs::temp_directory_path() / "hivewe_wmpack_test" / name;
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
	};

	/// "load" or the refusal code.
	std::string open_code(const Bytes& bytes) {
		const auto pack = WmPack::open_bytes(bytes);
		return pack ? "load" : pack.error().code;
	}

	/// "ok" or the reason code of unpacking the only entry of a pack that must load.
	std::string unpack_code(const Item& item, const Bytes& expected = {}) {
		const auto pack = WmPack::open_bytes(build({ item }));
		REQUIRE_MESSAGE(pack.has_value(), pack.error().code);
		const auto raw = pack->unpack(0);
		if (!raw) {
			CHECK_FALSE(pack->find(item.name).has_value());
			return raw.error();
		}
		CHECK(*raw == expected);
		return "ok";
	}

	Bytes noise(const std::size_t size) {
		std::mt19937 random(1234);
		Bytes bytes(size);
		for (std::uint8_t& byte : bytes) {
			byte = static_cast<std::uint8_t>(random());
		}
		return bytes;
	}

	/// Opens damaged bytes and unpacks everything: whatever happens must be a known result, and unpacked data must match its record.
	void check_damaged(const Bytes& bytes) {
		const auto pack = WmPack::open_bytes(bytes);
		if (!pack) {
			CHECK_MESSAGE(refuse_codes.contains(pack.error().code), pack.error().code);
			CHECK_FALSE(pack.error().message.empty());
			return;
		}
		for (std::size_t i = 0; i < pack->entries().size(); ++i) {
			const PackEntry& entry = pack->entries()[i];
			const auto raw = pack->unpack(i);
			if (raw) {
				CHECK(raw->size() == entry.raw_size);
				CHECK(crc_of(raw->data(), raw->size()) == entry.crc32);
			} else {
				CHECK_MESSAGE(unpack_codes.contains(raw.error()), raw.error());
			}
		}
		CHECK_FALSE(pack->unpack(pack->entries().size()).has_value());
	}

	std::vector<std::string> split_tabs(const std::string& line) {
		std::vector<std::string> columns;
		for (std::size_t start = 0; start <= line.size();) {
			const std::size_t end = std::min(line.find('\t', start), line.size());
			columns.push_back(line.substr(start, end - start));
			start = end + 1;
		}
		return columns;
	}

	/// The lines expected.txt would hold for this result.
	std::vector<std::string> result_lines(const std::string& file, const std::expected<WmPack, PackRefusal>& pack) {
		if (!pack) {
			return { std::format("pack\t{}\trefuse\t{}", file, pack.error().code) };
		}
		std::vector<std::string> lines = { std::format("pack\t{}\tload\t-", file) };
		for (std::size_t i = 0; i < pack->entries().size(); ++i) {
			const PackEntry& entry = pack->entries()[i];
			std::string status = entry.status == PackEntryStatus::skipped ? "skipped" : "unusable";
			std::string reason = entry.reason.empty() ? "-" : entry.reason;
			if (entry.status == PackEntryStatus::ok) {
				const auto raw = pack->unpack(i);
				status = raw ? "ok" : "unusable";
				reason = raw ? "-" : raw.error();
				if (raw) {
					CHECK(raw->size() == entry.raw_size);
				}
			}
			lines.push_back(std::format(
				"entry\t{}\t{}\t{}\t{}\t{}\t{:08x}\t{}",
				file,
				entry.name,
				std::string(entry.type.begin(), entry.type.end()),
				status,
				entry.raw_size,
				entry.crc32,
				reason
			));
		}
		return lines;
	}

	/// How a wide string appears inside a cache key.
	std::string code_units(const std::wstring_view text) {
		return std::string(reinterpret_cast<const char*>(text.data()), text.size() * sizeof(wchar_t));
	}

	std::optional<std::string> env(const char* name) {
#pragma warning(suppress : 4996) // getenv: read once on a single-threaded test.
		const char* value = std::getenv(name);
		if (!value || !*value) {
			return std::nullopt;
		}
		return std::string(value);
	}
}

TEST_CASE("wmpack: every line of the vendored expected.txt") {
	std::ifstream in(fixtures / "expected.txt", std::ios::binary);
	REQUIRE(in.good());

	std::map<std::string, std::vector<std::string>> expected;
	std::string line;
	while (std::getline(in, line)) {
		REQUIRE_MESSAGE(line.find('\r') == std::string::npos, "expected.txt must keep its LF line ends");
		if (line.empty() || line.starts_with('#')) {
			continue;
		}
		const auto columns = split_tabs(line);
		REQUIRE(columns.size() >= 2);
		expected[columns[1]].push_back(line);
	}

	std::set<std::string> files;
	for (const auto& file : fs::directory_iterator(fixtures)) {
		if (file.path().extension() == ".wmpack") {
			files.insert(file.path().filename().string());
		}
	}
	REQUIRE(files.size() == 45);
	REQUIRE(expected.size() == files.size());

	std::size_t checked = 0;
	std::size_t lines = 0;
	for (const auto& [file, wanted] : expected) {
		CAPTURE(file);
		REQUIRE(files.contains(file));
		// Streamed from the file and from memory.
		const auto from_file = result_lines(file, WmPack::open(fixtures / file));
		const auto from_memory = result_lines(file, WmPack::open_bytes(read_bytes(fixtures / file)));
		REQUIRE(from_file.size() == wanted.size());
		REQUIRE(from_memory.size() == wanted.size());
		for (std::size_t i = 0; i < wanted.size(); ++i) {
			CHECK(from_file[i] == wanted[i]);
			CHECK(from_memory[i] == wanted[i]);
		}
		++checked;
		lines += wanted.size();
	}
	MESSAGE("wmpack test packs checked: " << checked << ", expected lines: " << lines);
}

TEST_CASE("wmpack: an oversize entry is refused at open without inflating") {
	// The counter is live: unpacking a compressed entry moves it.
	const auto minimal = WmPack::open(fixtures / "minimal.wmpack");
	REQUIRE(minimal.has_value());
	const std::uint64_t start = wmpack_inflate_count();
	CHECK(minimal->unpack(0).has_value());
	CHECK(wmpack_inflate_count() == start + 1);

	const std::uint64_t before = wmpack_inflate_count();
	const auto oversize = WmPack::open(fixtures / "oversize.wmpack");
	REQUIRE_FALSE(oversize.has_value());
	CHECK(oversize.error().code == "raw_too_large");
	const auto full = WmPack::open(fixtures / "full.wmpack");
	CHECK(full.has_value());
	CHECK(wmpack_inflate_count() == before);
}

TEST_CASE("wmpack: flag classes and the order of the header checks") {
	const auto code = [](const char* file) {
		const auto pack = WmPack::open(fixtures / file);
		return pack ? std::string("load") : pack.error().code;
	};
	CHECK(code("encrypted_opaque.wmpack") == "encrypted");
	CHECK(code("unknown_required_flag.wmpack") == "unknown_flag");
	CHECK(code("unknown_optional_flag.wmpack") == "load");

	const Bytes base = build({ stored_item("a.tga", bytes_of("x")) });
	CHECK(open_code(base) == "load");
	const auto with_flags = [&](const std::uint32_t flags) {
		Bytes bytes = base;
		put<std::uint32_t>(bytes, 12, flags);
		return open_code(bytes);
	};
	for (int bit = 1; bit <= 15; ++bit) {
		CHECK(with_flags(1u << bit) == "unknown_flag");
	}
	for (int bit = 16; bit <= 31; ++bit) {
		CHECK(with_flags(1u << bit) == "load");
	}
	CHECK(with_flags(0x0003) == "encrypted");
	CHECK(with_flags(0xFFFFFFFF) == "encrypted");

	// Nothing from offset 16 on, and not the header size, is acted on before the flag checks.
	Bytes opaque = base;
	std::fill(opaque.begin() + 16, opaque.end(), std::uint8_t { 0xFF });
	put<std::uint32_t>(opaque, 8, 0);
	put<std::uint32_t>(opaque, 12, 0x0002);
	CHECK(open_code(opaque) == "unknown_flag");

	Bytes version = base;
	put<std::uint16_t>(version, 4, 7);
	const auto refused = WmPack::open_bytes(version);
	REQUIRE_FALSE(refused.has_value());
	CHECK(refused.error().code == "bad_major");
	CHECK(refused.error().message.contains("7"));

	Bytes minor = base;
	put<std::uint16_t>(minor, 6, 0xFFFF);
	const auto newer = WmPack::open_bytes(minor);
	REQUIRE(newer.has_value());
	CHECK(newer->minor() == 0xFFFF);
}

TEST_CASE("wmpack: 32 and 64 bit edges never wrap") {
	const Bytes base = build({ stored_item("a.tga", bytes_of("0123456789abcdef")) });
	REQUIRE(open_code(base) == "load");
	constexpr std::size_t record = 40;
	const auto patched = [&](const std::size_t at, const auto value) {
		Bytes bytes = base;
		put(bytes, at, value);
		fix_table_crc(bytes);
		return open_code(bytes);
	};

	CHECK(patched(record + 24, std::uint64_t { 0 } - 16) == "data_out_of_range");
	CHECK(patched(record + 24, (std::uint64_t { 1 } << 63) + 16) == "data_out_of_range");
	CHECK(patched(record + 24, (std::uint64_t { 1 } << 32) + 128) == "data_out_of_range");
	CHECK(patched(record + 24, std::uint64_t { 0 }) == "data_out_of_range");
	CHECK(patched(record + 32, ~std::uint64_t { 0 }) == "data_out_of_range");
	CHECK(patched(record + 32, std::uint64_t { 1 } << 63) == "data_out_of_range");
	CHECK(patched(record + 32, std::uint64_t { 17 }) == "data_out_of_range");
	CHECK(patched(record + 32, (std::uint64_t { 1 } << 32) + 16) == "data_out_of_range");
	// An offset plus size that wraps to a small number.
	{
		Bytes bytes = base;
		const std::uint64_t offset = get(bytes, record + 24, 8);
		put<std::uint64_t>(bytes, record + 32, std::uint64_t { 0 } - offset + 1);
		fix_table_crc(bytes);
		CHECK(open_code(bytes) == "data_out_of_range");
	}
	// An offset equal to the file size is legal for an empty blob.
	{
		Item empty = stored_item("a.tga", {});
		Bytes bytes = build({ empty });
		CHECK(get(bytes, record + 24, 8) == bytes.size());
		CHECK(open_code(bytes) == "load");
		put<std::uint64_t>(bytes, record + 24, bytes.size() + 16);
		fix_table_crc(bytes);
		CHECK(open_code(bytes) == "data_out_of_range");
	}
	CHECK(patched(record + 24, get(base, record + 24, 8) + 1) == "data_out_of_range");
	{
		Bytes bytes = base;
		put<std::uint64_t>(bytes, record + 24, get(base, record + 24, 8) + 1);
		put<std::uint64_t>(bytes, record + 32, 1);
		put<std::uint64_t>(bytes, record + 40, 1);
		fix_table_crc(bytes);
		CHECK(open_code(bytes) == "misaligned_offset");
	}
	CHECK(patched(record + 40, std::uint64_t { 17 }) == "stored_raw_mismatch");

	// In 32 bits the name end would be 4, inside the table of 5 bytes.
	CHECK(patched(record + 16, std::uint32_t { 0xFFFFFFFF }) == "bad_name");
	CHECK(patched(record + 20, std::uint32_t { 0xFFFFFFFF }) == "bad_name");
	CHECK(patched(record + 20, std::uint32_t { 0 }) == "bad_name");
	CHECK(patched(record + 20, std::uint32_t { 6 }) == "bad_name");

	{
		Bytes bytes = base;
		put<std::uint32_t>(bytes, 8, 0xFFFFFFFF);
		put<std::uint32_t>(bytes, 16, 4096);
		put<std::uint32_t>(bytes, 20, 0xFFFFFFFF);
		put<std::uint32_t>(bytes, 24, 0xFFFFFFFF);
		CHECK(open_code(bytes) == "tables_out_of_file");
	}
	// In 32 bits count * record size would be 0.
	{
		Bytes bytes = base;
		put<std::uint32_t>(bytes, 16, 4096);
		put<std::uint32_t>(bytes, 20, 0x100000);
		CHECK(open_code(bytes) == "tables_out_of_file");
	}
	// In 32 bits header size + string table size would wrap.
	{
		Bytes bytes = base;
		put<std::uint32_t>(bytes, 24, 0xFFFFFFFF - 100);
		CHECK(open_code(bytes) == "tables_out_of_file");
	}
	CHECK(patched(16, std::uint32_t { 4097 }) == "too_many_entries");
	CHECK(patched(16, std::uint32_t { 0xFFFFFFFF }) == "too_many_entries");
	CHECK(patched(8, std::uint32_t { 39 }) == "bad_header_size");
	CHECK(patched(20, std::uint32_t { 71 }) == "bad_record_size");
	CHECK(patched(32, std::uint64_t { base.size() } + (std::uint64_t { 1 } << 32)) == "size_mismatch");

	// The raw size limit, with compression 1 so that check 13 does not apply.
	Item large = zlib_item(deflate_bytes({}), {});
	large.raw_size = 268'435'456;
	CHECK(open_code(build({ large })) == "load");
	large.raw_size = 268'435'457;
	CHECK(open_code(build({ large })) == "raw_too_large");
	large.raw_size = (std::uint64_t { 1 } << 32) + 10;
	CHECK(open_code(build({ large })) == "raw_too_large");
	large.raw_size = ~std::uint64_t { 0 };
	CHECK(open_code(build({ large })) == "raw_too_large");
}

TEST_CASE("wmpack: entry count 4096 and tables larger than one read chunk") {
	std::vector<Item> items;
	for (int i = 0; i < 4096; ++i) {
		items.push_back(stored_item(std::format("folder\\{:0>40}.tga", i), {}));
	}
	const Bytes bytes = build(items);
	const ScratchFolder scratch(L"many");
	write_bytes(scratch.root / "many.wmpack", bytes);
	const auto pack = WmPack::open(scratch.root / "many.wmpack");
	REQUIRE_MESSAGE(pack.has_value(), pack.error().code);
	REQUIRE(pack->entries().size() == 4096);
	CHECK(pack->entries().back().name == items.back().name);
	CHECK(pack->find(items[4000].name) == std::optional<std::size_t>(4000));

	// The last byte of the string table is covered by the checksum.
	Bytes damaged = bytes;
	damaged[40 + 72 * 4096 + get(bytes, 24, 4) - 1] ^= 1;
	CHECK(open_code(damaged) == "table_crc");
}

TEST_CASE("wmpack: entry checks at open and the required flag") {
	const auto status = [](Item item) {
		const auto pack = WmPack::open_bytes(build({ item }));
		REQUIRE(pack.has_value());
		const PackEntry& entry = pack->entries()[0];
		CHECK(pack->find(item.name).has_value() == (entry.status == PackEntryStatus::ok));
		if (entry.status != PackEntryStatus::ok) {
			const auto raw = pack->unpack(0);
			REQUIRE_FALSE(raw.has_value());
			CHECK(raw.error() == (entry.status == PackEntryStatus::skipped ? "skipped" : entry.reason));

			item.flags = 1;
			CHECK(open_code(build({ item })) == "required_unusable");
		}
		// Entry flag bits 1 to 15 are ignored.
		item.flags = 0xFFFE;
		CHECK(open_code(build({ item })) == "load");
		return entry.status == PackEntryStatus::ok ? std::string("ok") : entry.reason.empty() ? std::string("skipped") : entry.reason;
	};
	const auto item = [](const std::string& name, const std::string& type, const std::string& format) {
		Item result = stored_item(name, bytes_of("x"));
		result.type = type;
		result.format = format;
		return result;
	};

	CHECK(status(item("A.MDX", "MODL", "MDX8")) == "ok");
	CHECK(status(item("dir/a.BLP", "TEXR", "BLP1")) == "ok");
	CHECK(status(item("a.dds", "TEXR", "DDS ")) == "ok");
	CHECK(status(item("dir\\a.Wmfx.Json", "SIDE", "JSON")) == "ok");
	CHECK(status(item("META.JSON", "META", "JSON")) == "ok");
	CHECK(status(item("a.bin", "modl", "MDX8")) == "skipped");
	CHECK(status(item("a.mdx", "MODL", "MDX9")) == "unknown_format");
	// Version 1.1: MDXR, compared byte for byte and for models only.
	CHECK(status(item("a.mdx", "MODL", "MDXR")) == "ok");
	CHECK(status(item("a.mdx", "MODL", "mdxr")) == "unknown_format");
	CHECK(status(item("a.mdx", "MODL", "MDXr")) == "unknown_format");
	CHECK(status(item("a.mdx", "MODL", "MDX7")) == "unknown_format");
	CHECK(status(item("a.blp", "TEXR", "MDXR")) == "unknown_format");
	CHECK(status(item("a.mdl", "MODL", "MDXR")) == "name_form");
	{
		Item required = item("a.mdx", "MODL", "MDXR");
		required.flags = 1;
		CHECK(open_code(build({ required })) == "load");
	}
	CHECK(status(item("a.tga", "TEXR", "TGA\0")) == "unknown_format");
	CHECK(status(item("meta.json", "META", "BLP1")) == "unknown_format");
	CHECK(status(item("a.png", "TEXR", "BLP1")) == "format_extension");
	CHECK(status(item("a", "TEXR", "TGA ")) == "format_extension");
	CHECK(status(item("a.mdl", "MODL", "MDX8")) == "name_form");
	CHECK(status(item("a.json", "SIDE", "JSON")) == "name_form");
	CHECK(status(item("dir\\meta.json", "META", "JSON")) == "name_form");

	Item version = item("a.mdx", "MODL", "MDX9");
	version.version = 2;
	version.compression = 9;
	CHECK(status(version) == "unknown_version");
	Item compression = item("a.png", "TEXR", "BLP1");
	compression.compression = 2;
	CHECK(status(compression) == "unknown_compression");
}

TEST_CASE("wmpack: name rules") {
	const auto valid = [](const std::string_view name) {
		const bool result = valid_name(name);
		// The same rule decides check 14.
		const Item item = stored_item(std::string(name), {});
		CHECK(open_code(build({ item })) == (result ? "load" : "bad_name"));
		return result;
	};
	CHECK(valid("a/b.blp"));
	CHECK(valid("a\\b.blp"));
	CHECK(valid("war3mapImported\\fx\\Glow.tga"));
	CHECK(valid("..a\\b..\\.c"));
	CHECK(valid("a|b \x7F.tga"));
	CHECK(valid("\xC3\xA9.tga"));          // U+00E9
	CHECK(valid("\xE0\xA0\x80"));          // U+0800
	CHECK(valid("\xED\x9F\xBF"));          // U+D7FF
	CHECK(valid("\xEE\x80\x80"));          // U+E000
	CHECK(valid("\xF0\x90\x80\x80"));      // U+10000
	CHECK(valid("\xF4\x8F\xBF\xBF"));      // U+10FFFF
	CHECK(valid("\xC2\x80"));              // U+0080

	for (const std::string_view name : {
			 "\xC0\xAF", "\xC1\xBF", "\xE0\x80\xAF", "\xE0\x9F\xBF", "\xF0\x80\x80\xAF", "\xF0\x8F\xBF\xBF", // overlong
			 "\xED\xA0\x80", "\xED\xBF\xBF",                                                                 // surrogates
			 "\xF4\x90\x80\x80", "\xF5\x80\x80\x80", "\xFF", "\xFE",                                         // above U+10FFFF
			 "\x80", "a\xBF",                                                                                // lone continuation
			 "a\xC3", "a\xE2\x82", "a\xF0\x9F\x98",                                                          // cut at the end
			 "\xC3\x41", "\xC3\xC0", "\xE2\x82\x41", "\xF0\x9F\x98\x41",                                     // broken in the middle
		 }) {
		CAPTURE(name.size());
		CHECK_FALSE(valid(name));
	}

	CHECK_FALSE(valid("a\x1F.tga"));
	CHECK_FALSE(valid(std::string_view("a\0b", 3)));
	CHECK_FALSE(valid("a\t.tga"));
	CHECK_FALSE(valid("C:\\a.tga"));
	CHECK_FALSE(valid("a:stream"));
	for (const std::string_view name :
		 { ".", "..", "a\\.\\b", "a/../b", "..\\a", "a/..", "\\a", "/a", "a\\", "a/", "a\\\\b", "a//b", "a\\/b", "\\" }) {
		CAPTURE(name);
		CHECK_FALSE(valid(name));
	}

	CHECK_FALSE(valid(""));
	CHECK(valid(std::string(259, 'a')));
	CHECK_FALSE(valid(std::string(260, 'a')));
}

TEST_CASE("wmpack: the name key and duplicate names") {
	CHECK(name_key("War3Map/Imported\\GLOW.Tga") == "war3map\\imported\\glow.tga");
	CHECK(name_key("@[`{") == "@[`{");
	// Only A to Z is folded: the two E acute stay distinct.
	CHECK(name_key("\xC3\x89.tga") == "\xC3\x89.tga");
	CHECK(name_key("\xC3\x89") != name_key("\xC3\xA9"));
	CHECK(open_code(build({ stored_item("\xC3\x89.tga", {}), stored_item("\xC3\xA9.tga", {}) })) == "load");

	CHECK(open_code(build({ stored_item("dir/a.tga", {}), stored_item("DIR\\A.TGA", {}) })) == "duplicate_name");
	// Across types, also when one of them is skipped.
	Item model = stored_item("same.name", {});
	model.type = "MODL";
	model.format = "MDX8";
	Item texture = stored_item("SAME.name", {});
	CHECK(open_code(build({ texture, model })) == "duplicate_name");
	texture.type = "ZZZZ";
	CHECK(open_code(build({ model, texture })) == "duplicate_name");
}

TEST_CASE("wmpack: zlib entries") {
	const Bytes raw = bytes_of("the quick brown fox jumps over the lazy dog, the quick brown fox");
	const Bytes good = deflate_bytes(raw);
	CHECK(unpack_code(zlib_item(good, raw), raw) == "ok");

	// A raw size of 0 still needs one complete stream.
	CHECK(unpack_code(zlib_item(deflate_bytes({}), {}), {}) == "ok");
	CHECK(unpack_code(zlib_item({}, {})) == "bad_zlib");
	CHECK(unpack_code(zlib_item(good, {})) == "raw_size_mismatch");
	CHECK(unpack_code(stored_item("a.tga", {}), {}) == "ok");

	CHECK(unpack_code(zlib_item(deflate_bytes(raw, 31), raw)) == "bad_zlib");
	CHECK(unpack_code(zlib_item(deflate_bytes(raw, -15), raw)) == "bad_zlib");
	{
		Bytes adler = good;
		adler.back() ^= 1;
		CHECK(unpack_code(zlib_item(adler, raw)) == "bad_zlib");
	}
	{
		Bytes trailing = good;
		trailing.push_back(0);
		CHECK(unpack_code(zlib_item(trailing, raw)) == "bad_zlib");
	}
	CHECK(unpack_code(zlib_item(deflate_bytes(raw, 15, "the quick brown fox"), raw)) == "bad_zlib");
	for (std::size_t length = 0; length < good.size(); ++length) {
		CAPTURE(length);
		CHECK(unpack_code(zlib_item(Bytes(good.begin(), good.begin() + length), raw)) == "bad_zlib");
	}

	{
		Item shorter = zlib_item(good, raw);
		shorter.raw_size -= 1;
		CHECK(unpack_code(shorter) == "raw_size_mismatch");
		Item longer = zlib_item(good, raw);
		longer.raw_size += 1;
		CHECK(unpack_code(longer) == "raw_size_mismatch");
		Item crc = zlib_item(good, raw);
		crc.crc ^= 1;
		CHECK(unpack_code(crc) == "crc_mismatch");
		Item stored = stored_item("a.tga", raw);
		stored.crc ^= 1;
		CHECK(unpack_code(stored) == "crc_mismatch");
	}
	// Past the raw size comes before a stream that is also broken further on.
	{
		Bytes broken = good;
		broken.back() ^= 1;
		Item shorter = zlib_item(broken, raw);
		shorter.raw_size = 4;
		CHECK(unpack_code(shorter) == "raw_size_mismatch");
	}
}

TEST_CASE("wmpack: entries larger than one input chunk") {
	const ScratchFolder scratch(L"large");
	const Bytes raw = noise(3 * 1024 * 1024 + 17);
	const Bytes stream = deflate_bytes(raw, 15, {}, 0);
	REQUIRE(stream.size() > raw.size());

	Item compressed = zlib_item(stream, raw);
	Item plain = stored_item("b.tga", raw);
	write_bytes(scratch.root / "large.wmpack", build({ compressed, plain }));
	const auto pack = WmPack::open(scratch.root / "large.wmpack");
	REQUIRE(pack.has_value());
	for (std::size_t i = 0; i < 2; ++i) {
		const auto result = pack->unpack(i);
		REQUIRE_MESSAGE(result.has_value(), result.error());
		CHECK(*result == raw);
	}

	// A stream that ends exactly where the first 1 MiB of input ends, followed by one more byte that has not been fed yet.
	constexpr std::size_t chunk = 1024 * 1024;
	constexpr std::size_t blocks = 17;
	const Bytes payload = noise(chunk - 2 - 5 * blocks - 4);
	Bytes exact = { 0x78, 0x01 };
	for (std::size_t i = 0; i < blocks; ++i) {
		const std::size_t start = i * (payload.size() / blocks);
		// The last block takes the remainder.
		const std::size_t size = i + 1 == blocks ? payload.size() - start : payload.size() / blocks;
		REQUIRE(size <= 0xFFFF);
		exact.push_back(i + 1 == blocks ? 1 : 0);
		exact.push_back(static_cast<std::uint8_t>(size));
		exact.push_back(static_cast<std::uint8_t>(size >> 8));
		exact.push_back(static_cast<std::uint8_t>(~size));
		exact.push_back(static_cast<std::uint8_t>(~size >> 8));
		exact.insert(exact.end(), payload.begin() + start, payload.begin() + start + size);
	}
	const auto adler = adler32_z(adler32_z(0, nullptr, 0), payload.data(), payload.size());
	for (int shift = 24; shift >= 0; shift -= 8) {
		exact.push_back(static_cast<std::uint8_t>(adler >> shift));
	}
	REQUIRE(exact.size() == chunk);
	CHECK(unpack_code(zlib_item(exact, payload), payload) == "ok");
	exact.push_back(0);
	CHECK(unpack_code(zlib_item(exact, payload)) == "bad_zlib");
}

TEST_CASE("wmpack: find") {
	const auto full = WmPack::open(fixtures / "full.wmpack");
	REQUIRE(full.has_value());
	const auto glow = full->find("WAR3MAPIMPORTED/FX/glow.TGA");
	REQUIRE(glow.has_value());
	CHECK(full->entries()[*glow].name == "war3mapImported\\fx\\Glow.tga");
	CHECK(full->find("war3mapImported\\fx\\Ring.blp").has_value());
	// No extension substitution and no search by file name alone.
	CHECK_FALSE(full->find("war3mapImported\\fx\\Ring.dds").has_value());
	CHECK_FALSE(full->find("Ring.blp").has_value());
	CHECK_FALSE(full->find("").has_value());

	const auto unusable = WmPack::open(fixtures / "unknown_version.wmpack");
	REQUIRE(unusable.has_value());
	CHECK_FALSE(unusable->find("Glow.tga").has_value());
	CHECK(unusable->find("Shot.mdx").has_value());

	const auto skipped = WmPack::open(fixtures / "unknown_optional_entry.wmpack");
	REQUIRE(skipped.has_value());
	CHECK_FALSE(skipped->find("extra.bin").has_value());

	// An entry that fails on unpack counts as absent from then on, the others do not.
	const auto broken = WmPack::open(fixtures / "bad_entry_crc.wmpack");
	REQUIRE(broken.has_value());
	const auto index = broken->find("Glow.tga");
	REQUIRE(index.has_value());
	CHECK(broken->unpack(*index).error() == "crc_mismatch");
	CHECK_FALSE(broken->find("Glow.tga").has_value());
	CHECK(broken->unpack(*index).error() == "crc_mismatch");
	CHECK(broken->find("Shot.mdx").has_value());
	CHECK(broken->unpack(99).error() == "no_entry");
}

TEST_CASE("wmpack: parse a pack path by its text") {
	const ScratchFolder scratch(L"parse");
	const auto parse = [](const fs::path& path) {
		const auto result = parse_pack_path(path);
		REQUIRE_MESSAGE(result.has_value(), result.error());
		return *result;
	};

	const auto simple = parse(scratch.root / "fire" / "Shot.WMPACK" / "Shot.mdx");
	REQUIRE(simple.has_value());
	CHECK(simple->pack == scratch.root / "fire" / "Shot.WMPACK");
	CHECK(simple->entry == "Shot.mdx");

	// A later pack segment is part of the entry name, and the separators stay as written.
	const auto nested = parse(L"a.wmpack\\sub/b.wmpack\\c.mdx");
	REQUIRE(nested.has_value());
	CHECK(nested->pack == fs::path(L"a.wmpack"));
	CHECK(nested->entry == "sub/b.wmpack\\c.mdx");

	const auto unicode = parse(scratch.root / L"\u6F22" / L"\u00E9.wMpAcK" / L"\u00C9\u6F22.mdx");
	REQUIRE(unicode.has_value());
	CHECK(unicode->pack == scratch.root / L"\u6F22" / L"\u00E9.wMpAcK");
	CHECK(unicode->entry == "\xC3\x89\xE6\xBC\xA2.mdx");

	for (const wchar_t* bare :
		 { L"x.wmpack", L"x.wmpack\\", L"folder/x.WmPack/", L"X.WMPACK", L".wmpack", L"x.wmpack\\\\", L"x.wmpack//\\" }) {
		const auto result = parse_pack_path(scratch.root / bare);
		REQUIRE_FALSE(result.has_value());
		CHECK(result.error() == bare_pack_path_error);
	}
	for (const wchar_t* plain : { L"model.mdx", L"a.wmpackx\\b.mdx", L"a.wmpack.bak/b.mdx", L"wmpack/b.mdx", L"" }) {
		CHECK_FALSE(parse(plain).has_value());
	}
	// An unpaired surrogate has no UTF-8 form: an error, not a throw, and not the bare one.
	const auto surrogate = parse_pack_path(std::wstring(L"x.wmpack\\") + static_cast<wchar_t>(0xD800));
	REQUIRE_FALSE(surrogate.has_value());
	CHECK(surrogate.error() != bare_pack_path_error);

	CHECK(has_pack_extension(L"c:\\a\\x.WmPack"));
	CHECK_FALSE(has_pack_extension(L"c:\\a\\x.wmpack\\"));
	CHECK_FALSE(has_pack_extension(L"c:\\a\\x.wmpac\u212A")); // the Kelvin sign is no k
}

TEST_CASE("wmpack: a bare pack path is refused even when the file exists, otherwise what exists wins") {
	const ScratchFolder scratch(L"resolve");
	const Bytes pack = build({ stored_item("a.tga", bytes_of("x")) });
	write_bytes(scratch.root / "x.wmpack", pack);
	write_bytes(scratch.root / "UPPER.WMPACK", pack);
	write_bytes(scratch.root / "real.wmpack" / "Shot.mdx", bytes_of("x"));
	fs::create_directories(scratch.root / "a.wmpack");

	for (const wchar_t* bare : { L"x.wmpack", L"x.wmpack\\", L"x.wmpack/", L"UPPER.WMPACK", L"UPPER.WMPACK\\", L"a.wmpack", L"real.wmpack",
			 L"absent.wmpack" }) {
		const auto result = resolve_disk_pack_path(scratch.root / bare);
		REQUIRE_FALSE(result.has_value());
		CHECK(result.error() == bare_pack_path_error);
	}

	// A file at the exact path wins, in a real folder named like a pack.
	const auto real = resolve_disk_pack_path(scratch.root / "real.wmpack" / "Shot.mdx");
	REQUIRE(real.has_value());
	CHECK_FALSE(real->has_value());
	const auto missing = resolve_disk_pack_path(scratch.root / "real.wmpack" / "Other.mdx");
	REQUIRE(missing.has_value());
	REQUIRE(missing->has_value());
	CHECK((*missing)->entry == "Other.mdx");
	const auto inside = resolve_disk_pack_path(scratch.root / "x.wmpack" / "Shot.mdx");
	REQUIRE(inside.has_value());
	REQUIRE(inside->has_value());
	CHECK((*inside)->pack == scratch.root / "x.wmpack");
	// Also for a name that has no UTF-8 form, as long as the file is there.
	const fs::path odd = scratch.root / "real.wmpack" / (std::wstring(1, static_cast<wchar_t>(0xD800)) + L".mdx");
	if (std::ofstream(odd, std::ios::binary) << "x") {
		const auto found = resolve_disk_pack_path(odd);
		REQUIRE(found.has_value());
		CHECK_FALSE(found->has_value());
	}

	// A relative path is never resolved against the working directory, in which both of these exist.
	const fs::path before = fs::current_path();
	fs::current_path(scratch.root);
	const auto relative_file = resolve_disk_pack_path(L"real.wmpack\\Shot.mdx");
	const auto relative_pack = resolve_disk_pack_path(L"x.wmpack\\a.tga");
	const auto rooted = resolve_disk_pack_path(L"\\x.wmpack\\a.tga");
	const auto plain = resolve_disk_pack_path(L"model.mdx");
	const auto relative_bare = resolve_disk_pack_path(L"x.wmpack");
	fs::current_path(before);
	for (const auto* result : { &relative_file, &relative_pack, &rooted }) {
		REQUIRE_FALSE(result->has_value());
		CHECK(result->error() == "not an absolute path");
	}
	REQUIRE(plain.has_value());
	CHECK_FALSE(plain->has_value());
	REQUIRE_FALSE(relative_bare.has_value());
	CHECK(relative_bare.error() == bare_pack_path_error);
}

TEST_CASE("wmpack: the cache key of a pack at a path with a lone surrogate") {
	const ScratchFolder scratch(L"surrogate");
	// One entry usable, one not: opening logs the second one, which must cope with the name too.
	Item broken = stored_item("b.tga", bytes_of("x"));
	broken.version = 2;
	const Bytes bytes = build({ stored_item("a.tga", bytes_of("x")), broken });
	std::vector<fs::path> files;
	for (const wchar_t code : { static_cast<wchar_t>(0xD800), static_cast<wchar_t>(0xD801), L'q' }) {
		const fs::path file = scratch.root / (std::wstring(L"p") + code + L".wmpack");
		std::ofstream out(file, std::ios::binary);
		if (!out) {
			MESSAGE("skipped: the filesystem refuses a name with a lone surrogate");
			return;
		}
		out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
		out.close();
		files.push_back(file);
		fs::last_write_time(file, fs::last_write_time(files.front()));
	}
	std::set<std::string> keys;
	for (const fs::path& file : files) {
		const auto pack = WmPack::open(file);
		REQUIRE_MESSAGE(pack.has_value(), pack.error().code);
		std::string key;
		CHECK_NOTHROW(key = pack_cache_key(*pack, pack->entries()[0]));
		keys.insert(key);
		CHECK(open_pack_shared(file).has_value());
	}
	CHECK(keys.size() == files.size());
}

TEST_CASE("wmpack: the output of an entry grows as it arrives") {
	// A record may promise 256 MiB: a short stream must not cost that.
	Item lie = zlib_item(deflate_bytes(bytes_of("ab")), bytes_of("ab"));
	lie.raw_size = 268'435'456;
	wmpack_reset_largest_allocation();
	CHECK(unpack_code(lie) == "raw_size_mismatch");
	CHECK(wmpack_largest_allocation() > 0);
	CHECK(wmpack_largest_allocation() < 2 * 1024 * 1024);

	constexpr std::size_t mib = 1024 * 1024;
	for (const std::size_t size : { mib - 1, mib, mib + 1, 2 * mib, 4 * mib, 6 * mib + 17 }) {
		CAPTURE(size);
		// Zeros leave zlib with output still pending when its input is used up, noise does not.
		for (const Bytes& raw : { Bytes(size, 0), noise(size) }) {
			const Item item = zlib_item(deflate_bytes(raw), raw);
			wmpack_reset_largest_allocation();
			CHECK(unpack_code(item, raw) == "ok");
			CHECK(wmpack_largest_allocation() == size);
			for (const std::uint64_t promised : { std::uint64_t { size - 1 }, std::uint64_t { size + 1 }, std::uint64_t { 3 * size } }) {
				CAPTURE(promised);
				Item wrong = item;
				wrong.raw_size = promised;
				wmpack_reset_largest_allocation();
				CHECK(unpack_code(wrong) == "raw_size_mismatch");
				// Never more than twice what the stream gave, nor more than promised.
				CHECK(wmpack_largest_allocation() <= std::min<std::uint64_t>(promised, std::max(2 * size, mib)));
			}
		}
	}
}

TEST_CASE("wmpack: a failure that says nothing about the entry leaves it findable") {
	const Bytes raw = bytes_of("content content content");
	for (const Item& item : { stored_item("a.tga", raw), zlib_item(deflate_bytes(raw), raw) }) {
		const auto pack = WmPack::open_bytes(build({ item }));
		REQUIRE(pack.has_value());

		wmpack_fail_next_allocation();
		CHECK(pack->unpack(0).error() == "out_of_memory");
		CHECK(pack->find("a.tga").has_value());

		wmpack_fail_next_read();
		CHECK(pack->unpack(0).error() == "read_error");
		CHECK(pack->find("a.tga").has_value());

		const auto read = pack->unpack(0);
		REQUIRE(read.has_value());
		CHECK(*read == raw);
	}

	// A broken stream is the entry's own fault. (A changed file: "a pack that changes on disk".)
	const auto broken = WmPack::open_bytes(build({ zlib_item(bytes_of("not zlib"), raw) }));
	REQUIRE(broken.has_value());
	CHECK(broken->find("a.tga").has_value());
	CHECK(broken->unpack(0).error() == "bad_zlib");
	CHECK_FALSE(broken->find("a.tga").has_value());
	CHECK(broken->first_report(0));
	CHECK_FALSE(broken->first_report(0));
	CHECK_FALSE(broken->first_report(1));
}

TEST_CASE("wmpack: shared opens are one object per file version and log once") {
	const ScratchFolder scratch(L"shared");
	const fs::path file = scratch.root / "pack.wmpack";
	const Item item = stored_item("a.tga", bytes_of("same"));
	Item unusable = stored_item("b.tga", bytes_of("x"));
	unusable.version = 2;
	write_bytes(file, build({ item, unusable }));
	const auto time = fs::last_write_time(file);

	std::uint64_t logged = wmpack_log_count();
	const auto first = open_pack_shared(file);
	REQUIRE(first.has_value());
	const auto again = open_pack_shared(file);
	const auto slashes = open_pack_shared(fs::path(file.generic_wstring()));
	REQUIRE(again.has_value());
	REQUIRE(slashes.has_value());
	CHECK(*first == *again);
	CHECK(*first == *slashes);
	CHECK(wmpack_log_count() == logged + 1); // the unusable entry, once

	fs::last_write_time(file, time + std::chrono::seconds(10));
	const auto touched = open_pack_shared(file);
	REQUIRE(touched.has_value());
	CHECK(*touched != *first);

	write_bytes(file, build({ item }));
	fs::last_write_time(file, time);
	const auto smaller = open_pack_shared(file);
	REQUIRE(smaller.has_value());
	CHECK(*smaller != *first);
	CHECK((*smaller)->entries().size() == 1);

	const fs::path refused = scratch.root / "refused.wmpack";
	write_bytes(refused, read_bytes(fixtures / "bad_magic.wmpack"));
	logged = wmpack_log_count();
	for (int i = 0; i < 3; ++i) {
		const auto result = open_pack_shared(refused);
		REQUIRE_FALSE(result.has_value());
		CHECK(result.error().code == "bad_magic");
	}
	CHECK(wmpack_log_count() == logged + 1);
	// A repaired file is read again.
	write_bytes(refused, build({ item }));
	CHECK(open_pack_shared(refused).has_value());

	// A file that is not there now is not remembered, and neither is a failed read.
	const fs::path late = scratch.root / "late.wmpack";
	const auto absent = open_pack_shared(late);
	REQUIRE_FALSE(absent.has_value());
	CHECK(absent.error().code == "read_error");
	write_bytes(late, build({ item }));
	wmpack_fail_next_read();
	const auto unreadable = open_pack_shared(late);
	REQUIRE_FALSE(unreadable.has_value());
	CHECK(unreadable.error().code == "read_error");
	CHECK(open_pack_shared(late).has_value());

	CHECK(open_pack_shared(L"pack.wmpack").error().code == "read_error");
	CHECK(open_pack_shared(scratch.root).error().code == "read_error");
}

TEST_CASE("wmpack: shared opens keep the 8 files used last") {
	const ScratchFolder scratch(L"lru");
	const Bytes bytes = build({ stored_item("a.tga", bytes_of("x")) });
	std::vector<fs::path> files;
	std::vector<std::shared_ptr<const WmPack>> opened;
	for (int i = 0; i < 9; ++i) {
		files.push_back(scratch.root / std::format("p{}.wmpack", i));
		write_bytes(files.back(), bytes);
	}
	for (int i = 0; i < 8; ++i) {
		opened.push_back(open_pack_shared(files[i]).value());
	}
	// Used again, so the second file is now the one used longest ago.
	CHECK(open_pack_shared(files[0]).value() == opened[0]);
	opened.push_back(open_pack_shared(files[8]).value());
	CHECK(open_pack_shared(files[0]).value() == opened[0]);
	CHECK(open_pack_shared(files[8]).value() == opened[8]);
	CHECK(open_pack_shared(files[1]).value() != opened[1]);
}

TEST_CASE("wmpack: shared opens from several threads") {
	const ScratchFolder scratch(L"threads");
	const fs::path file = scratch.root / "refused.wmpack";
	write_bytes(file, read_bytes(fixtures / "bad_magic.wmpack"));
	const fs::path good = scratch.root / "good.wmpack";
	write_bytes(good, build({ stored_item("a.tga", bytes_of("x")) }));

	const std::uint64_t logged = wmpack_log_count();
	std::array<std::shared_ptr<const WmPack>, 8> packs;
	std::array<std::string, 8> codes;
	{
		std::vector<std::jthread> threads;
		for (std::size_t i = 0; i < packs.size(); ++i) {
			threads.emplace_back([&, i] {
				packs[i] = open_pack_shared(good).value_or(nullptr);
				const auto refused = open_pack_shared(file);
				codes[i] = refused ? "load" : refused.error().code;
			});
		}
	}
	for (std::size_t i = 0; i < packs.size(); ++i) {
		CHECK(packs[i] != nullptr);
		CHECK(packs[i] == packs[0]);
		CHECK(codes[i] == "bad_magic");
	}
	CHECK(wmpack_log_count() == logged + 1);
}

TEST_CASE("wmpack: large entries are unpacked one at a time") {
	const Bytes small = bytes_of("small");
	const Bytes large(33 * 1024 * 1024, 7);
	Item second = zlib_item(deflate_bytes(large), large);
	second.name = "b.tga";
	const auto pack = WmPack::open_bytes(build({ stored_item("a.tga", small), second }));
	REQUIRE(pack.has_value());
	const int before = wmpack_most_concurrent_large_unpacks();
	CHECK(pack->unpack(0).has_value());
	// A small entry is not counted.
	CHECK(wmpack_most_concurrent_large_unpacks() == before);

	std::atomic<int> good = 0;
	{
		std::latch start(4);
		std::vector<std::jthread> threads;
		for (int i = 0; i < 4; ++i) {
			threads.emplace_back([&] {
				start.arrive_and_wait();
				for (int round = 0; round < 3; ++round) {
					const auto raw = pack->unpack(1);
					good += raw && *raw == large;
				}
			});
		}
	}
	CHECK(good == 12);
	CHECK(wmpack_most_concurrent_large_unpacks() == 1);
}

TEST_CASE("wmpack: cache keys separate packs, entries and rewrites") {
	const auto a = WmPack::open(fixtures / "same_name_a.wmpack");
	const auto b = WmPack::open(fixtures / "same_name_b.wmpack");
	REQUIRE(a.has_value());
	REQUIRE(b.has_value());
	const auto key = [](const WmPack& pack, const char* name) {
		const auto index = pack.find(name);
		REQUIRE(index.has_value());
		return pack_cache_key(pack, pack.entries()[*index]);
	};
	const std::string shared_a = key(*a, "war3mapImported\\Shared.blp");
	CHECK(shared_a != key(*b, "war3mapImported\\Shared.blp"));
	CHECK(shared_a != key(*a, "Shot.mdx"));
	CHECK(shared_a == key(*a, "WAR3MAPIMPORTED/shared.BLP"));
	CHECK(shared_a.starts_with(std::string_view("\0wmpack:", 8)));
	CHECK(shared_a.contains(code_units(L"same_name_a.wmpack")));

	const ScratchFolder scratch(L"cache");
	const fs::path file = scratch.root / "pack.wmpack";
	// The same entry with the same CRC32, so only the size and the write time of the pack can differ.
	const Item item = stored_item("a.tga", bytes_of("same"));
	write_bytes(file, build({ item }));
	const auto time = fs::last_write_time(file);
	const auto first = WmPack::open(file);
	REQUIRE(first.has_value());
	CHECK(key(*first, "a.tga") == key(*WmPack::open(file), "a.tga"));

	fs::last_write_time(file, time + std::chrono::seconds(10));
	const auto touched = WmPack::open(file);
	REQUIRE(touched.has_value());
	CHECK(key(*first, "a.tga") != key(*touched, "a.tga"));

	write_bytes(file, build({ item, stored_item("b.tga", bytes_of("more")) }));
	fs::last_write_time(file, time);
	const auto grown = WmPack::open(file);
	REQUIRE(grown.has_value());
	CHECK(key(*first, "a.tga") != key(*grown, "a.tga"));
}

TEST_CASE("wmpack: a pack that changes on disk") {
	const ScratchFolder scratch(L"changed");
	const fs::path file = scratch.root / "pack.wmpack";
	const Bytes bytes = build({ stored_item("a.tga", bytes_of("content")) });
	write_bytes(file, bytes);
	const auto time = fs::last_write_time(file);
	const auto pack = WmPack::open(file);
	REQUIRE(pack.has_value());
	CHECK(pack->file_size() == bytes.size());
	CHECK(pack->modified() == time);
	CHECK(pack->path() == file);
	CHECK(pack->unpack(0).has_value());

	fs::last_write_time(file, time + std::chrono::seconds(10));
	CHECK(pack->unpack(0).error() == "pack_changed");
	// Not a fault of the entry.
	CHECK(pack->find("a.tga").has_value());
	fs::last_write_time(file, time);
	CHECK(pack->unpack(0).has_value());

	Bytes longer = bytes;
	longer.push_back(0);
	write_bytes(file, longer);
	fs::last_write_time(file, time);
	CHECK(pack->unpack(0).error() == "pack_changed");

	// Same size and time but other data: the CRC32 still guards.
	Bytes other = bytes;
	other.back() ^= 1;
	write_bytes(file, other);
	fs::last_write_time(file, time);
	CHECK(pack->unpack(0).error() == "crc_mismatch");

	// The pack is not held open, so it can be replaced or deleted.
	CHECK(fs::remove(file));
	CHECK(pack->unpack(0).error() == "pack_changed");
}

TEST_CASE("wmpack: files that cannot be read and unusual paths") {
	const ScratchFolder scratch(L"paths");
	for (const fs::path& path : { scratch.root / "absent.wmpack", scratch.root, fs::path() }) {
		const auto pack = WmPack::open(path);
		REQUIRE_FALSE(pack.has_value());
		CHECK(pack.error().code == "read_error");
	}
	const fs::path unicode = scratch.root / L"\u6F22\u0416" / L"\u00E9.wmpack";
	write_bytes(unicode, read_bytes(fixtures / "minimal.wmpack"));
	const auto pack = WmPack::open(unicode);
	REQUIRE(pack.has_value());
	CHECK(pack->unpack(0).has_value());
	CHECK(pack_cache_key(*pack, pack->entries()[0]).contains(code_units(L"\u00E9.wmpack")));
}

TEST_CASE("wmpack: every prefix of a pack") {
	const Bytes minimal = read_bytes(fixtures / "minimal.wmpack");
	REQUIRE(minimal.size() == 161);
	const ScratchFolder scratch(L"prefix");
	for (std::size_t length = 0; length <= minimal.size(); ++length) {
		CAPTURE(length);
		const Bytes prefix(minimal.begin(), minimal.begin() + length);
		const std::string wanted = length == minimal.size() ? "load" : length < 40 ? "short_file" : "size_mismatch";
		CHECK(open_code(prefix) == wanted);
		write_bytes(scratch.root / "cut.wmpack", prefix);
		const auto pack = WmPack::open(scratch.root / "cut.wmpack");
		CHECK((pack ? std::string("load") : pack.error().code) == wanted);
	}

	// With a header that admits to the shorter length, the later checks must catch it.
	for (const char* file : { "minimal.wmpack", "full.wmpack" }) {
		const Bytes whole = read_bytes(fixtures / file);
		for (std::size_t length = 40; length < whole.size(); ++length) {
			CAPTURE(length);
			Bytes prefix(whole.begin(), whole.begin() + length);
			put<std::uint64_t>(prefix, 32, length);
			fix_table_crc(prefix);
			CHECK(open_code(prefix) != "load");
			check_damaged(prefix);
		}
	}
}

TEST_CASE("wmpack: damaged bytes of a small pack") {
	const Bytes minimal = read_bytes(fixtures / "minimal.wmpack");
	const auto original = WmPack::open_bytes(minimal)->unpack(0);
	REQUIRE(original.has_value());

	for (std::size_t at = 0; at < minimal.size(); ++at) {
		CAPTURE(at);
		for (const std::uint8_t mask : { 0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x80, 0xFF }) {
			Bytes bytes = minimal;
			bytes[at] ^= mask;
			check_damaged(bytes);
			const auto pack = WmPack::open_bytes(bytes);
			// The tables are covered by their checksum.
			if (at >= 40 && at < 117) {
				REQUIRE_FALSE(pack.has_value());
				CHECK(pack.error().code == "table_crc");
			}
			// A damaged blob never yields other data.
			if (pack && at >= 117) {
				const auto raw = pack->unpack(0);
				if (raw) {
					CHECK(*raw == *original);
				}
			}
		}
	}

	// With the checksum repaired, the damage reaches the record and name checks.
	for (const char* file : { "minimal.wmpack", "full.wmpack" }) {
		const Bytes whole = read_bytes(fixtures / file);
		const std::size_t table_end = 40 + 72 * get(whole, 16, 4) + get(whole, 24, 4);
		for (std::size_t at = 0; at < whole.size(); ++at) {
			CAPTURE(at);
			for (const std::uint8_t mask : { 0x01, 0x80, 0xFF }) {
				Bytes bytes = whole;
				bytes[at] ^= mask;
				if (at < table_end) {
					fix_table_crc(bytes);
				}
				check_damaged(bytes);
			}
		}
	}
}

TEST_CASE("wmpack: extreme values in every numeric field") {
	const Bytes full = read_bytes(fixtures / "full.wmpack");
	const std::uint64_t extremes[] = { 0,          1,          15,         16,         39,         71,         259,       260,
									   4096,       4097,       0x7FFFFFFF, 0x80000000, 0xFFFFFFF0, 0xFFFFFFFF, 268'435'456,
									   0x100000000, 0x7FFFFFFFFFFFFFFF, 0x8000000000000000, 0xFFFFFFFFFFFFFFF0, 0xFFFFFFFFFFFFFFFF };
	// Offset and width of every numeric header field, then of every record field.
	std::vector<std::pair<std::size_t, std::size_t>> fields = { { 4, 2 }, { 6, 2 },  { 8, 4 },  { 12, 4 }, { 16, 4 },
																{ 20, 4 }, { 24, 4 }, { 28, 4 }, { 32, 8 } };
	for (std::size_t i = 0; i < get(full, 16, 4); ++i) {
		const std::size_t record = 40 + 72 * i;
		for (const auto& [offset, width] : { std::pair<std::size_t, std::size_t> { 4, 4 }, { 12, 2 }, { 14, 2 }, { 16, 4 }, { 20, 4 },
											 { 24, 8 }, { 32, 8 }, { 40, 8 }, { 48, 4 } }) {
			fields.emplace_back(record + offset, width);
		}
	}
	for (const auto& [at, width] : fields) {
		CAPTURE(at);
		for (const std::uint64_t value : extremes) {
			Bytes bytes = full;
			for (std::size_t i = 0; i < width; ++i) {
				bytes[at + i] = static_cast<std::uint8_t>(value >> (8 * i));
			}
			if (at != 28) {
				fix_table_crc(bytes);
			}
			check_damaged(bytes);
		}
	}
}

namespace {
	/// A model with one geoset and these texture strings, as MDX version 800 bytes.
	Bytes mdx_bytes(const std::vector<std::string>& textures = {}, const std::function<void(mdx::MDX&)>& change = {}) {
		auto parsed = mdx::MDX::from_mdl(read_text_file(fs::path(MDL_FIXTURES_DIR) / "minimal_v800.mdl"));
		REQUIRE(parsed.has_value());
		mdx::MDX& model = parsed.value();
		for (const std::string& name : textures) {
			model.textures.push_back(mdx::Texture { .replaceable_id = 0, .file_name = name, .flags = 0 });
		}
		if (change) {
			change(model);
		}
		const auto buffer = model.to_mdx(800).buffer;
		return Bytes(buffer.begin(), buffer.end());
	}

	std::string error_of(const std::expected<LoadedModel, std::string>& loaded) {
		return loaded ? std::string("loaded") : loaded.error();
	}
}

TEST_CASE("wmpack: a model that failed to unpack still says it cannot be used when it is loaded again") {
	const ScratchFolder scratch(L"again");
	Item damaged = model_item("Shot.mdx", mdx_bytes());
	damaged.crc ^= 1;
	const fs::path file = scratch.root / "x.wmpack";
	write_bytes(file, build({ damaged }));

	const std::uint64_t logged = wmpack_log_count();
	for (int attempt = 0; attempt < 3; ++attempt) {
		CAPTURE(attempt);
		CHECK(error_of(load_model_from_disk(file / "Shot.mdx")) == "Shot.mdx in x.wmpack cannot be used (crc_mismatch)");
		CHECK(error_of(load_model_from_disk(file / "SHOT.mdl")) == "SHOT.mdx in x.wmpack cannot be used (crc_mismatch)");
	}
	CHECK(wmpack_log_count() == logged + 1);
}

TEST_CASE("wmpack: a model loads from a pack entry path with the textures of that pack") {
	const ScratchFolder scratch(L"load");
	const Bytes model = mdx_bytes({ "a.blp", "b.blp" });
	const fs::path file = scratch.root / "x.wmpack";
	write_bytes(file, build({ model_item("Shot.mdx", model), blp_item("a.blp", bytes_of("BLP1 packed")) }));
	write_bytes(scratch.root / "b.blp", bytes_of("BLP1 beside"));

	const fs::path generic = file.generic_wstring() + L"/Shot.mdx";
	for (const fs::path& path : { file / "Shot.mdx", file / "SHOT.MDX", file / "Shot.mdl", file / "shot.MDL", generic }) {
		CAPTURE(utf8_from_path(path));
		for (const auto& loaded : { load_model_from_disk(path), load_browser_model(path) }) {
			REQUIRE_MESSAGE(loaded.has_value(), error_of(loaded));
			CHECK(loaded->mdx->textures.back().file_name == fs::path("b.blp"));
			const auto packed = loaded->textures.find("a.blp");
			REQUIRE(packed.has_value());
			CHECK(packed->pack != nullptr);
			CHECK(packed->file.empty());
			// Never the folder beside the pack.
			CHECK_FALSE(loaded->textures.find("b.blp").has_value());
		}
	}

	const auto direct = load_pack_model(PackPath { .pack = file, .entry = "Shot.mdl" });
	CHECK_MESSAGE(direct.has_value(), error_of(direct));
	CHECK(error_of(load_model_from_disk(file / "Other.mdx")) == "Other.mdx is not in x.wmpack");
	CHECK(error_of(load_model_from_disk(file / "Other.mdl")) == "Other.mdx is not in x.wmpack");
	CHECK(error_of(load_model_from_disk(file / "a.blp")) == "a.blp in x.wmpack is not a model");
	CHECK(list_pack_models(file).value() == std::vector<std::string> { "Shot.mdx" });

	// A loose model in a real folder named like a pack is still a loose model, with its own folder for textures.
	const fs::path loose = scratch.root / "folder.wmpack" / "Loose.mdx";
	write_bytes(loose, model);
	write_bytes(loose.parent_path() / "b.blp", bytes_of("BLP1 beside"));
	const auto from_folder = load_model_from_disk(loose);
	REQUIRE_MESSAGE(from_folder.has_value(), error_of(from_folder));
	const auto beside = from_folder->textures.find("b.blp");
	REQUIRE(beside.has_value());
	CHECK(beside->pack == nullptr);
}

TEST_CASE("wmpack: bare and unreadable pack paths load no model") {
	const ScratchFolder scratch(L"bare_load");
	const fs::path file = scratch.root / "x.wmpack";
	write_bytes(file, build({ model_item("Shot.mdx", mdx_bytes()) }));
	const std::string wanted = "x.wmpack names no model inside the pack";
	for (const fs::path& path : { file, fs::path(file.wstring() + L"\\"), fs::path(file.generic_wstring() + L"//") }) {
		CHECK(error_of(load_model_from_disk(path)) == wanted);
		CHECK(error_of(load_browser_model(path)) == wanted);
	}
	// A map or game path as well.
	CHECK(error_of(load_browser_model(L"war3mapImported\\x.wmpack")) == wanted);
	CHECK(error_of(load_browser_model(L"x.wmpack/")) == wanted);

	// A pack file reached through a real folder named like a pack names no model either.
	const fs::path nested = scratch.root / "outer.wmpack" / "inner.wmpack";
	write_bytes(nested, build({}));
	CHECK(error_of(load_model_from_disk(nested)) == "inner.wmpack names no model inside the pack");

	const fs::path refused = scratch.root / "bad.wmpack";
	write_bytes(refused, read_bytes(fixtures / "bad_magic.wmpack"));
	CHECK(error_of(load_model_from_disk(refused / "Shot.mdx"))
		== "bad.wmpack is not a readable effect pack: the file does not start with WMPK (bad_magic)");
	CHECK(list_pack_models(refused).error().code == "bad_magic");
	CHECK(error_of(load_model_from_disk(scratch.root / "absent.wmpack" / "Shot.mdx"))
			  .starts_with("absent.wmpack is not a readable effect pack: "));
	CHECK_FALSE(load_model_from_disk(scratch.root / "real" / "Shot.mdx").has_value());
}

TEST_CASE("wmpack: damaged models in a pack are errors, never a crash") {
	// Both model formats; plain loop, as SUBCASE is unreliable in one.
	for (const std::string format : { "MDX8", "MDXR" }) {
		CAPTURE(format);
		const ScratchFolder scratch(std::format(L"damaged_models_{}", std::wstring(format.begin(), format.end())));
		const Bytes good = mdx_bytes({ "a.blp" });
		int packs = 0;
		const auto model_item = [&](const std::string& name, const Bytes& raw) {
			Item item = wmpack_build::model_item(name, raw);
			item.format = format;
			return item;
		};
		// Loads `item` as the only model of a new pack.
		const auto load = [&](const Item& item) {
			const fs::path file = scratch.root / std::format("p{}.wmpack", packs++);
			write_bytes(file, build({ item }));
			std::expected<LoadedModel, std::string> loaded = std::unexpected(std::string("not run"));
			CHECK_NOTHROW(loaded = load_model_from_disk(file / "Shot.mdx"));
			return loaded;
		};
		REQUIRE(load(model_item("Shot.mdx", good)).has_value());

		CHECK(error_of(load(model_item("Shot.mdx", bytes_of("this is not a model")))) == "This is not an MDX file.");
		CHECK(error_of(load(model_item("Shot.mdx", {}))) == "This is not an MDX file.");

		// A wrong magic number, and a version 1000 header followed by garbage.
		Bytes magic = good;
		magic[0] = 'X';
		CHECK(error_of(load(model_item("Shot.mdx", magic))) == "This is not an MDX file.");
		Bytes garbage = bytes_of("MDLXVERS");
		garbage.resize(16 + 64, 0xFF);
		put<std::uint32_t>(garbage, 8, 4);
		put<std::uint32_t>(garbage, 12, 1000);
		const auto junk = load(model_item("Shot.mdx", garbage));
		REQUIRE_FALSE(junk.has_value());
		CHECK(junk.error().contains("is not a readable model"));

		// Cut short: what the same bytes give as a loose file, and an error text whenever that is no model.
		std::size_t refused = 0;
		for (std::size_t i = 1; i <= 10; ++i) {
			const std::size_t length = good.size() * i / 11;
			CAPTURE(length);
			const Bytes cut(good.begin(), good.begin() + length);
			const fs::path loose = scratch.root / "cut.mdx";
			write_bytes(loose, cut);
			const auto from_pack = load(model_item("Shot.mdx", cut));
			CHECK(from_pack.has_value() == load_model_from_disk(loose).has_value());
			if (!from_pack) {
				CHECK_FALSE(from_pack.error().empty());
				++refused;
			}
		}
		CHECK(refused > 0);

		// A vertex count far past the chunk.
		Bytes forged = good;
		constexpr std::string_view tag = "VRTX";
		const auto vertices = std::search(forged.begin(), forged.end(), tag.begin(), tag.end());
		REQUIRE(vertices != forged.end());
		put<std::uint32_t>(forged, static_cast<std::size_t>(vertices - forged.begin()) + 4, 0x7FFFFFFF);
		const auto past = load(model_item("Shot.mdx", forged));
		REQUIRE_FALSE(past.has_value());
		CHECK(past.error().starts_with("Shot.mdx in "));
		CHECK(past.error().contains("is not a readable model"));

		const auto undrawable = load(model_item("Shot.mdx", mdx_bytes({}, [](mdx::MDX& m) { m.geosets[0].faces[2] = 9; })));
		REQUIRE_FALSE(undrawable.has_value());
		CHECK(undrawable.error().contains("damaged"));

		Item bad_zlib = model_item("Shot.mdx", good);
		bad_zlib.compression = 1;
		CHECK(error_of(load(bad_zlib)).ends_with("cannot be used (bad_zlib)"));
		Item bad_crc = model_item("Shot.mdx", good);
		bad_crc.crc ^= 1;
		CHECK(error_of(load(bad_crc)).ends_with("cannot be used (crc_mismatch)"));
		// The same pack says the same of it the next time.
		const fs::path last = scratch.root / std::format("p{}.wmpack", packs - 1);
		CHECK(error_of(load_model_from_disk(last / "Shot.mdx")).ends_with("cannot be used (crc_mismatch)"));

		// A lack of memory is reported and the next try works.
		const fs::path file = scratch.root / "memory.wmpack";
		write_bytes(file, build({ model_item("Shot.mdx", good) }));
		wmpack_fail_next_allocation();
		CHECK(error_of(load_model_from_disk(file / "Shot.mdx")) == "Shot.mdx in memory.wmpack cannot be used (out_of_memory)");
		CHECK(load_model_from_disk(file / "Shot.mdx").has_value());
	}
}

TEST_CASE("wmpack: real packs under HIVEWE_WMPACK_DIR") {
	const auto root = env("HIVEWE_WMPACK_DIR");
	if (!root) {
		MESSAGE("HIVEWE_WMPACK_DIR is not set: no real packs checked");
		return;
	}
	std::size_t packs = 0;
	std::size_t entries = 0;
	std::size_t models = 0;
	std::size_t loaded_models = 0;
	std::size_t texture_strings = 0;
	std::size_t source_hits = 0;
	std::map<std::string, std::size_t> kinds;
	for (const auto& file : fs::recursive_directory_iterator(fs::path(*root))) {
		if (!file.is_regular_file() || !has_pack_extension(file.path())) {
			continue;
		}
		const std::u8string text = file.path().u8string();
		const std::string path(text.begin(), text.end());
		CAPTURE(path);
		const auto pack = WmPack::open(file.path());
		CHECK_MESSAGE(pack.has_value(), pack.error().code);
		if (!pack) {
			continue;
		}
		++packs;
		for (std::size_t i = 0; i < pack->entries().size(); ++i) {
			const PackEntry& entry = pack->entries()[i];
			CAPTURE(entry.name);
			++entries;
			const std::string type(entry.type.begin(), entry.type.end());
			++kinds[std::format("{}/{}/{}", type, std::string(entry.format.begin(), entry.format.end()), entry.compression)];
			CHECK(entry.status == PackEntryStatus::ok);
			const auto raw = pack->unpack(i);
			CHECK_MESSAGE(raw.has_value(), raw.error());
			if (!raw || type != "MODL") {
				continue;
			}
			++models;
			const auto model = load_pack_model(PackPath { .pack = fs::absolute(file.path()), .entry = entry.name });
			CHECK_MESSAGE(model.has_value(), model.error());
			if (!model) {
				continue;
			}
			++loaded_models;
			for (const mdx::Texture& texture : model->mdx->textures) {
				if (texture.replaceable_id != 0 || texture.file_name.empty()) {
					continue;
				}
				const std::string name = texture.file_name.string();
				CAPTURE(name);
				++texture_strings;
				const auto found = model->textures.find(texture.file_name);
				CHECK(found.has_value());
				source_hits += found.has_value();
			}
		}
	}
	MESSAGE("real packs checked: " << packs << ", entries: " << entries << ", models: " << models << ", loaded: " << loaded_models
								   << ", texture strings: " << texture_strings << ", found in their pack: " << source_hits);
	for (const auto& [kind, count] : kinds) {
		MESSAGE("  type/format/compression " << kind << ": " << count);
	}
	CHECK(packs > 0);
}

// Nothing that loads without packs is refused: set HIVEWE_WMPACK_LOOSE_DIR to a folder of loose models (read only).
TEST_CASE("wmpack: loose models under HIVEWE_WMPACK_LOOSE_DIR load as before") {
	const auto root = env("HIVEWE_WMPACK_LOOSE_DIR");
	if (!root) {
		MESSAGE("HIVEWE_WMPACK_LOOSE_DIR is not set: no loose models checked");
		return;
	}
	std::size_t files = 0;
	std::size_t parsed = 0;
	std::size_t loaded_models = 0;
	std::size_t texture_strings = 0;
	std::size_t beside = 0;
	for (const auto& file : fs::recursive_directory_iterator(fs::absolute(fs::path(*root)))) {
		if (!file.is_regular_file() || name_key(utf8_from_path(file.path().extension())) != ".mdx") {
			continue;
		}
		CAPTURE(utf8_from_path(file.path()));
		++files;
		bool reads = false;
		try {
			if (auto reader = read_file(file.path())) {
				reads = parse_drawable_mdx(*reader).has_value();
			}
		} catch (const std::exception&) {
		}
		parsed += reads;
		const auto model = load_model_from_disk(file.path());
		CHECK_MESSAGE(model.has_value() == reads, error_of(model));
		if (!model) {
			continue;
		}
		++loaded_models;
		for (const mdx::Texture& texture : model->mdx->textures) {
			if (texture.replaceable_id != 0 || texture.file_name.empty()) {
				continue;
			}
			++texture_strings;
			const auto found = model->textures.find(texture.file_name);
			if (found) {
				CHECK(found->pack == nullptr);
				++beside;
			}
		}
	}
	MESSAGE("loose models checked: " << files << ", drawable: " << parsed << ", loaded: " << loaded_models
									 << ", texture strings: " << texture_strings << ", found beside: " << beside);
	CHECK(files > 0);
}
