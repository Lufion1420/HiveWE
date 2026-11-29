export module MdxTexturePaths;

import std;

// The texture names of an MDX file, read and rewritten on the file's bytes (Asana 1220970799990460, Import to Map). A copied model must
// stay byte for byte the same apart from renamed textures, and the MDX writer drops data the reader does not keep.

export namespace mdx {
	/// A TEXS entry: u32 replaceable id, the file name padded with NULs, u32 flags.
	constexpr std::size_t texture_entry_size = 268;
	constexpr std::size_t texture_name_size = 260;

	struct RawTexture {
		/// Where the entry starts in the file.
		std::size_t offset;
		std::uint32_t replaceable_id;
		/// The stored name up to its first NUL, in whatever encoding the file uses. Untrusted.
		std::string name_bytes;
	};

	/// The TEXS entries in file order. A file without a TEXS chunk has none. Refuses a file that is not MDX or whose chunks are damaged.
	std::expected<std::vector<RawTexture>, std::string> scan_textures(const std::span<const std::uint8_t> bytes) {
		const auto read_u32 = [&](const std::size_t at) {
			std::uint32_t value;
			std::memcpy(&value, bytes.data() + at, 4);
			return value;
		};
		const auto has_tag = [&](const std::size_t at, const char* tag) {
			return std::memcmp(bytes.data() + at, tag, 4) == 0;
		};

		if (bytes.size() < 4 || !has_tag(0, "MDLX")) {
			return std::unexpected("not an MDX file: the MDLX header is missing");
		}

		std::vector<RawTexture> textures;
		bool found = false;
		std::size_t position = 4;
		while (position < bytes.size()) {
			if (bytes.size() - position < 8) {
				return std::unexpected(std::format("the file ends inside the chunk header at byte {}", position));
			}
			const bool is_textures = has_tag(position, "TEXS");
			const std::size_t size = read_u32(position + 4);
			position += 8;
			// Compared with what is left, so no sum can wrap.
			if (size > bytes.size() - position) {
				return std::unexpected(std::format("the chunk at byte {} runs past the end of the file", position - 8));
			}
			if (is_textures) {
				if (found) {
					return std::unexpected("the file has two TEXS chunks");
				}
				found = true;
				if (size % texture_entry_size != 0) {
					return std::unexpected(std::format("the TEXS chunk size {} is not a multiple of {}", size, texture_entry_size));
				}
				for (std::size_t offset = position; offset < position + size; offset += texture_entry_size) {
					const auto name = bytes.subspan(offset + 4, texture_name_size);
					const auto end = std::ranges::find(name, std::uint8_t { 0 });
					if (end == name.end()) {
						return std::unexpected(std::format("texture {} has a name without an end", textures.size()));
					}
					textures.push_back(RawTexture {
						.offset = offset,
						.replaceable_id = read_u32(offset),
						.name_bytes = std::string(name.begin(), end),
					});
				}
			}
			position += size;
		}
		return textures;
	}

	/// Replaces the name of one entry that scan_textures found in these bytes. Writes only inside that entry's name field.
	std::expected<void, std::string>
	patch_texture_name(const std::span<std::uint8_t> bytes, const RawTexture& entry, const std::string_view new_name) {
		if (entry.offset > bytes.size() || bytes.size() - entry.offset < texture_entry_size) {
			return std::unexpected("the texture entry is outside the file");
		}
		if (new_name.size() >= texture_name_size) {
			return std::unexpected(std::format("the texture name is longer than {} bytes", texture_name_size - 1));
		}
		if (new_name.contains('\0')) {
			return std::unexpected("the texture name holds a NUL byte");
		}
		const auto field = bytes.subspan(entry.offset + 4, texture_name_size);
		std::ranges::fill(field, std::uint8_t { 0 });
		std::ranges::copy(new_name, field.begin());
		return {};
	}
}
