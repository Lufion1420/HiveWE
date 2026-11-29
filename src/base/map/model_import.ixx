module;

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

export module ModelImport;

import std;
import BinaryReader;
import Hierarchy;
import MapImportPaths;
import MDX;
import MdxTexturePaths;
import ModelTextureSource;
import Utilities;
import "ankerl/unordered_dense.h";

namespace fs = std::filesystem;

// Import to Map (Asana 1220970799990460). plan_import decides which files a model needs, where each goes in the map folder and what
// happens to it, without writing. execute_import writes a plan into the map folder, all of it or nothing. The model and everything it
// names are untrusted.

export namespace model_import {
	using Bytes = std::vector<std::uint8_t>;

	/// Where the model comes from. A map or game model is already there, so nothing is copied. A memory model has no folder of its own.
	enum class Origin {
		folder,
		map,
		game,
		memory
	};

	enum class RowKind {
		model,
		texture,
		nested_model
	};

	enum class RowState {
		/// Nothing is at the destination yet.
		will_copy,
		/// The map already has these bytes at `target`.
		same_in_map,
		/// The map has other bytes at `path`: `action` decides.
		other_file,
		/// The model's folder has exactly the game's file (for the model row: the model is exactly the game's), so the game's is used.
		same_as_game,
		/// The model's folder has other bytes than the game at `path` (for the model row: also than the game's .mdl there): copied to
		/// `target`, a name the game does not have.
		differs_from_game,
		/// Not in the model's folder, the game has it.
		game_file,
		/// Not in the model's folder, the map has it.
		in_map,
		missing,
		bad_path,
		not_supported,
		not_an_image,
		too_large,
		unreadable,
		/// A model that this model names. Not imported.
		nested_model
	};

	/// For a row in state other_file.
	enum class RowAction {
		rename,
		replace,
		skip
	};

	struct ImportFile {
		std::uint64_t size = 0;
		std::function<std::expected<Bytes, std::string>()> read;
		/// content_hash of the bytes the plan was made from. Set on ImportRow::source only.
		std::uint64_t hash = 0;
	};

	/// Tells two contents of one file apart, so only the bytes that were compared with the map and the game get copied.
	std::uint64_t content_hash(const std::span<const std::uint8_t> bytes) {
		return ankerl::unordered_dense::hash<std::string_view> {}(
			std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size())
		);
	}

	/// Where the files a model names come from.
	struct ImportFileSource {
		/// `path` passed the allowlist. Empty: there is no such file. An error: there is one, but it must not be read.
		std::function<std::expected<std::optional<ImportFile>, std::string>(const map_import::MapPath& path)> find;
	};

	/// What the map and the game already hold. A key is a lowercase, backslash separated path that passed the allowlist's path rules.
	struct MapLookup {
		/// Empty: the map folder has nothing there. A folder or an unreadable file is something, whose read fails.
		std::function<std::optional<ImportFile>(const std::string& key)> map_file;
		/// The game's own bytes under exactly this name in its SD or HD view.
		std::function<std::optional<Bytes>(const std::string& key, bool hd_view)> game_file;
	};

	struct ImportLimits {
		std::uint64_t model = 256ull << 20;
		std::uint64_t texture = 128ull << 20;
		/// Of everything that gets copied.
		std::uint64_t total = 1ull << 30;
	};

	struct ImportRequest {
		/// The model's file name, UTF-8.
		std::string model_name;
		Bytes model_bytes;
		Origin origin = Origin::folder;
		/// Map and game origin: the path the model already has there.
		std::string existing_path;
		/// Relative to the map folder. Empty is the map folder itself.
		std::string model_folder = "war3mapImported";
		ImportFileSource source;
		/// The user's choices for other_file rows, by ImportRow::key. A row without one is renamed.
		std::map<std::string, RowAction> actions;
		ImportLimits limits;
	};

	struct ImportRow {
		RowKind kind = RowKind::texture;
		RowState state = RowState::missing;
		/// As the model stores it (any bytes). For the model itself: its file name.
		std::string name;
		/// The destination the name stands for, backslash separated. Safe to write only when `copy` is set.
		std::string path;
		/// `path` in lowercase.
		std::string key;
		/// Where the model, or for the model row the object, finds this file after the import. Empty: the import does nothing for it.
		std::string target;
		/// The free name found for a rename, empty without one.
		std::string rename_path;
		/// Set exactly on other_file rows.
		std::optional<RowAction> action;
		/// `source` is to be written to `target`.
		bool copy = false;
		std::string note;
		/// The TEXS entries (mdx::scan_textures order) that name this file.
		std::vector<std::size_t> texture_entries;
		/// The bytes of this file. For the model row: with the renamed textures patched in.
		std::optional<ImportFile> source;
	};

	struct ImportPlan {
		/// The model first, then its textures, then nested models. Empty for a map or game model.
		std::vector<ImportRow> rows;
		/// The .mdx path a new object points at.
		std::string object_model_path;
		std::size_t files_to_copy = 0;
		std::uint64_t bytes_to_copy = 0;
	};

	/// The calls execute_import writes, renames and deletes files with, so a test can make one fail. Paths are absolute.
	struct ImportFileOps {
		/// Writes a file that does not exist yet.
		std::function<std::expected<void, std::string>(const fs::path& file, std::span<const std::uint8_t> bytes)> create_file;
		/// Renames a file. Fails when something is at `to`.
		std::function<std::expected<void, std::string>(const fs::path& from, const fs::path& to)> move_file;
		/// A file that is not there counts as deleted.
		std::function<std::expected<void, std::string>(const fs::path& file)> delete_file;
	};

	struct ImportResult {
		/// The destinations written, backslash separated and relative to the map folder.
		std::vector<std::string> written;
		/// The previous content of replaced files that could not be deleted afterwards, relative to the map folder.
		std::vector<std::string> leftovers;
	};

	struct ImportError {
		std::string message;
		/// New files that had reached their destination and were removed again.
		std::size_t removed_files = 0;
		/// Empty: the map folder is as it was before. Otherwise one line for each change that could not be undone.
		std::vector<std::string> not_undone;
	};
}

