export module MdxModelPaths;

import std;

// The paths by which an MDX file names other files from its particle emitters (PREM), attachments (ATCH) and popcorn emitters (CORN),
// read and rewritten on the file's bytes (Asana 1220986694091496, Import to Map: child models). As with the texture names, a copied model
// must stay byte for byte the same apart from renamed paths.

export namespace mdx {
	/// The name fields of the three entry kinds. The four bytes after an attachment's 256 are not part of its name here (the model reader
	/// keeps them as a separate value, other sources count a 260 byte path), so they are never written.
	constexpr std::size_t emitter_name_size = 260;
	constexpr std::size_t attachment_name_size = 256;
	constexpr std::size_t popcorn_name_size = 260;

	struct RawModelReference {
		/// popcorn names a .pkfx effect, not a model. It can be read but not patched.
		enum class Kind { emitter, attachment, popcorn } kind;
		/// Where the name field starts in the file.
		std::size_t name_offset;
		/// The size of the name field.
		std::size_t name_size;
		std::uint32_t node_flags;
		/// The stored name up to its first NUL (the whole field when it has none), in whatever encoding the file uses. Untrusted.
		std::string name_bytes;
		/// Whether the name ends with a NUL inside its field.
		bool name_ok;
	};

	/// One reference per PREM, ATCH and CORN entry in file order, also for empty names. A file without these chunks has none. Refuses a
	/// file that is not MDX, whose chunks are damaged, or that has an entry of these chunks too small for its node or its name.
	std::expected<std::vector<RawModelReference>, std::string> scan_model_references(const std::span<const std::uint8_t> bytes) {
		/// An inclusive size, an 80 byte name, the object id, the parent id and the flags.
		constexpr std::size_t smallest_node = 96;
		constexpr std::size_t flags_in_node = 92;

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

		std::vector<RawModelReference> references;
		std::size_t position = 4;
		while (position < bytes.size()) {
			if (bytes.size() - position < 8) {
				return std::unexpected(std::format("the file ends inside the chunk header at byte {}", position));
			}
			std::optional<RawModelReference::Kind> kind;
			// The bytes between the node and the name, and the size of the name.
			std::size_t before_name = 0;
			std::size_t name_size = 0;
			if (has_tag(position, "PREM")) {
				kind = RawModelReference::Kind::emitter;
				before_name = 16; // emission rate, gravity, longitude, latitude
				name_size = emitter_name_size;
			} else if (has_tag(position, "ATCH")) {
				kind = RawModelReference::Kind::attachment;
				name_size = attachment_name_size;
			} else if (has_tag(position, "CORN")) {
				kind = RawModelReference::Kind::popcorn;
				before_name = 32; // life span, emission rate, speed, colour, alpha, replaceable id
				name_size = popcorn_name_size;
			}
			const std::size_t size = read_u32(position + 4);
			position += 8;
			// Compared with what is left, so no sum can wrap.
			if (size > bytes.size() - position) {
				return std::unexpected(std::format("the chunk at byte {} runs past the end of the file", position - 8));
			}
			const std::size_t chunk_end = position + size;
			if (!kind) {
				position = chunk_end;
				continue;
			}

			// Each entry starts with its size, which counts itself, followed by its node.
			while (position < chunk_end) {
				const std::size_t left = chunk_end - position;
				if (left < 4) {
					return std::unexpected(std::format("the chunk ends inside the entry size at byte {}", position));
				}
				const std::size_t entry_size = read_u32(position);
				if (entry_size > left) {
					return std::unexpected(std::format("the entry at byte {} runs past the end of its chunk", position));
				}
				if (entry_size < 4 + smallest_node) {
					return std::unexpected(std::format("the entry at byte {} is too small for a node", position));
				}
				const std::size_t node_size = read_u32(position + 4);
				if (node_size < smallest_node || node_size > entry_size - 4) {
					return std::unexpected(std::format("the node size {} of the entry at byte {} does not fit", node_size, position));
				}
				if (entry_size - 4 - node_size < before_name + name_size) {
					return std::unexpected(std::format("the entry at byte {} is too small for its path", position));
				}
				const std::size_t name_offset = position + 4 + node_size + before_name;
				const auto name = bytes.subspan(name_offset, name_size);
				const auto end = std::ranges::find(name, std::uint8_t { 0 });
				references.push_back(RawModelReference {
					.kind = *kind,
					.name_offset = name_offset,
					.name_size = name_size,
					.node_flags = read_u32(position + 4 + flags_in_node),
					.name_bytes = std::string(name.begin(), end),
					.name_ok = end != name.end(),
				});
				position += entry_size;
			}
		}
		return references;
	}

	/// Replaces the name of one emitter or attachment that scan_model_references found in these bytes. Writes only inside that name field,
	/// whose size follows from the kind. A popcorn path and a name without an end are refused.
	std::expected<void, std::string>
	patch_model_reference(const std::span<std::uint8_t> bytes, const RawModelReference& reference, const std::string_view new_name) {
		if (reference.kind == RawModelReference::Kind::popcorn) {
			return std::unexpected("a popcorn emitter path is not changed");
		}
		if (!reference.name_ok) {
			return std::unexpected("the stored model path has no end, so it is not changed");
		}
		const std::size_t name_size = reference.kind == RawModelReference::Kind::emitter ? emitter_name_size : attachment_name_size;
		if (reference.name_offset > bytes.size() || bytes.size() - reference.name_offset < name_size) {
			return std::unexpected("the model path is outside the file");
		}
		if (new_name.size() >= name_size) {
			return std::unexpected(std::format("the model path is longer than {} bytes", name_size - 1));
		}
		if (new_name.contains('\0')) {
			return std::unexpected("the model path holds a NUL byte");
		}
		const auto field = bytes.subspan(reference.name_offset, name_size);
		std::ranges::fill(field, std::uint8_t { 0 });
		std::ranges::copy(new_name, field.begin());
		return {};
	}
}
