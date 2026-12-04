module;

// #include instead of `import std`: ModelTextureSource imports this module and Qt .cpp files see it.
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <expected>
#include <filesystem>
#include <format>
#include <fstream>
#include <memory>
#include <mutex>
#include <new>
#include <optional>
#include <print>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_map>
#include <utility>
#include <vector>

#include <zlib.h>

export module WmPack;

namespace fs = std::filesystem;

/// Reader for `.wmpack` effect packs, format version 1.1. The spec is WarMash docs/formats/effect-pack.md (check numbers and reason codes
/// below are its "Reader check list"). A pack is untrusted input: no field is used before it is checked, and nothing is thrown out of
/// WmPack::open or WmPack::unpack. Entry names are never used as filesystem paths. A model payload (MDX8 or MDXR) is not checked against
/// its VERS: the MDX reader loads it by the version it holds. There is no writer.

/// Why a pack was refused. `code` is the spec reason code, or `read_error` / `out_of_memory` when the file could not be read at all.
export struct PackRefusal {
	std::string code;
	std::string message;
};

export enum class PackEntryStatus {
	ok,
	/// A type this reader does not know.
	skipped,
	/// Failed an entry check at open; `PackEntry::reason` says which.
	unusable,
};

export struct PackEntry {
	std::array<char, 4> type {};
	std::array<char, 4> format {};
	std::uint16_t compression = 0;
	std::uint16_t flags = 0;
	std::uint32_t version = 0;
	std::uint32_t crc32 = 0;
	std::uint64_t data_offset = 0;
	std::uint64_t stored_size = 0;
	std::uint64_t raw_size = 0;
	/// The name as stored: valid UTF-8, either separator.
	std::string name;
	/// name_key of the name.
	std::string key;
	PackEntryStatus status = PackEntryStatus::ok;
	/// The reason code of an unusable entry, empty otherwise.
	std::string reason;
};

/// The key all name matching uses: "/" becomes "\", A-Z become a-z, every other byte stays (no Unicode folding, no locale).
export std::string name_key(const std::string_view name) {
	std::string key(name);
	for (char& c : key) {
		if (c == '/') {
			c = '\\';
		} else if (c >= 'A' && c <= 'Z') {
			c = static_cast<char>(c - 'A' + 'a');
		}
	}
	return key;
}

/// The name rules of check 14: 1 to 259 bytes, strict UTF-8 (RFC 3629), no byte below 0x20, no ":", and no segment that is empty,
/// "." or "..". Both "/" and "\" separate segments.
export bool valid_name(const std::string_view name) {
	if (name.empty() || name.size() > 259) {
		return false;
	}

	for (std::size_t i = 0; i < name.size();) {
		const auto lead = static_cast<unsigned char>(name[i]);
		if (lead < 0x80) {
			if (lead < 0x20 || lead == ':') {
				return false;
			}
			++i;
			continue;
		}

		// The range of the second byte excludes overlong forms, surrogates and everything above U+10FFFF.
		std::size_t following = 0;
		unsigned char low = 0x80;
		unsigned char high = 0xBF;
		if (lead >= 0xC2 && lead <= 0xDF) {
			following = 1;
		} else if (lead >= 0xE0 && lead <= 0xEF) {
			following = 2;
			low = lead == 0xE0 ? 0xA0 : low;
			high = lead == 0xED ? 0x9F : high;
		} else if (lead >= 0xF0 && lead <= 0xF4) {
			following = 3;
			low = lead == 0xF0 ? 0x90 : low;
			high = lead == 0xF4 ? 0x8F : high;
		} else {
			return false;
		}
		if (name.size() - i <= following) {
			return false;
		}
		for (std::size_t k = 1; k <= following; ++k) {
			const auto byte = static_cast<unsigned char>(name[i + k]);
			if (byte < (k == 1 ? low : 0x80) || byte > (k == 1 ? high : 0xBF)) {
				return false;
			}
		}
		i += following + 1;
	}

	for (std::size_t start = 0; start <= name.size();) {
		const std::size_t end = std::min(name.find_first_of("/\\", start), name.size());
		const std::string_view segment = name.substr(start, end - start);
		if (segment.empty() || segment == "." || segment == "..") {
			return false;
		}
		start = end + 1;
	}
	return true;
}

/// A path that points into a pack.
export struct PackPath {
	fs::path pack;
	/// The entry name as the path spells it, UTF-8. Match it with WmPack::find.
	std::string entry;
};