namespace {
	using map_import::FileRole;
	using map_import::MapPath;
	using model_import::Bytes;
	using model_import::ImportError;
	using model_import::ImportFile;
	using model_import::ImportFileOps;
	using model_import::ImportPlan;
	using model_import::ImportRequest;
	using model_import::ImportResult;
	using model_import::ImportRow;
	using model_import::MapLookup;
	using model_import::Origin;
	using model_import::RowAction;
	using model_import::RowKind;
	using model_import::RowState;

	Bytes bytes_of(const BinaryReader& reader) {
		return Bytes(reader.buffer.begin(), reader.buffer.end());
	}

	ImportFile disk_file(const fs::path& file, const std::uint64_t size) {
		return ImportFile {
			.size = size,
			.read = [file]() -> std::expected<Bytes, std::string> {
				const auto reader = read_file(file);
				if (!reader) {
					return std::unexpected(reader.error());
				}
				return bytes_of(*reader);
			},
		};
	}

	/// A junction, symbolic link or mount point: a name surrogate reparse point, which leads somewhere else. Other reparse points,
	/// such as OneDrive's cloud placeholders, are the file or folder itself. One whose kind cannot be read counts as a link.
	bool is_link(const fs::path& path) {
		const DWORD attributes = GetFileAttributesW(path.c_str());
		if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0) {
			return false;
		}
		const HANDLE handle = CreateFileW(
			path.c_str(),
			FILE_READ_ATTRIBUTES,
			FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
			nullptr,
			OPEN_EXISTING,
			FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT,
			nullptr
		);
		if (handle == INVALID_HANDLE_VALUE) {
			return true;
		}
		FILE_ATTRIBUTE_TAG_INFO info {};
		const BOOL read = GetFileInformationByHandleEx(handle, FileAttributeTagInfo, &info, sizeof(info));
		CloseHandle(handle);
		return !read || IsReparseTagNameSurrogate(info.ReparseTag);
	}

	bool holds(const ImportFile& file, const Bytes& bytes) {
		if (file.size != bytes.size()) {
			return false;
		}
		const auto read = file.read();
		return read && *read == bytes;
	}

	/// What the game shows for a texture name in one view: the name itself, else the same name as .dds, .blp or .tga.
	std::optional<Bytes> game_texture(const MapLookup& lookup, const std::string& key, const bool hd_view) {
		if (auto file = lookup.game_file(key, hd_view)) {
			return file;
		}
		const std::size_t name_start = key.rfind('\\') + 1; // 0 without a separator
		const std::size_t dot = key.rfind('.');
		const std::string stem = key.substr(0, dot != std::string::npos && dot > name_start ? dot : key.size());
		for (const char* extension : { ".dds", ".blp", ".tga" }) {
			const std::string other = stem + extension;
			if (other == key) {
				continue;
			}
			if (auto file = lookup.game_file(other, hd_view)) {
				return file;
			}
		}
		return std::nullopt;
	}

	/// What the game shows for a model path ending in .mdx in one view: that file, else the .mdl that the same object path reaches.
	std::optional<Bytes> game_model(const MapLookup& lookup, const std::string& key, const bool hd_view) {
		if (auto file = lookup.game_file(key, hd_view)) {
			return file;
		}
		return lookup.game_file(key.substr(0, key.size() - 4) + ".mdl", hd_view);
	}

	std::optional<Bytes> game_view(const MapLookup& lookup, const std::string& key, const FileRole role, const bool hd_view) {
		return role == FileRole::texture ? game_texture(lookup, key, hd_view) : game_model(lookup, key, hd_view);
	}

	bool game_has(const MapLookup& lookup, const std::string& key, const FileRole role) {
		return std::ranges::any_of(std::array { false, true }, [&](const bool hd_view) {
			return game_view(lookup, key, role, hd_view).has_value();
		});
	}

	enum class GameMatch {
		/// Neither the SD nor the HD view has the file.
		absent,
		/// Every view that has it has exactly these bytes.
		same,
		different
	};

	GameMatch compare_with_game(const MapLookup& lookup, const std::string& key, const FileRole role, const Bytes& bytes) {
		const auto sd = game_view(lookup, key, role, false);
		const auto hd = game_view(lookup, key, role, true);
		if (!sd && !hd) {
			return GameMatch::absent;
		}
		return (!sd || *sd == bytes) && (!hd || *hd == bytes) ? GameMatch::same : GameMatch::different;
	}

	struct NewName {
		MapPath path;
		/// The map has exactly these bytes under it, so nothing needs copying.
		bool already_there;
	};

	/// `<stem>_2<extension>`, `_3` and so on: the first that the plan does not use and that is free in the map and the game, or that the
	/// map already holds with these bytes (an earlier import of the same file).
	std::optional<NewName> find_new_name(
		const MapPath& original,
		const FileRole role,
		const Bytes& bytes,
		const std::set<std::string>& reserved,
		const MapLookup& lookup
	) {
		const std::size_t dot = original.display.rfind('.');
		for (int number = 2; number < 1000; number++) {
			const auto candidate = map_import::validate_map_path(
				original.display.substr(0, dot) + "_" + std::to_string(number) + original.display.substr(dot),
				role
			);
			// Too long now, and the next numbers are no shorter.
			if (!candidate) {
				return std::nullopt;
			}
			if (reserved.contains(candidate->key)) {
				continue;
			}
			if (const auto existing = lookup.map_file(candidate->key)) {
				if (holds(*existing, bytes)) {
					return NewName { .path = *candidate, .already_there = true };
				}
				continue;
			}
			if (!game_has(lookup, candidate->key, role)) {
				return NewName { .path = *candidate, .already_there = false };
			}
		}
		return std::nullopt;
	}

	/// A file whose destination the map already has: the map's file comes before the game's.
	void resolve_against_map(
		ImportRow& row,
		const ImportFile& existing,
		const MapPath& path,
		const FileRole role,
		const Bytes& bytes,
		const ImportRequest& request,
		const MapLookup& lookup,
		std::set<std::string>& reserved
	) {
		if (holds(existing, bytes)) {
			row.state = RowState::same_in_map;
			row.target = path.display;
			return;
		}
		row.state = RowState::other_file;
		const auto renamed = find_new_name(path, role, bytes, reserved, lookup);
		const auto chosen = request.actions.find(path.key);
		RowAction action = chosen != request.actions.end() ? chosen->second : RowAction::rename;
		if (renamed) {
			row.rename_path = renamed->path.display;
			reserved.insert(renamed->path.key);
		} else if (action == RowAction::rename) {
			action = RowAction::skip;
			row.note = "No new name fits the path limits.";
		}
		row.action = action;
		row.target = action == RowAction::rename ? row.rename_path : path.display;
		row.copy = action == RowAction::replace || (action == RowAction::rename && !renamed->already_there);
	}

	/// A file whose destination the game has with other bytes: under the same name it would replace the game's file for the whole map.
	/// Without a free new name the row gets no target.
	void resolve_against_game(
		ImportRow& row,
		const MapPath& path,
		const FileRole role,
		const Bytes& bytes,
		const MapLookup& lookup,
		std::set<std::string>& reserved
	) {
		const auto renamed = find_new_name(path, role, bytes, reserved, lookup);
		if (!renamed) {
			row.state = RowState::differs_from_game;
			return;
		}
		row.state = renamed->already_there ? RowState::same_in_map : RowState::differs_from_game;
		row.rename_path = renamed->path.display;
		row.target = renamed->path.display;
		row.copy = !renamed->already_there;
		reserved.insert(renamed->path.key);
	}

	void plan_texture(ImportRow& row, const ImportRequest& request, const MapLookup& lookup, std::set<std::string>& reserved) {
		const auto path = map_import::validate_map_path(row.path, FileRole::texture);
		if (!path) {
			if (path.error().kind == map_import::PathRefusal::Kind::bad_path) {
				row.state = RowState::bad_path;
				row.note = path.error().reason;
			} else if (game_has(lookup, row.key, FileRole::texture)) {
				// Stock HD materials name .tif files that the game holds as .dds.
				row.state = RowState::game_file;
				row.target = row.path;
			} else {
				row.state = RowState::not_supported;
				row.note = path.error().reason;
			}
			return;
		}

		std::expected<std::optional<ImportFile>, std::string> found = std::optional<ImportFile>();
		if (request.source.find) {
			found = request.source.find(*path);
		}
		if (!found) {
			row.state = RowState::bad_path;
			row.note = found.error();
			return;
		}
		if (!found->has_value()) {
			if (lookup.map_file(path->key)) {
				row.state = RowState::in_map;
				row.target = path->display;
			} else if (game_has(lookup, path->key, FileRole::texture)) {
				row.state = RowState::game_file;
				row.target = path->display;
			} else {
				row.state = RowState::missing;
				row.note = "Not found beside the model, in the map or in the game.";
			}
			return;
		}

		const ImportFile& file = **found;
		const auto too_large = [&](const std::uint64_t size) {
			if (size <= request.limits.texture) {
				return false;
			}
			row.state = RowState::too_large;
			row.note = std::format("Larger than {} bytes.", request.limits.texture);
			return true;
		};
		if (too_large(file.size)) {
			return;
		}
		const auto bytes = file.read();
		if (!bytes) {
			row.state = RowState::unreadable;
			row.note = bytes.error();
			return;
		}
		// The file may have grown since its size was taken.
		if (too_large(bytes->size())) {
			return;
		}
		const ImportFile compared { .size = bytes->size(), .read = file.read, .hash = model_import::content_hash(*bytes) };

		// The map's file comes before the game's.
		const auto existing = lookup.map_file(path->key);
		const GameMatch game = existing ? GameMatch::absent : compare_with_game(lookup, path->key, FileRole::texture, *bytes);
		// Before the image check: some stock textures are DDS data under a .blp name, and a copy of one needs no copying.
		if (game == GameMatch::same) {
			row.state = RowState::same_as_game;
			row.target = path->display;
			row.source = compared;
			return;
		}

		const std::string_view start(reinterpret_cast<const char*>(bytes->data()), std::min<std::size_t>(bytes->size(), 4));
		const bool image = !bytes->empty() && (!path->key.ends_with(".blp") || start == "BLP1" || start == "BLP2")
			&& (!path->key.ends_with(".dds") || start == "DDS ");
		if (!image) {
			row.state = RowState::not_an_image;
			row.note = "The file is empty or its content does not match its extension.";
			return;
		}
		row.source = compared;

		if (existing) {
			resolve_against_map(row, *existing, *path, FileRole::texture, *bytes, request, lookup, reserved);
		} else if (game == GameMatch::absent) {
			row.state = RowState::will_copy;
			row.target = path->display;
			row.copy = true;
		} else {
			resolve_against_game(row, *path, FileRole::texture, *bytes, lookup, reserved);
			if (row.target.empty()) {
				row.note = "No new name fits the path limits, so the model gets the game's texture.";
			}
		}
	}

	/// A model file name the allowlist accepts: HiveWE picks this name, so it changes what it must. `name` ends in .mdx.
	std::string importable_model_name(const std::string_view name) {
		const std::string extension(name.substr(name.size() - 4));
		std::string stem;
		for (std::size_t i = 0; i < name.size() - 4; i++) {
			const auto byte = static_cast<unsigned char>(name[i]);
			// One mark for a whole UTF-8 character: its following bytes add none.
			if ((byte & 0xC0) == 0x80 && i > 0 && static_cast<unsigned char>(name[i - 1]) >= 0x80) {
				continue;
			}
			stem += map_import::is_allowed_character(name[i]) ? name[i] : '_';
		}
		stem.erase(0, std::min(stem.find_first_not_of(' '), stem.size()));
		if (stem.empty()) {
			stem = "model";
		}
		stem.resize(std::min(stem.size(), map_import::max_component_length - extension.size()));
		if (!map_import::validate_map_path(stem + extension, FileRole::model)) {
			// A device name or a name reserved for the map.
			stem.insert(0, "_");
			stem.resize(std::min(stem.size(), map_import::max_component_length - extension.size()));
		}
		return stem + extension;
	}

	/// A texture name as a destination: backslashes, without one leading ".\" (the preview accepts it too).
	std::string destination_of(std::string name) {
		std::ranges::replace(name, '/', '\\');
		if (name.starts_with(".\\")) {
			name.erase(0, 2);
		}
		return name;
	}

	std::expected<ImportPlan, std::string> build_plan(const ImportRequest& request, const MapLookup& lookup) {
		ImportPlan plan;
		if (request.origin == Origin::map || request.origin == Origin::game) {
			if (request.existing_path.empty()) {
				return std::unexpected("the model has no path in the map or the game");
			}
			plan.object_model_path = request.existing_path;
			std::ranges::replace(plan.object_model_path, '/', '\\');
			return plan;
		}

		if (!to_lowercase_copy(request.model_name).ends_with(".mdx")) {
			return std::unexpected("only .mdx models are imported");
		}
		if (request.model_bytes.size() > request.limits.model) {
			return std::unexpected(std::format("the model is larger than {} bytes", request.limits.model));
		}
		// Texture names come from the bytes themselves: they are what gets patched, and the model reader can see others in a damaged file.
		const auto entries = mdx::scan_textures(request.model_bytes);
		if (!entries) {
			return std::unexpected("the model cannot be read: " + entries.error());
		}
		std::vector<std::string> nested;
		try {
			BinaryReader reader(decltype(BinaryReader::buffer)(request.model_bytes.begin(), request.model_bytes.end()));
			const mdx::MDX model(reader);
			for (const auto& emitter : model.emitters1) {
				nested.push_back(emitter.path);
			}
			for (const auto& attachment : model.attachments) {
				nested.push_back(attachment.path);
			}
		} catch (const std::exception& e) {
			return std::unexpected(std::format("the model cannot be read: {}", e.what()));
		}

		const std::string file_name = importable_model_name(request.model_name);
		const auto model_path = map_import::validate_map_path(
			request.model_folder.empty() ? file_name : request.model_folder + "\\" + file_name,
			FileRole::model
		);
		if (!model_path) {
			return std::unexpected("the model cannot go into this folder: " + model_path.error().reason);
		}

		// Every name the plan uses: a renamed file must not take one, or it would answer another reference.
		std::set<std::string> reserved = { model_path->key };
		std::vector<ImportRow> textures;
		std::map<std::string, std::size_t> row_of_key;
		for (std::size_t i = 0; i < entries->size(); i++) {
			const mdx::RawTexture& entry = (*entries)[i];
			if (entry.replaceable_id != 0 || entry.name_bytes.empty()) {
				continue;
			}
			const std::string path = destination_of(entry.name_bytes);
			const std::string key = to_lowercase_copy(path);
			const auto [found, added] = row_of_key.try_emplace(key, textures.size());
			if (added) {
				textures.push_back(ImportRow { .name = entry.name_bytes, .path = path, .key = key });
				reserved.insert(key);
			}
			textures[found->second].texture_entries.push_back(i);
		}

		const auto model_bytes = std::make_shared<Bytes>(request.model_bytes);
		for (ImportRow& row : textures) {
			plan_texture(row, request, lookup, reserved);
			if (row.target.empty()) {
				continue;
			}
			for (const std::size_t index : row.texture_entries) {
				// The preview drops a leading ".\", the game is not known to: a file from the model's folder is named by its destination.
				const std::string& stored = (*entries)[index].name_bytes;
				const bool dotted = row.source && (stored.starts_with(".\\") || stored.starts_with("./"));
				if (row.target == row.path && !dotted) {
					continue;
				}
				if (const auto patched = mdx::patch_texture_name(*model_bytes, (*entries)[index], row.target); !patched) {
					return std::unexpected(patched.error());
				}
			}
		}

		ImportRow model {
			.kind = RowKind::model,
			.name = request.model_name,
			.path = model_path->display,
			.key = model_path->key,
		};
		model.source = ImportFile {
			.size = model_bytes->size(),
			.read = [model_bytes]() -> std::expected<Bytes, std::string> {
				return *model_bytes;
			},
			.hash = model_import::content_hash(*model_bytes),
		};
		if (const auto existing = lookup.map_file(model_path->key)) {
			resolve_against_map(model, *existing, *model_path, FileRole::model, *model_bytes, request, lookup, reserved);
		} else if (const GameMatch game = compare_with_game(lookup, model_path->key, FileRole::model, *model_bytes);
				   game == GameMatch::different) {
			resolve_against_game(model, *model_path, FileRole::model, *model_bytes, lookup, reserved);
			if (model.target.empty()) {
				return std::unexpected("the game has another model at " + model_path->display + " and no new name fits the path limits");
			}
		} else {
			model.state = game == GameMatch::same ? RowState::same_as_game : RowState::will_copy;
			model.target = model_path->display;
			model.copy = game == GameMatch::absent;
		}

		plan.object_model_path = model.target;
		plan.rows.push_back(std::move(model));
		std::ranges::move(textures, std::back_inserter(plan.rows));
		std::set<std::string> listed;
		for (const std::string& name : nested) {
			if (!name.empty() && listed.insert(to_lowercase_copy(name)).second) {
				plan.rows.push_back(ImportRow {
					.kind = RowKind::nested_model,
					.state = RowState::nested_model,
					.name = name,
					.path = name,
					.key = to_lowercase_copy(name),
					.note = "Models named by a model are not imported.",
				});
			}
		}

		for (const ImportRow& row : plan.rows) {
			if (row.copy) {
				plan.files_to_copy++;
				plan.bytes_to_copy += row.source->size;
			}
		}
		if (plan.bytes_to_copy > request.limits.total) {
			return std::unexpected(std::format("the files to copy are larger than {} bytes together", request.limits.total));
		}
		return plan;
	}

	/// Where the previous content of a replaced file waits until the import has succeeded. It ends in the map temp suffix, so no
	/// folder listing counts it.
	constexpr std::string_view previous_file_suffix = ".import-old.hivewe-tmp";

	std::string windows_error(const DWORD error) {
		return std::format("Windows error {}", error);
	}

	/// The attributes of a path, empty when nothing is there. Anything else that keeps them from being read is an error.
	std::expected<std::optional<DWORD>, std::string> attributes_of(const fs::path& path) {
		const DWORD attributes = GetFileAttributesW(path.c_str());
		if (attributes != INVALID_FILE_ATTRIBUTES) {
			return std::optional(attributes);
		}
		const DWORD error = GetLastError();
		if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) {
			return std::optional<DWORD>();
		}
		return std::unexpected(windows_error(error));
	}

	/// Why nothing may be written at `path`, which is relative to `root`: every part below the map folder has to be a real folder or
	/// not there yet, and the destination itself no folder and no link. Empty: it may.
	std::optional<std::string> destination_refusal(const fs::path& root, const std::string& path) {
		fs::path current = root;
		for (std::size_t start = 0; start <= path.size();) {
			const std::size_t end = std::min(path.find('\\', start), path.size());
			const std::string below = path.substr(0, end);
			current /= path.substr(start, end - start);
			start = end + 1;
			const auto attributes = attributes_of(current);
			if (!attributes) {
				return std::format("{} cannot be checked ({})", below, attributes.error());
			}
			if (!*attributes) {
				return std::nullopt;
			}
			if (is_link(current)) {
				return std::format("{} in the map folder is a link", below);
			}
			const bool folder = (**attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
			if (end == path.size() && folder) {
				return std::format("{} in the map folder is a folder", below);
			}
			if (end != path.size() && !folder) {
				return std::format("{} in the map folder is a file where a folder is needed", below);
			}
		}
		return std::nullopt;
	}

	/// One execute_import run: everything it has changed, so it can be undone.
	class ImportTransaction {
		struct File {
			const ImportRow* row;
			/// Relative to the map folder.
			std::string path;
			fs::path target;
			fs::path temporary;
			fs::path previous;
			bool replace;
			bool staged = false;
			bool moved_aside = false;
			bool committed = false;
		};

		const ImportFileOps& ops;
		fs::path root;
		std::vector<File> files;
		std::vector<fs::path> created_folders;

		/// Checks every destination before the first write. The plan is not trusted to have kept to the allowlist.
		std::expected<void, std::string> check(const ImportPlan& plan) {
			std::set<std::string> keys;
			for (const ImportRow& row : plan.rows) {
				if (!row.copy) {
					continue;
				}
				if (row.kind == RowKind::nested_model || !row.source || !row.source->read) {
					return std::unexpected("the plan copies something that is not a file: " + row.target);
				}
				const FileRole role = row.kind == RowKind::model ? FileRole::model : FileRole::texture;
				const auto path = map_import::validate_map_path(row.target, role);
				if (!path) {
					return std::unexpected(std::format("{} may not be written: {}", row.target, path.error().reason));
				}
				if (!keys.insert(path->key).second) {
					return std::unexpected("two files of the plan go to " + path->display);
				}
				File file {
					.row = &row,
					.path = path->display,
					.target = root / path->display,
					.temporary = root / (path->display + std::string(map_write_temp_suffix)),
					.previous = root / (path->display + std::string(previous_file_suffix)),
					.replace = row.action == RowAction::replace,
				};
				// StormLib and older tools stop at MAX_PATH, and the temporary names are the longest this run uses.
				if ((file.replace ? file.previous : file.temporary).native().size() >= MAX_PATH) {
					return std::unexpected("the path of " + file.path + " in the map folder is too long");
				}
				if (const auto refusal = destination_refusal(root, file.path)) {
					return std::unexpected(*refusal);
				}
				if (file.replace) {
					const auto old = attributes_of(file.target);
					if (!old) {
						return std::unexpected(std::format("{} cannot be checked ({})", file.path, old.error()));
					}
					if (*old) {
						if ((**old & FILE_ATTRIBUTE_READONLY) != 0) {
							return std::unexpected(file.path + " in the map folder is read-only, so it cannot be replaced");
						}
						const auto leftover = attributes_of(file.previous);
						if (!leftover || *leftover) {
							return std::unexpected(std::format(
								"{}{} is in the way. It can hold the file an earlier import replaced: move or delete it first",
								file.path,
								previous_file_suffix
							));
						}
					}
				}
				files.push_back(std::move(file));
			}
			return {};
		}

		/// Writes one file beside its destination.
		std::expected<void, std::string> stage(File& file) {
			const auto bytes = file.row->source->read();
			if (!bytes) {
				return std::unexpected(std::format("{} cannot be read: {}", file.path, bytes.error()));
			}
			if (bytes->size() != file.row->source->size || model_import::content_hash(*bytes) != file.row->source->hash) {
				return std::unexpected("the source of " + file.path + " changed since the import was planned");
			}
			if (const auto refusal = destination_refusal(root, file.path)) {
				return std::unexpected(*refusal);
			}
			fs::path folder = root;
			for (const fs::path& part : fs::path(file.path).parent_path()) {
				folder /= part;
				if (CreateDirectoryW(folder.c_str(), nullptr)) {
					created_folders.push_back(folder);
				} else if (const DWORD error = GetLastError(); error != ERROR_ALREADY_EXISTS) {
					return std::unexpected(std::format("a folder for {} cannot be made ({})", file.path, windows_error(error)));
				}
			}
			// Again: what is there now is what gets written into.
			if (const auto refusal = destination_refusal(root, file.path)) {
				return std::unexpected(*refusal);
			}
			// A crashed save or import can have left one.
			if (const auto removed = ops.delete_file(file.temporary); !removed) {
				return std::unexpected(std::format("an old temporary file of {} cannot be removed: {}", file.path, removed.error()));
			}
			// From here on whatever is under the temporary name is this run's.
			file.staged = true;
			if (const auto written = ops.create_file(file.temporary, *bytes); !written) {
				return std::unexpected(std::format("{} cannot be written: {}", file.path, written.error()));
			}
			std::error_code ec;
			if (const auto size = fs::file_size(file.temporary, ec); ec || size != bytes->size()) {
				return std::unexpected("the written copy of " + file.path + " has the wrong size");
			}
			return {};
		}

		/// Moves one staged file to its destination.
		std::expected<void, std::string> commit(File& file) {
			if (const auto refusal = destination_refusal(root, file.path)) {
				return std::unexpected(*refusal);
			}
			if (file.replace) {
				const auto old = attributes_of(file.target);
				if (!old) {
					return std::unexpected(std::format("{} cannot be checked ({})", file.path, old.error()));
				}
				if (*old) {
					if (const auto moved = ops.move_file(file.target, file.previous); !moved) {
						return std::unexpected(std::format("{} cannot be replaced: {}", file.path, moved.error()));
					}
					file.moved_aside = true;
				}
			}
			// Never over an existing file: one that appeared since the plan stays.
			if (const auto moved = ops.move_file(file.temporary, file.target); !moved) {
				return std::unexpected(std::format("{} cannot be put into the map folder: {}", file.path, moved.error()));
			}
			file.committed = true;
			file.staged = false;
			return {};
		}

	  public:
		explicit ImportTransaction(const ImportFileOps& ops) : ops(ops) {}

		/// Everything that can fail. After an error, or an exception, roll_back undoes what was done.
		std::expected<void, std::string> run(const ImportPlan& plan, const fs::path& map_root) {
			root = map_root;
			if (auto checked = check(plan); !checked) {
				return checked;
			}
			for (File& file : files) {
				if (auto staged = stage(file); !staged) {
					return staged;
				}
			}
			for (File& file : files) {
				if (auto committed = commit(file); !committed) {
					return committed;
				}
			}
			return {};
		}

		ImportError roll_back(std::string message) {
			ImportError error { .message = std::move(message) };
			for (File& file : std::views::reverse(files)) {
				if (file.committed) {
					if (const auto removed = ops.delete_file(file.target); removed) {
						error.removed_files++;
					} else {
						error.not_undone.push_back(std::format("{} could not be removed: {}", file.path, removed.error()));
					}
				}
				if (file.moved_aside) {
					if (const auto restored = ops.move_file(file.previous, file.target); !restored) {
						error.not_undone.push_back(std::format(
							"{} could not be put back, its previous content is in {}{}: {}",
							file.path,
							file.path,
							previous_file_suffix,
							restored.error()
						));
					}
				}
				if (file.staged) {
					if (const auto removed = ops.delete_file(file.temporary); !removed) {
						error.not_undone.push_back(
							std::format("{}{} could not be removed: {}", file.path, map_write_temp_suffix, removed.error())
						);
					}
				}
			}
			for (const fs::path& folder : std::views::reverse(created_folders)) {
				// A folder that is not empty stays: either its file is listed above or someone else put something there.
				if (!RemoveDirectoryW(folder.c_str())) {
					const DWORD reason = GetLastError();
					if (reason != ERROR_DIR_NOT_EMPTY && reason != ERROR_FILE_NOT_FOUND && reason != ERROR_PATH_NOT_FOUND) {
						const std::u8string name = folder.lexically_relative(root).u8string();
						error.not_undone.push_back(std::format(
							"the new folder {} could not be removed: {}", std::string(name.begin(), name.end()), windows_error(reason)
						));
					}
				}
			}
			return error;
		}

		/// After a run without an error: drops the replaced files. Nothing here undoes the import.
		ImportResult finish() {
			ImportResult result;
			for (const File& file : files) {
				result.written.push_back(file.path);
				if (file.moved_aside && !ops.delete_file(file.previous)) {
					result.leftovers.push_back(file.path + std::string(previous_file_suffix));
				}
			}
			return result;
		}
	};
}

