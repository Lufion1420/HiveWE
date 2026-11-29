#define DOCTEST_CONFIG_USE_STD_HEADERS
#include <doctest/doctest.h>
#include <zlib.h>

import std;
import types;
import no_init_allocator;
import BinaryReader;
import MDX;
import ModelFolder;
import WmPack;

namespace fs = std::filesystem;

// Asana 1220963798776370: the .wmpack effect pack reader. Spec: WarMash docs/formats/effect-pack.md.

namespace {
	using Bytes = std::vector<std::uint8_t>;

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

	void write_bytes(const fs::path& path, const Bytes& bytes) {
		fs::create_directories(path.parent_path());
		std::ofstream out(path, std::ios::binary | std::ios::trunc);
		out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
		REQUIRE(out.good());
	}

	Bytes bytes_of(const std::string_view text) {
		return Bytes(text.begin(), text.end());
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

	template <typename T>
	void put(Bytes& bytes, const std::size_t at, const T value) {
		REQUIRE(at + sizeof(T) <= bytes.size());
		for (std::size_t i = 0; i < sizeof(T); ++i) {
			bytes[at + i] = static_cast<std::uint8_t>(static_cast<std::uint64_t>(value) >> (8 * i));
		}
	}

	std::uint64_t get(const Bytes& bytes, const std::size_t at, const std::size_t width) {
		std::uint64_t value = 0;
		for (std::size_t i = 0; i < width; ++i) {
			value |= static_cast<std::uint64_t>(bytes[at + i]) << (8 * i);
		}
		return value;
	}

	std::uint32_t crc_of(const std::uint8_t* data, const std::size_t size) {
		return size == 0 ? 0 : static_cast<std::uint32_t>(crc32_z(0, data, size));
	}

	/// Writes the table CRC that matches the current header fields, if they describe a table inside the buffer.
	void fix_table_crc(Bytes& bytes) {
		if (bytes.size() < 40) {
			return;
		}
		const std::uint64_t header = get(bytes, 8, 4);
		const std::uint64_t end = header + get(bytes, 16, 4) * get(bytes, 20, 4) + get(bytes, 24, 4);
		if (header >= 40 && end >= header && end <= bytes.size()) {
			put<std::uint32_t>(bytes, 28, crc_of(bytes.data() + header, end - header));
		}
	}

	struct Item {
		std::string name = "a.tga";
		Bytes stored;
		std::uint64_t raw_size = 0;
		std::uint32_t crc = 0;
		std::uint16_t compression = 0;
		std::string type = "TEXR";
		std::string format = "TGA ";
		std::uint16_t flags = 0;
		std::uint32_t version = 1;
	};

	Item stored_item(const std::string& name, const Bytes& raw) {
		return Item { .name = name, .stored = raw, .raw_size = raw.size(), .crc = crc_of(raw.data(), raw.size()) };
	}

	/// An entry whose stored bytes are `stream` and whose record promises `raw`.
	Item zlib_item(const Bytes& stream, const Bytes& raw) {
		Item item = stored_item("a.tga", raw);
		item.stored = stream;
		item.compression = 1;
		return item;
	}

	/// The canonical layout: header 40, records 72, names, then the blobs at multiples of 16.
	Bytes build(const std::vector<Item>& items) {
		std::size_t strings = 0;
		for (const Item& item : items) {
			strings += item.name.size();
		}
		const std::size_t table_end = 40 + 72 * items.size() + strings;

		Bytes bytes(table_end, 0);
		std::memcpy(bytes.data(), "WMPK", 4);
		put<std::uint16_t>(bytes, 4, 1);
		put<std::uint32_t>(bytes, 8, 40);
		put<std::uint32_t>(bytes, 16, static_cast<std::uint32_t>(items.size()));
		put<std::uint32_t>(bytes, 20, 72);
		put<std::uint32_t>(bytes, 24, static_cast<std::uint32_t>(strings));

		std::size_t name_at = 0;
		for (std::size_t i = 0; i < items.size(); ++i) {
			const Item& item = items[i];
			const std::size_t record = 40 + 72 * i;
			bytes.resize((bytes.size() + 15) / 16 * 16, 0);
			std::memcpy(&bytes[record], item.type.data(), 4);
			put<std::uint32_t>(bytes, record + 4, item.version);
			std::memcpy(&bytes[record + 8], item.format.data(), 4);
			put<std::uint16_t>(bytes, record + 12, item.compression);
			put<std::uint16_t>(bytes, record + 14, item.flags);
			put<std::uint32_t>(bytes, record + 16, static_cast<std::uint32_t>(name_at));
			put<std::uint32_t>(bytes, record + 20, static_cast<std::uint32_t>(item.name.size()));
			put<std::uint64_t>(bytes, record + 24, bytes.size());
			put<std::uint64_t>(bytes, record + 32, item.stored.size());
			put<std::uint64_t>(bytes, record + 40, item.raw_size);
			put<std::uint32_t>(bytes, record + 48, item.crc);
			std::copy(item.name.begin(), item.name.end(), bytes.begin() + 40 + 72 * items.size() + name_at);
			name_at += item.name.size();
			bytes.insert(bytes.end(), item.stored.begin(), item.stored.end());
		}
		put<std::uint64_t>(bytes, 32, bytes.size());
		fix_table_crc(bytes);
		return bytes;
	}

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

	/// window_bits 15: zlib wrapper, 31: gzip wrapper, -15: raw deflate.
	Bytes deflate_bytes(const Bytes& raw, const int window_bits = 15, const std::string_view dictionary = {}, const int level = 6) {
		z_stream stream {};
		REQUIRE(deflateInit2(&stream, level, Z_DEFLATED, window_bits, 8, Z_DEFAULT_STRATEGY) == Z_OK);
		if (!dictionary.empty()) {
			const auto* words = reinterpret_cast<const Bytef*>(dictionary.data());
			REQUIRE(deflateSetDictionary(&stream, words, static_cast<uInt>(dictionary.size())) == Z_OK);
		}
		Bytes out(deflateBound(&stream, static_cast<uLong>(raw.size())) + 64);
		Bytes in = raw;
		stream.next_in = in.data();
		stream.avail_in = static_cast<uInt>(in.size());
		stream.next_out = out.data();
		stream.avail_out = static_cast<uInt>(out.size());
		REQUIRE(deflate(&stream, Z_FINISH) == Z_STREAM_END);
		out.resize(stream.total_out);
		deflateEnd(&stream);
		return out;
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
	REQUIRE(files.size() == 43);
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

TEST_CASE("wmpack: split a pack path") {
	const ScratchFolder scratch(L"split");
	const auto split = [](const fs::path& path) {
		const auto result = split_pack_path(path);
		REQUIRE_MESSAGE(result.has_value(), result.error());
		return *result;
	};

	const auto simple = split(scratch.root / "fire" / "Shot.WMPACK" / "Shot.mdx");
	REQUIRE(simple.has_value());
	CHECK(simple->pack == scratch.root / "fire" / "Shot.WMPACK");
	CHECK(simple->entry == "Shot.mdx");

	// A later pack segment is part of the entry name, and the separators stay as written.
	const auto nested = split(L"a.wmpack\\sub/b.wmpack\\c.mdx");
	REQUIRE(nested.has_value());
	CHECK(nested->pack == fs::path(L"a.wmpack"));
	CHECK(nested->entry == "sub/b.wmpack\\c.mdx");

	const auto unicode = split(scratch.root / L"\u6F22" / L"\u00E9.wMpAcK" / L"\u00C9\u6F22.mdx");
	REQUIRE(unicode.has_value());
	CHECK(unicode->pack == scratch.root / L"\u6F22" / L"\u00E9.wMpAcK");
	CHECK(unicode->entry == "\xC3\x89\xE6\xBC\xA2.mdx");

	for (const wchar_t* bare : { L"x.wmpack", L"x.wmpack\\", L"folder/x.WmPack/", L".wmpack" }) {
		const auto result = split_pack_path(scratch.root / bare);
		REQUIRE_FALSE(result.has_value());
		CHECK(result.error().starts_with("bare pack path"));
	}
	for (const wchar_t* plain : { L"model.mdx", L"a.wmpackx\\b.mdx", L"a.wmpack.bak/b.mdx", L"wmpack/b.mdx", L"" }) {
		CHECK_FALSE(split(plain).has_value());
	}
	// An unpaired surrogate has no UTF-8 form: an error, not a throw.
	CHECK_FALSE(split_pack_path(std::wstring(L"x.wmpack\\") + static_cast<wchar_t>(0xD800)).has_value());

	// A file at the exact path wins, in a real folder named like a pack as well.
	write_bytes(scratch.root / "real.wmpack" / "Shot.mdx", bytes_of("x"));
	CHECK_FALSE(split(scratch.root / "real.wmpack" / "Shot.mdx").has_value());
	const auto missing = split(scratch.root / "real.wmpack" / "Other.mdx");
	REQUIRE(missing.has_value());
	CHECK(missing->entry == "Other.mdx");
	write_bytes(scratch.root / "file.wmpack", bytes_of("x"));
	CHECK_FALSE(split(scratch.root / "file.wmpack").has_value());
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
	CHECK(shared_a.contains("same_name_a.wmpack"));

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
	CHECK(pack_cache_key(*pack, pack->entries()[0]).contains("\xC3\xA9.wmpack"));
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

TEST_CASE("wmpack: real packs under HIVEWE_WMPACK_DIR") {
	const auto root = env("HIVEWE_WMPACK_DIR");
	if (!root) {
		MESSAGE("HIVEWE_WMPACK_DIR is not set: no real packs checked");
		return;
	}
	std::size_t packs = 0;
	std::size_t entries = 0;
	std::size_t models = 0;
	std::size_t texture_strings = 0;
	std::map<std::string, std::size_t> kinds;
	for (const auto& file : fs::recursive_directory_iterator(fs::path(*root))) {
		const std::u8string extension = file.path().extension().u8string();
		if (!file.is_regular_file() || name_key(std::string(extension.begin(), extension.end())) != ".wmpack") {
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
			BinaryReader reader(std::vector<u8, default_init_allocator<u8>>(raw->begin(), raw->end()));
			std::expected<std::shared_ptr<mdx::MDX>, std::string> model = std::unexpected("not parsed");
			CHECK_NOTHROW(model = parse_drawable_mdx(reader));
			CHECK_MESSAGE(model.has_value(), model.error());
			if (!model) {
				continue;
			}
			++models;
			for (const mdx::Texture& texture : (*model)->textures) {
				if (texture.replaceable_id != 0 || texture.file_name.empty()) {
					continue;
				}
				const std::string name = texture.file_name.string();
				CAPTURE(name);
				const auto found = pack->find(name);
				CHECK(found.has_value());
				if (found) {
					CHECK(std::string_view(pack->entries()[*found].type.data(), 4) == "TEXR");
					++texture_strings;
				}
			}
		}
	}
	MESSAGE("real packs checked: " << packs << ", entries: " << entries << ", models parsed: " << models
								   << ", texture strings resolved: " << texture_strings);
	for (const auto& [kind, count] : kinds) {
		MESSAGE("  type/format/compression " << kind << ": " << count);
	}
	CHECK(packs > 0);
}