namespace wmpack_detail {
	/// True when `text` ends in ".wmpack", ASCII case ignored.
	bool ends_in_pack_extension(const std::basic_string_view<fs::path::value_type> text) {
		using Char = fs::path::value_type;
		constexpr std::string_view extension = ".wmpack";
		return text.size() >= extension.size()
			&& std::equal(extension.begin(), extension.end(), text.end() - extension.size(), [](const char wanted, Char c) {
				   if (c >= Char('A') && c <= Char('Z')) {
					   c = static_cast<Char>(c - Char('A') + Char('a'));
				   }
				   return c == static_cast<Char>(wanted);
			   });
	}
}

/// True when the path itself ends in ".wmpack" (ASCII case ignored): the name of a pack, not of something inside one.
export bool has_pack_extension(const fs::path& path) {
	return wmpack_detail::ends_in_pack_extension(path.native());
}

/// The error of a path that ends with its pack segment.
export constexpr std::string_view bare_pack_path_error = "bare pack path: it names no entry inside the pack";

/// Splits "<folders>\X.wmpack\<entry>" by its text alone; the disk is not looked at. No value inside the expected means "not a pack
/// path": no segment ends in ".wmpack" (ASCII case ignored). Otherwise the first such segment ends the pack path and the rest, later
/// ".wmpack" segments included, is the entry. A path with nothing but separators after the pack segment is the error
/// bare_pack_path_error; an entry that has no UTF-8 form is another error. Never throws.
export std::expected<std::optional<PackPath>, std::string> parse_pack_path(const fs::path& path) {
	try {
		using Char = fs::path::value_type;
		const fs::path::string_type& text = path.native();
		const auto is_separator = [](const Char c) { return c == Char('/') || c == Char('\\'); };

		std::size_t start = 0;
		for (std::size_t i = 0; i <= text.size(); ++i) {
			if (i < text.size() && !is_separator(text[i])) {
				continue;
			}
			if (wmpack_detail::ends_in_pack_extension(std::basic_string_view<Char>(text).substr(start, i - start))) {
				if (std::all_of(text.begin() + i, text.end(), is_separator)) {
					return std::unexpected(std::string(bare_pack_path_error));
				}
				const std::u8string entry = fs::path(text.substr(i + 1)).u8string();
				return PackPath { .pack = fs::path(text.substr(0, i)), .entry = std::string(entry.begin(), entry.end()) };
			}
			start = i + 1;
		}
		return std::nullopt;
	} catch (const std::exception&) {
		return std::unexpected("the pack path cannot be read");
	}
}

/// parse_pack_path for an absolute path on disk, with the spec's rules in order: a bare pack path is refused even when a file exists
/// there (rule 7); otherwise whatever exists at the exact path wins (rule 3) and the result has no value, as for a path that is no pack
/// path. A relative pack path is an error: the working directory is never consulted. Never throws.
export std::expected<std::optional<PackPath>, std::string> resolve_disk_pack_path(const fs::path& absolute) {
	auto parsed = parse_pack_path(absolute);
	if ((parsed && !parsed->has_value()) || (!parsed && parsed.error() == bare_pack_path_error)) {
		return parsed;
	}
	if (!absolute.is_absolute()) {
		return std::unexpected("not an absolute path");
	}
	std::error_code ec;
	if (fs::exists(absolute, ec)) {
		return std::nullopt;
	}
	return parsed;
}

namespace wmpack_detail {
	constexpr std::size_t header_bytes = 40;
	constexpr std::size_t record_bytes = 72;
	constexpr std::uint32_t max_entries = 4096;
	constexpr std::uint64_t max_raw_size = 268'435'456;
	constexpr std::size_t table_chunk = 64 * 1024;
	constexpr std::size_t input_chunk = 1024 * 1024;
	/// The first output buffer of a compressed entry; it doubles from there as far as the record's raw size.
	constexpr std::size_t first_output = 1024 * 1024;
	/// Entries that unpack to more than this are unpacked one at a time.
	constexpr std::uint64_t large_entry = 32ull * 1024 * 1024;

	constexpr std::uint8_t fault_logged = 1;
	constexpr std::uint8_t fault_absent = 2;
	constexpr std::uint8_t fault_reported = 4;

	std::atomic<std::uint64_t> inflate_count = 0;
	std::atomic<std::size_t> largest_allocation = 0;
	std::atomic<std::uint64_t> log_count = 0;
	std::atomic<bool> fail_allocation = false;
	std::atomic<bool> fail_read = false;
	std::mutex large_unpack_mutex;
	std::atomic<int> large_unpacks = 0;
	std::atomic<int> most_large_unpacks = 0;

	template <typename T>
	void store_max(std::atomic<T>& largest, const T value) {
		T seen = largest.load();
		while (seen < value && !largest.compare_exchange_weak(seen, value)) {
		}
	}

