#pragma once

// Builds .wmpack files in memory for tests. It includes nothing: include it after <doctest/doctest.h>, <zlib.h> and `import std`.

namespace wmpack_build {
	using Bytes = std::vector<std::uint8_t>;

	inline Bytes bytes_of(const std::string_view text) {
		return Bytes(text.begin(), text.end());
	}

	inline void write_bytes(const std::filesystem::path& path, const Bytes& bytes) {
		std::filesystem::create_directories(path.parent_path());
		std::ofstream out(path, std::ios::binary | std::ios::trunc);
		out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
		REQUIRE(out.good());
	}

	template <typename T>
	void put(Bytes& bytes, const std::size_t at, const T value) {
		REQUIRE(at + sizeof(T) <= bytes.size());
		for (std::size_t i = 0; i < sizeof(T); ++i) {
			bytes[at + i] = static_cast<std::uint8_t>(static_cast<std::uint64_t>(value) >> (8 * i));
		}
	}

	inline std::uint64_t get(const Bytes& bytes, const std::size_t at, const std::size_t width) {
		std::uint64_t value = 0;
		for (std::size_t i = 0; i < width; ++i) {
			value |= static_cast<std::uint64_t>(bytes[at + i]) << (8 * i);
		}
		return value;
	}

	inline std::uint32_t crc_of(const std::uint8_t* data, const std::size_t size) {
		return size == 0 ? 0 : static_cast<std::uint32_t>(crc32_z(0, data, size));
	}

	/// Writes the table CRC that matches the current header fields, if they describe a table inside the buffer.
	inline void fix_table_crc(Bytes& bytes) {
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

	inline Item stored_item(const std::string& name, const Bytes& raw) {
		return Item { .name = name, .stored = raw, .raw_size = raw.size(), .crc = crc_of(raw.data(), raw.size()) };
	}

	/// An entry whose stored bytes are `stream` and whose record promises `raw`.
	inline Item zlib_item(const Bytes& stream, const Bytes& raw) {
		Item item = stored_item("a.tga", raw);
		item.stored = stream;
		item.compression = 1;
		return item;
	}

	inline Item model_item(const std::string& name, const Bytes& raw) {
		Item item = stored_item(name, raw);
		item.type = "MODL";
		item.format = "MDX8";
		return item;
	}

	inline Item blp_item(const std::string& name, const Bytes& raw) {
		Item item = stored_item(name, raw);
		item.format = "BLP1";
		return item;
	}

	/// The canonical layout: header 40, records 72, names, then the blobs at multiples of 16.
	inline Bytes build(const std::vector<Item>& items) {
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

	/// window_bits 15: zlib wrapper, 31: gzip wrapper, -15: raw deflate.
	inline Bytes deflate_bytes(const Bytes& raw, const int window_bits = 15, const std::string_view dictionary = {}, const int level = 6) {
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
}