export namespace model_import {
	/// The files of a model opened from disk: those in its folder. Links below the folder are refused. The folder itself may be one.
	ImportFileSource folder_file_source(const fs::path& folder) {
		return ImportFileSource {
			.find = [folder](const map_import::MapPath& path) -> std::expected<std::optional<ImportFile>, std::string> {
				if (folder.empty()) {
					return std::optional<ImportFile>();
				}
				fs::path current = folder;
				for (const fs::path& part : fs::path(path.display)) {
					current /= part;
					if (is_link(current)) {
						return std::unexpected("It is a link, or inside one, in the model's folder.");
					}
				}
				// The preview's rule for staying inside the folder.
				const auto found = ModelTextureSource::beside(folder / "model.mdx").find(path.display);
				if (!found) {
					return std::optional<ImportFile>();
				}
				std::error_code ec;
				const auto size = fs::file_size(found->file, ec);
				if (ec) {
					return std::optional<ImportFile>();
				}
				return std::optional(disk_file(found->file, size));
			},
		};
	}

	/// The production lookup: the files below `map_root` and the game's data. `game` must outlive it.
	MapLookup hierarchy_lookup(const fs::path& map_root, const Hierarchy& game) {
		return MapLookup {
			.map_file = [map_root](const std::string& key) -> std::optional<ImportFile> {
				const fs::path file = map_root / key;
				std::error_code ec;
				const fs::file_type type = fs::status(file, ec).type();
				if (type == fs::file_type::not_found) {
					return std::nullopt;
				}
				if (type == fs::file_type::regular) {
					if (const auto size = fs::file_size(file, ec); !ec) {
						return disk_file(file, size);
					}
				}
				return ImportFile {
					.read = []() -> std::expected<Bytes, std::string> {
						return std::unexpected("it is not a readable file");
					},
				};
			},
			.game_file = [&game](const std::string& key, const bool hd_view) -> std::optional<Bytes> {
				const auto file = game.open_game_file(key, hd_view);
				if (!file) {
					return std::nullopt;
				}
				return bytes_of(*file);
			},
		};
	}