	/// Resizes the buffer an entry is unpacked into, to exactly this capacity. Throws std::bad_alloc.
	void grow(std::vector<std::uint8_t>& buffer, const std::size_t size) {
		if (fail_allocation.exchange(false)) {
			throw std::bad_alloc();
		}
		buffer.reserve(size);
		buffer.resize(size);
		store_max(largest_allocation, size);
	}

	/// Held while an entry is unpacked; large ones wait for each other.
	class LargeUnpack {
		std::unique_lock<std::mutex> lock;

	  public:
		explicit LargeUnpack(const std::uint64_t raw_size) {
			if (raw_size > large_entry) {
				lock = std::unique_lock(large_unpack_mutex);
				store_max(most_large_unpacks, ++large_unpacks);
			}
		}
		~LargeUnpack() {
			if (lock.owns_lock()) {
				--large_unpacks;
			}
		}
		LargeUnpack(const LargeUnpack&) = delete;
		LargeUnpack& operator=(const LargeUnpack&) = delete;
	};

	/// The path for a log line. A name with no UTF-8 form still gets one.
	std::string printable_path(const fs::path& path) {
		try {
			const std::u8string text = path.u8string();
			return std::string(text.begin(), text.end());
		} catch (const std::system_error&) {
			std::string text;
			for (const auto c : path.native()) {
				text += c >= 0x20 && c < 0x7F ? static_cast<char>(c) : '?';
			}
			return text;
		}
	}

	template <typename T>
	T load_le(const std::uint8_t* bytes) {
		T value = 0;
		for (std::size_t i = 0; i < sizeof(T); ++i) {
			value = static_cast<T>(value | (static_cast<T>(bytes[i]) << (8 * i)));
		}
		return value;
	}

	/// The bytes of one pack: a file that is held open only as long as this object lives, or a buffer.
	struct Source {
		std::ifstream stream;
		const std::vector<std::uint8_t>* memory = nullptr;

		/// False unless all `count` bytes could be read.
		bool read(const std::uint64_t offset, std::uint8_t* out, const std::size_t count) {
			if (count == 0) {
				return true;
			}
			if (fail_read.exchange(false)) {
				return false;
			}
			if (memory) {
				if (offset > memory->size() || count > memory->size() - offset) {
					return false;
				}
				std::memcpy(out, memory->data() + offset, count);
				return true;
			}
			stream.clear();
			stream.seekg(static_cast<std::streamoff>(offset));
			stream.read(reinterpret_cast<char*>(out), static_cast<std::streamsize>(count));
			return stream.good() && std::cmp_equal(stream.gcount(), count);
		}
	};

	std::unexpected<PackRefusal> refuse(std::string code, std::string message) {
		return std::unexpected(PackRefusal { .code = std::move(code), .message = std::move(message) });
	}

	/// Entry checks a to f: they set the status and never refuse the file themselves.
	void check_entry(PackEntry& entry) {
		const std::string_view type(entry.type.data(), entry.type.size());
		const std::string_view format(entry.format.data(), entry.format.size());
		const bool model = type == "MODL";
		const bool texture = type == "TEXR";
		const bool sidecar = type == "SIDE";
		const bool meta = type == "META";
		if (!model && !texture && !sidecar && !meta) {
			entry.status = PackEntryStatus::skipped;
			return;
		}

		const auto unusable = [&](const char* reason) {
			entry.status = PackEntryStatus::unusable;
			entry.reason = reason;
		};

		const bool known_format = model ? format == "MDX8" || format == "MDXR"
			: texture                   ? format == "BLP1" || format == "TGA " || format == "DDS "
										: format == "JSON";
		if (entry.version != 1) {
			unusable("unknown_version");
		} else if (!known_format) {
			unusable("unknown_format");
		} else if (entry.compression > 1) {
			unusable("unknown_compression");
		} else if (texture
				   && !((entry.key.ends_with(".blp") && format == "BLP1") || (entry.key.ends_with(".tga") && format == "TGA ")
						|| (entry.key.ends_with(".dds") && format == "DDS "))) {
			unusable("format_extension");
		} else if ((model && !entry.key.ends_with(".mdx")) || (sidecar && !entry.key.ends_with(".wmfx.json"))
				   || (meta && entry.key != "meta.json")) {
			unusable("name_form");
		}
	}

	struct InflateEnd {
		void operator()(z_stream* stream) const {
			inflateEnd(stream);
		}
	};

