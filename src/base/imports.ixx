export module Imports;

import std;
import types;
import BinaryReader;
import BinaryWriter;
import Hierarchy;

namespace fs = std::filesystem;

/// A path as UTF-8 bytes. path::string() throws on MSVC for characters outside the system code page, which would abort every save
/// of a map holding an imported file such as a Cyrillic or CJK name. ASCII names come out byte-identical.
std::string utf8_path_string(const fs::path& path) {
	const std::u8string text = path.u8string();
	return std::string(text.begin(), text.end());
}

/// A war3map.imp (u32 version 1, u32 count, then a flag byte and a NUL-ended path per entry) without the entries whose path `drop`
/// accepts; the kept entries are byte for byte. Empty when nothing is dropped. An error for a list that is not exactly of that form.
export std::expected<std::optional<std::vector<u8>>, std::string>
filter_import_list(BinaryReader& reader, const std::function<bool(const std::string& path)>& drop) {
	try {
		const u32 version = reader.read<u32>();
		if (version != 1) {
			return std::unexpected(std::format("Unknown import list version {}", version));
		}
		const u32 count = reader.read_count(2);
		std::vector<std::pair<u8, std::string>> kept;
		for (u32 i = 0; i < count; ++i) {
			const u8 flag = reader.read<u8>();
			std::string path = reader.read_c_string();
			if (!drop(path)) {
				kept.emplace_back(flag, std::move(path));
			}
		}
		if (reader.remaining() != 0) {
			return std::unexpected("The import list holds more than its entries");
		}
		if (kept.size() == count) {
			return std::nullopt;
		}

		BinaryWriter writer;
		writer.write<u32>(version);
		writer.write<u32>(static_cast<u32>(kept.size()));
		for (const auto& [flag, path] : kept) {
			writer.write<u8>(flag);
			writer.write_c_string(path);
		}
		return std::vector<u8>(writer.buffer.begin(), writer.buffer.end());
	} catch (const std::exception& e) {
		return std::unexpected(std::string(e.what()));
	}
}

// HiveWE does not use the war3map.imp file at all, but the old WE does
// That's why we write the file at save time
export class Imports {
  public:

	const std::unordered_set<std::string> blacklist = {
		"conversation.json",
		"war3mapUnits.doo",
		"war3map.doo",
		"war3map.imp",
		"war3map.j",
		"war3map.lua",
		"war3map.mmp",
		"war3map.shd",
		"war3map.w3a",
		"war3map.w3b",
		"war3map.w3c",
		"war3map.w3d",
		"war3map.w3e",
		"war3map.w3grp",
		"war3map.w3h",
		"war3map.w3i",
		"war3map.w3l",
		"war3map.w3q",
		"war3map.w3r",
		"war3map.w3t",
		"war3map.w3u",
		"war3map.wct",
		"war3map.wpm",
		"war3map.wtg",
		"war3map.wts",
		"war3map.w3s",
		"war3mapMap.blp",
		"war3mapExtra.txt",
		"war3mapMisc.txt",
		"war3mapPostProcessing.txt",
		"war3mapSkin.txt",
		"war3mapSkin.w3a",
		"war3mapSkin.w3b",
		"war3mapSkin.w3d",
		"war3mapSkin.w3h",
		"war3mapSkin.w3q",
		"war3mapSkin.w3t",
		"war3mapSkin.w3u",
		"war3mapPreview.tga",
	};

	/// Requires the filesystem_path for the map to make the saved paths lexically relative
	void save(fs::path filesystem_path) const {
		BinaryWriter writer;

		writer.write<u32>(1);

		int count = 0;
		for (const auto& i : fs::recursive_directory_iterator(filesystem_path)) {
			if (i.is_regular_file()) {
				std::string file_name = utf8_path_string(i.path().filename());
				if (blacklist.contains(file_name) || is_map_write_temp_file(i.path())) {
					continue;
				}
				count++;
			}
		}
		writer.write<u32>(count);

		for (const auto& i : fs::recursive_directory_iterator(filesystem_path)) {
			if (i.is_regular_file()) {
				std::string path = utf8_path_string(i.path().lexically_relative(filesystem_path));
				std::string file_name = utf8_path_string(i.path().filename());
				if (blacklist.contains(file_name) || is_map_write_temp_file(i.path())) {
					continue;
				}

				writer.write<u8>(13);
				writer.write_c_string(path);
			}
		}

		hierarchy.map_file_write("war3map.imp", writer.buffer);
	}
};