	/// Reads the model and every file it names and decides what an import would do. Writes nothing. An error means nothing can be
	/// imported at all: a damaged model, a model or total over the limit, or a folder that may not be written.
	std::expected<ImportPlan, std::string> plan_import(const ImportRequest& request, const MapLookup& lookup) {
		try {
			return build_plan(request, lookup);
		} catch (const std::exception& e) {
			return std::unexpected(std::format("the import could not be planned: {}", e.what()));
		}
	}

	/// Whether two plans of one import would do the same with the same files, so an import may go ahead on what the user was shown.
	bool same_plan(const std::expected<ImportPlan, std::string>& a, const std::expected<ImportPlan, std::string>& b) {
		if (!a || !b) {
			return !a && !b && a.error() == b.error();
		}
		const auto same_row = [](const ImportRow& x, const ImportRow& y) {
			return x.kind == y.kind && x.state == y.state && x.name == y.name && x.path == y.path && x.key == y.key && x.target == y.target
				&& x.rename_path == y.rename_path && x.action == y.action && x.copy == y.copy && x.source.has_value() == y.source.has_value()
				&& (!x.source || (x.source->size == y.source->size && x.source->hash == y.source->hash));
		};
		return a->object_model_path == b->object_model_path && a->files_to_copy == b->files_to_copy && a->bytes_to_copy == b->bytes_to_copy
			&& std::ranges::equal(a->rows, b->rows, same_row);
	}