	/// One zlib stream of `stored` bytes at `offset`, which must unpack to exactly `raw_size` bytes (checks g to j). `raw` grows as the
	/// output arrives, so a record that promises more than its stream holds costs no memory. Throws std::bad_alloc.
	std::expected<void, std::string> inflate_entry(
		Source& source,
		std::uint64_t offset,
		const std::uint64_t stored,
		const std::size_t raw_size,
		std::vector<std::uint8_t>& raw
	) {
		z_stream stream {};
		++inflate_count;
		// The plain zlib wrapper only: no gzip and no raw deflate.
		if (const int result = inflateInit(&stream); result != Z_OK) {
			return std::unexpected(result == Z_MEM_ERROR ? "out_of_memory" : "bad_zlib");
		}
		const std::unique_ptr<z_stream, InflateEnd> end_on_exit(&stream);

		std::vector<std::uint8_t> input(static_cast<std::size_t>(std::min<std::uint64_t>(stored, input_chunk)));
		std::uint64_t unread = stored;

		grow(raw, std::min(raw_size, first_output));
		// Once `raw` holds raw_size bytes the output goes to one spare byte: a stream that writes it is longer than the record says.
		std::uint8_t spare = 0;
		bool full = raw.empty();
		stream.next_out = full ? &spare : raw.data();
		stream.avail_out = full ? 1 : static_cast<uInt>(raw.size());

		while (true) {
			if (stream.avail_in == 0 && unread > 0) {
				const auto count = static_cast<std::size_t>(std::min<std::uint64_t>(unread, input.size()));
				if (!source.read(offset, input.data(), count)) {
					return std::unexpected("read_error");
				}
				offset += count;
				unread -= count;
				stream.next_in = input.data();
				stream.avail_in = static_cast<uInt>(count);
			}
			if (stream.avail_out == 0) {
				if (raw.size() < raw_size) {
					const std::size_t done = raw.size();
					grow(raw, std::min(raw_size, done * 2));
					stream.next_out = raw.data() + done;
					stream.avail_out = static_cast<uInt>(raw.size() - done);
				} else {
					full = true;
					stream.next_out = &spare;
					stream.avail_out = 1;
				}
			}

			const uInt input_before = stream.avail_in;
			const uInt output_before = stream.avail_out;
			const int result = inflate(&stream, Z_NO_FLUSH);

			if (full && stream.avail_out == 0) {
				return std::unexpected("raw_size_mismatch");
			}
			if (result == Z_STREAM_END) {
				if (stream.avail_in > 0 || unread > 0) {
					return std::unexpected("bad_zlib");
				}
				if (!full && (raw.size() < raw_size || stream.avail_out > 0)) {
					return std::unexpected("raw_size_mismatch");
				}
				return {};
			}
			if (result == Z_MEM_ERROR) {
				return std::unexpected("out_of_memory");
			}
			// Z_NEED_DICT is positive but an error here.
			if (result != Z_OK && result != Z_BUF_ERROR) {
				return std::unexpected("bad_zlib");
			}
			// No progress with all input offered: the stream is cut short. This also keeps the loop from spinning.
			if (stream.avail_in == input_before && stream.avail_out == output_before) {
				return std::unexpected("bad_zlib");
			}
		}
	}
}

/// Test seam: how many times an entry has started to inflate, over all packs.
export std::uint64_t wmpack_inflate_count() {
	return wmpack_detail::inflate_count.load();
}

/// Test seam: the largest buffer an entry was unpacked into since the start or the last reset.
export std::size_t wmpack_largest_allocation() {
	return wmpack_detail::largest_allocation.load();
}

export void wmpack_reset_largest_allocation() {
	wmpack_detail::largest_allocation = 0;
}

/// Test seam: how many log lines about unusable entries and refused packs have been written.
export std::uint64_t wmpack_log_count() {
	return wmpack_detail::log_count.load();
}

/// Test seam: the most large entries (over 32 MiB) that were ever unpacked at the same time.
export int wmpack_most_concurrent_large_unpacks() {
	return wmpack_detail::most_large_unpacks.load();
}

/// Test seam: the next buffer an entry is unpacked into fails to allocate.
export void wmpack_fail_next_allocation() {
	wmpack_detail::fail_allocation = true;
}

/// Test seam: the next read of pack bytes fails.
export void wmpack_fail_next_read() {
	wmpack_detail::fail_read = true;
}

/// An opened pack: the checked entry table. The file is not held open; unpack opens it again and refuses a pack whose size or write time
/// differs from what open saw. The const members are safe to call from several threads.
export class WmPack {
  public:
	/// Reads the header, records and names (the tables are streamed, never the whole file) and runs checks 1 to 16.
	static std::expected<WmPack, PackRefusal> open(const fs::path& path) {
		using wmpack_detail::refuse;
		try {
			WmPack pack;
			std::error_code ec;
			pack.file = fs::absolute(path, ec);
			if (ec || !fs::is_regular_file(pack.file, ec)) {
				return refuse("read_error", "the file does not exist or is not a file");
			}
			// Taken before reading, so that unpack notices a change made while or after the tables were read.
			pack.written = fs::last_write_time(pack.file, ec);
			if (ec) {
				return refuse("read_error", "the write time of the file cannot be read");
			}
			pack.size = fs::file_size(pack.file, ec);
			if (ec) {
				return refuse("read_error", "the size of the file cannot be read");
			}

			wmpack_detail::Source source;
			source.stream.open(pack.file, std::ios::binary);
			if (!source.stream) {
				return refuse("read_error", "the file cannot be opened");
			}
			if (auto result = pack.read_tables(source); !result) {
				return std::unexpected(std::move(result.error()));
			}
			return pack;
		} catch (const std::bad_alloc&) {
			return refuse("out_of_memory", "not enough memory");
		} catch (...) {
			return refuse("read_error", "the file cannot be read");
		}
	}

	/// The same for a pack in memory (copied). It has no path and a zero write time.
	static std::expected<WmPack, PackRefusal> open_bytes(const std::span<const std::uint8_t> bytes) {
		using wmpack_detail::refuse;
		try {
			WmPack pack;
			pack.memory = std::make_shared<const std::vector<std::uint8_t>>(bytes.begin(), bytes.end());
			pack.size = bytes.size();

			wmpack_detail::Source source;
			source.memory = pack.memory.get();
			if (auto result = pack.read_tables(source); !result) {
				return std::unexpected(std::move(result.error()));
			}
			return pack;
		} catch (const std::bad_alloc&) {
			return refuse("out_of_memory", "not enough memory");
		} catch (...) {
			return refuse("read_error", "the data cannot be read");
		}
	}

	/// Every record in record order, skipped and unusable ones included. A later unpack failure does not change them.
	std::span<const PackEntry> entries() const {
		return records;
	}

	/// The entry with this name (by name_key) if it can be used: ok at open and not found broken by an earlier unpack.
	std::optional<std::size_t> find(const std::string_view name) const {
		const auto found = by_key.find(name_key(name));
		if (found == by_key.end() || records[found->second].status != PackEntryStatus::ok
			|| (faults[found->second].load() & wmpack_detail::fault_absent)) {
			return std::nullopt;
		}
		return found->second;
	}

	/// The entry with this name (by name_key) that was ok at open, also one an earlier unpack found broken (unpack then says again
	/// why): for a caller whose answer must not depend on what was unpacked before.
	std::optional<std::size_t> find_at_open(const std::string_view name) const {
		const auto found = by_key.find(name_key(name));
		if (found == by_key.end() || records[found->second].status != PackEntryStatus::ok) {
			return std::nullopt;
		}
		return found->second;
	}

	/// True the first time it is asked for this entry of this opened pack: for a caller that passes an entry over by a rule of its own
	/// and logs that once.
	bool first_report(const std::size_t index) const {
		return index < records.size()
			&& !(faults[index].fetch_or(wmpack_detail::fault_reported) & wmpack_detail::fault_reported);
	}

	/// The raw bytes of one entry, verified against its size and CRC32. The error is a reason code: of the unpack checks (g to k), of the
	/// entry checks at open, `skipped`, `no_entry`, `pack_changed`, `read_error` or `out_of_memory`. The content hash is not verified
	/// (optional for a reader that does not share content). A failure is logged once per entry; a broken entry then counts as absent
	/// (`pack_changed`, `read_error` and `out_of_memory` say nothing about the entry). Entries over 32 MiB are unpacked one at a time.
	std::expected<std::vector<std::uint8_t>, std::string> unpack(const std::size_t index) const {
		if (index >= records.size()) {
			return std::unexpected("no_entry");
		}
		const PackEntry& entry = records[index];
		if (entry.status == PackEntryStatus::skipped) {
			return std::unexpected("skipped");
		}
		if (entry.status == PackEntryStatus::unusable) {
			return std::unexpected(entry.reason);
		}

		std::expected<std::vector<std::uint8_t>, std::string> result;
		try {
			const wmpack_detail::LargeUnpack large(entry.raw_size);
			result = read_entry(entry);
		} catch (const std::bad_alloc&) {
			result = std::unexpected("out_of_memory");
		} catch (...) {
			result = std::unexpected("read_error");
		}
		if (!result) {
			// A changed or momentarily unreadable file, or a lack of memory, says nothing about the entry itself.
			const bool broken = result.error() != "pack_changed" && result.error() != "read_error" && result.error() != "out_of_memory";
			const auto bits = static_cast<std::uint8_t>(wmpack_detail::fault_logged | (broken ? wmpack_detail::fault_absent : 0));
			if (!(faults[index].fetch_or(bits) & wmpack_detail::fault_logged)) {
				log_unusable(entry, result.error());
			}
		}
		return result;
	}