	/// The real calls.
	ImportFileOps windows_file_ops() {
		return ImportFileOps {
			.create_file = [](const fs::path& file, const std::span<const std::uint8_t> bytes) -> std::expected<void, std::string> {
				// OPEN_REPARSE_POINT: a link under this name fails the call instead of leading the write elsewhere.
				const HANDLE handle = CreateFileW(
					file.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr
				);
				if (handle == INVALID_HANDLE_VALUE) {
					return std::unexpected(windows_error(GetLastError()));
				}
				DWORD error = ERROR_SUCCESS;
				for (std::size_t done = 0; done < bytes.size();) {
					const DWORD chunk = static_cast<DWORD>(std::min<std::size_t>(bytes.size() - done, 16 << 20));
					DWORD written = 0;
					if (!WriteFile(handle, bytes.data() + done, chunk, &written, nullptr) || written == 0) {
						error = GetLastError();
						break;
					}
					done += written;
				}
				if (!CloseHandle(handle) && error == ERROR_SUCCESS) {
					error = GetLastError();
				}
				if (error != ERROR_SUCCESS) {
					return std::unexpected(windows_error(error));
				}
				return {};
			},
			.move_file = [](const fs::path& from, const fs::path& to) -> std::expected<void, std::string> {
				DWORD error = ERROR_SUCCESS;
				// A virus scanner or indexer can hold a file for a moment, so retry briefly.
				for (int attempt = 0; attempt < 5; attempt++) {
					// No MOVEFILE_REPLACE_EXISTING, so a file at `to` is never overwritten (fs::rename would).
					if (MoveFileExW(from.c_str(), to.c_str(), 0)) {
						return {};
					}
					error = GetLastError();
					if (error == ERROR_ALREADY_EXISTS || error == ERROR_FILE_EXISTS) {
						break;
					}
					std::this_thread::sleep_for(std::chrono::milliseconds(50));
				}
				return std::unexpected(windows_error(error));
			},
			.delete_file = [](const fs::path& file) -> std::expected<void, std::string> {
				DWORD error = ERROR_SUCCESS;
				// A virus scanner or indexer can hold the file for a moment, so retry briefly.
				for (int attempt = 0; attempt < 5; attempt++) {
					if (DeleteFileW(file.c_str())) {
						return {};
					}
					error = GetLastError();
					if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) {
						return {};
					}
					const DWORD attributes = GetFileAttributesW(file.c_str());
					if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_READONLY) != 0) {
						SetFileAttributesW(file.c_str(), attributes & ~FILE_ATTRIBUTE_READONLY);
					}
					std::this_thread::sleep_for(std::chrono::milliseconds(50));
				}
				return std::unexpected(windows_error(error));
			},
		};
	}

	/// Writes every file the plan copies into the map folder: all of them, or after an error none, with the map folder as before. No
	/// file is overwritten unless its row says replace. `map_root` itself may be a link; nothing below it may.
	std::expected<ImportResult, ImportError>
	execute_import(const ImportPlan& plan, const fs::path& map_root, const ImportFileOps& ops = windows_file_ops()) {
		ImportTransaction transaction(ops);
		std::string failure;
		try {
			std::error_code ec;
			if (map_root.empty() || !fs::is_directory(map_root, ec)) {
				return std::unexpected(ImportError { .message = "the map folder is not there" });
			}
			if (const auto done = transaction.run(plan, fs::absolute(map_root)); !done) {
				failure = done.error();
			}
		} catch (const std::exception& e) {
			failure = std::format("the import failed: {}", e.what());
		}
		if (!failure.empty()) {
			return std::unexpected(transaction.roll_back(std::move(failure)));
		}
		return transaction.finish();
	}
}