	std::uint16_t minor() const {
		return minor_version;
	}

	/// Absolute; empty for a pack in memory.
	const fs::path& path() const {
		return file;
	}

	/// The pack's file name for messages and logs, UTF-8. Never throws for a name with no UTF-8 form.
	std::string file_name() const {
		return wmpack_detail::printable_path(file.filename());
	}

	/// As seen at open.
	std::uint64_t file_size() const {
		return size;
	}

	/// As seen at open.
	fs::file_time_type modified() const {
		return written;
	}

  private:
	WmPack() = default;

	std::vector<PackEntry> records;
	std::unordered_map<std::string, std::size_t> by_key;
	/// One per record: what unpack has found out since open.
	std::unique_ptr<std::atomic<std::uint8_t>[]> faults;
	fs::path file;
	std::shared_ptr<const std::vector<std::uint8_t>> memory;
	std::uint64_t size = 0;
	fs::file_time_type written {};
	std::uint16_t minor_version = 0;

	std::expected<void, PackRefusal> read_tables(wmpack_detail::Source& source) {
		using namespace wmpack_detail;

		if (size < header_bytes) {
			return refuse("short_file", "the file is shorter than the 40 byte header");
		}
		std::array<std::uint8_t, header_bytes> header {};
		if (!source.read(0, header.data(), header.size())) {
			return refuse("read_error", "the header cannot be read");
		}
		if (std::memcmp(header.data(), "WMPK", 4) != 0) {
			return refuse("bad_magic", "the file does not start with WMPK");
		}
		if (const auto major = load_le<std::uint16_t>(&header[4]); major != 1) {
			return refuse("bad_major", std::format("format version {} is not supported, only version 1", major));
		}
		minor_version = load_le<std::uint16_t>(&header[6]);

		// Encryption may change anything from offset 16 on and the meaning of the header size, so the flags come first.
		const auto flags = load_le<std::uint32_t>(&header[12]);
		if (flags & 0x0001) {
			return refuse("encrypted", "the pack is encrypted, which is not supported");
		}
		if (flags & 0xFFFE) {
			return refuse("unknown_flag", std::format("the pack uses a feature this version does not know (flags {:08x})", flags));
		}

		const auto header_size = load_le<std::uint32_t>(&header[8]);
		const auto count = load_le<std::uint32_t>(&header[16]);
		const auto record_size = load_le<std::uint32_t>(&header[20]);
		const auto strings_size = load_le<std::uint32_t>(&header[24]);
		const auto table_crc = load_le<std::uint32_t>(&header[28]);
		const auto total_size = load_le<std::uint64_t>(&header[32]);

		if (header_size < header_bytes) {
			return refuse("bad_header_size", std::format("the header size {} is below 40", header_size));
		}
		if (record_size < record_bytes) {
			return refuse("bad_record_size", std::format("the record size {} is below 72", record_size));
		}
		if (total_size != size) {
			return refuse("size_mismatch", std::format("the file has {} bytes but its header says {}", size, total_size));
		}
		if (count > max_entries) {
			return refuse("too_many_entries", std::format("the pack has {} entries, more than 4096", count));
		}
		// At most about 2^44: no wrap in 64 bits.
		const std::uint64_t strings_at = std::uint64_t { header_size } + std::uint64_t { count } * std::uint64_t { record_size };
		const std::uint64_t table_end = strings_at + strings_size;
		if (table_end > size) {
			return refuse("tables_out_of_file", "the entry tables reach beyond the end of the file");
		}

		{
			std::uint64_t at = header_size;
			std::vector<std::uint8_t> chunk(static_cast<std::size_t>(std::min<std::uint64_t>(table_end - at, table_chunk)));
			uLong crc = crc32_z(0, nullptr, 0);
			while (at < table_end) {
				const auto length = static_cast<std::size_t>(std::min<std::uint64_t>(table_end - at, chunk.size()));
				if (!source.read(at, chunk.data(), length)) {
					return refuse("read_error", "the entry tables cannot be read");
				}
				crc = crc32_z(crc, chunk.data(), length);
				at += length;
			}
			if (static_cast<std::uint32_t>(crc) != table_crc) {
				return refuse("table_crc", "the checksum of the entry tables is wrong");
			}
		}

		records.reserve(count);
		by_key.reserve(count);
		for (std::uint32_t i = 0; i < count; ++i) {
			std::array<std::uint8_t, record_bytes> record {};
			if (!source.read(std::uint64_t { header_size } + std::uint64_t { i } * record_size, record.data(), record.size())) {
				return refuse("read_error", std::format("record {} cannot be read", i));
			}

			PackEntry entry;
			std::memcpy(entry.type.data(), &record[0], 4);
			entry.version = load_le<std::uint32_t>(&record[4]);
			std::memcpy(entry.format.data(), &record[8], 4);
			entry.compression = load_le<std::uint16_t>(&record[12]);
			entry.flags = load_le<std::uint16_t>(&record[14]);
			const auto name_offset = load_le<std::uint32_t>(&record[16]);
			const auto name_length = load_le<std::uint32_t>(&record[20]);
			entry.data_offset = load_le<std::uint64_t>(&record[24]);
			entry.stored_size = load_le<std::uint64_t>(&record[32]);
			entry.raw_size = load_le<std::uint64_t>(&record[40]);
			entry.crc32 = load_le<std::uint32_t>(&record[48]);

			if (entry.raw_size > max_raw_size) {
				return refuse("raw_too_large", std::format("record {} unpacks to more than 256 MiB", i));
			}
			// Subtract, never add: both values can be anything.
			if (entry.data_offset < table_end || entry.data_offset > size || entry.stored_size > size - entry.data_offset) {
				return refuse("data_out_of_range", std::format("the data of record {} is not inside the file", i));
			}
			if (entry.data_offset % 16 != 0) {
				return refuse("misaligned_offset", std::format("the data of record {} does not start at a multiple of 16", i));
			}
			if (entry.compression == 0 && entry.stored_size != entry.raw_size) {
				return refuse("stored_raw_mismatch", std::format("record {} is uncompressed but its two sizes differ", i));
			}

			const auto bad_name = [i] { return refuse("bad_name", std::format("the name of record {} breaks the name rules", i)); };
			// The length is bounded before anything is allocated for it.
			if (std::uint64_t { name_offset } + name_length > strings_size || name_length == 0 || name_length > 259) {
				return bad_name();
			}
			entry.name.resize(name_length);
			if (!source.read(strings_at + name_offset, reinterpret_cast<std::uint8_t*>(entry.name.data()), name_length)) {
				return refuse("read_error", std::format("the name of record {} cannot be read", i));
			}
			if (!valid_name(entry.name)) {
				return bad_name();
			}
			entry.key = name_key(entry.name);
			if (!by_key.emplace(entry.key, records.size()).second) {
				return refuse("duplicate_name", std::format("the name {} appears twice", entry.name));
			}

			check_entry(entry);
			if ((entry.flags & 1) && entry.status != PackEntryStatus::ok) {
				return refuse("required_unusable", std::format("the required entry {} cannot be used by this version", entry.name));
			}
			records.push_back(std::move(entry));
		}

		faults = std::make_unique<std::atomic<std::uint8_t>[]>(records.size());
		for (const PackEntry& entry : records) {
			if (entry.status == PackEntryStatus::unusable) {
				log_unusable(entry, entry.reason);
			}
		}
		return {};
	}

	/// May throw (allocation, paths); unpack catches.
	std::expected<std::vector<std::uint8_t>, std::string> read_entry(const PackEntry& entry) const {
		wmpack_detail::Source source;
		if (memory) {
			source.memory = memory.get();
		} else {
			std::error_code ec;
			const auto size_now = fs::file_size(file, ec);
			if (ec || size_now != size) {
				return std::unexpected("pack_changed");
			}
			const auto written_now = fs::last_write_time(file, ec);
			if (ec || written_now != written) {
				return std::unexpected("pack_changed");
			}
			source.stream.open(file, std::ios::binary);
			if (!source.stream) {
				return std::unexpected("read_error");
			}
		}

		// Checks 10 and 11 bound both sizes: raw by 256 MiB, stored by the file.
		std::vector<std::uint8_t> raw;
		const auto raw_size = static_cast<std::size_t>(entry.raw_size);
		if (entry.compression == 0) {
			wmpack_detail::grow(raw, raw_size);
			if (!source.read(entry.data_offset, raw.data(), raw.size())) {
				return std::unexpected("read_error");
			}
		} else if (auto result = wmpack_detail::inflate_entry(source, entry.data_offset, entry.stored_size, raw_size, raw); !result) {
			return std::unexpected(std::move(result.error()));
		}

		const uLong crc = raw.empty() ? crc32_z(0, nullptr, 0) : crc32_z(0, raw.data(), raw.size());
		if (static_cast<std::uint32_t>(crc) != entry.crc32) {
			return std::unexpected("crc_mismatch");
		}
		return raw;
	}

	void log_unusable(const PackEntry& entry, const std::string_view reason) const noexcept {
		try {
			++wmpack_detail::log_count;
			std::println("Effect pack {}: entry {} is unusable ({})", wmpack_detail::printable_path(file), entry.name, reason);
		} catch (...) {
			// Logging must not turn a bad entry into a failure.
		}
	}
};

/// ResourceManager identity of one entry. It starts with a NUL, which no texture path holds, so it never meets the key of a map or game
/// texture. It names the pack file with its size and write time, the entry and its CRC32. It is not text.
export std::string pack_cache_key(const WmPack& pack, const PackEntry& entry) {
	// The path as its UTF-16 code units: u8string() throws for a lone surrogate.
	const fs::path::string_type& path = pack.path().native();
	std::string key("\0wmpack:", 8);
	key.append(reinterpret_cast<const char*>(path.data()), path.size() * sizeof(fs::path::value_type));
	key += std::format("|{}|{}|{}|{:08x}|", pack.file_size(), pack.modified().time_since_epoch().count(), entry.key, entry.crc32);
	return key;
}

namespace wmpack_detail {
	constexpr std::size_t shared_packs = 8;

	/// One open_pack_shared result, filled by the first caller; others for the same file wait for it.
	struct SharedOpen {
		std::once_flag once;
		std::expected<std::shared_ptr<const WmPack>, PackRefusal> result;
	};

	struct SharedPack {
		fs::path::string_type path;
		std::uintmax_t size = 0;
		fs::file_time_type written {};
		std::shared_ptr<SharedOpen> open;
	};

	void log_refused(const fs::path& file, const PackRefusal& refusal) noexcept {
		try {
			++log_count;
			std::println("Effect pack {} is refused: {} ({})", printable_path(file), refusal.message, refusal.code);
		} catch (...) {
			// Logging must not change the result.
		}
	}
}

/// WmPack::open for everyone who reads packs from disk, from any thread: one shared object for each file (absolute path, size and write
/// time), for the 8 used last. A refusal is kept the same way, so a refused pack and the unusable entries of an accepted one are logged
/// once while the file does not change. `read_error` and `out_of_memory` are not kept. Never throws.
export std::expected<std::shared_ptr<const WmPack>, PackRefusal> open_pack_shared(const fs::path& absolute) {
	using namespace wmpack_detail;
	try {
		if (!absolute.is_absolute()) {
			return refuse("read_error", "not an absolute path");
		}
		std::error_code ec;
		// One spelling of the separators for each file.
		const fs::path file = fs::absolute(absolute, ec);
		if (ec) {
			return refuse("read_error", "the path cannot be read");
		}
		const std::uintmax_t size = fs::file_size(file, ec);
		fs::file_time_type written {};
		if (!ec) {
			written = fs::last_write_time(file, ec);
		}
		if (ec) {
			const PackRefusal refusal { .code = "read_error", .message = "the file does not exist or is not a file" };
			log_refused(file, refusal);
			return std::unexpected(refusal);
		}

		static std::mutex mutex;
		static std::vector<SharedPack> recent; // the one used last comes first
		std::shared_ptr<SharedOpen> open;
		{
			const std::lock_guard lock(mutex);
			const auto found = std::find_if(recent.begin(), recent.end(), [&](const SharedPack& pack) {
				return pack.size == size && pack.written == written && pack.path == file.native();
			});
			if (found == recent.end()) {
				recent.insert(recent.begin(), SharedPack { file.native(), size, written, std::make_shared<SharedOpen>() });
				if (recent.size() > shared_packs) {
					recent.pop_back();
				}
			} else {
				std::rotate(recent.begin(), found, found + 1);
			}
			open = recent.front().open;
		}

		// Outside the lock: a slow file holds up only those who want this one.
		std::call_once(open->once, [&] {
			auto opened = WmPack::open(file);
			if (opened) {
				open->result = std::make_shared<const WmPack>(std::move(*opened));
			} else {
				log_refused(file, opened.error());
				open->result = std::unexpected(std::move(opened.error()));
			}
		});
		if (!open->result && (open->result.error().code == "read_error" || open->result.error().code == "out_of_memory")) {
			const std::lock_guard lock(mutex);
			std::erase_if(recent, [&](const SharedPack& pack) { return pack.open == open; });
		}
		return open->result;
	} catch (const std::bad_alloc&) {
		return refuse("out_of_memory", "not enough memory");
	} catch (...) {
		return refuse("read_error", "the file cannot be read");
	}
}
