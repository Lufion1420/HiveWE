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
import MdxModelPaths;
import MdxTexturePaths;
import ModelTextureSource;
import Utilities;
import WmPack;
import "ankerl/unordered_dense.h";

namespace fs = std::filesystem;

// Import to Map (Asana 1220970799990460). plan_import decides which files a model needs, where each goes in the map folder and what
// happens to it, without writing. execute_import writes a plan into the map folder, all of it or nothing. The model and everything it
// names are untrusted. The files include the models that particle emitters and attachments name, and theirs in turn
// (Asana 1220986694091496).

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
		/// A model that a particle emitter or an attachment names, in the imported model or in another such model.
		child_model,
		/// A reference that is only listed: nothing is copied or changed for it.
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
		/// The model's folder has other bytes than the game at `path` (for a model: also than the game's .mdl there): copied to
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
		/// Set exactly on nested_model rows: the reference is not imported, `note` says why.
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
		/// The files are the entries of an effect pack, not those of a folder: only the wording differs.
		bool effect_pack = false;
	};

	/// What the map and the game already hold. A key is a lowercase, backslash separated path that passed the allowlist's path rules.
	struct MapLookup {
		/// Empty: the map folder has nothing there. A folder or an unreadable file is something, whose read fails.
		std::function<std::optional<ImportFile>(const std::string& key)> map_file;
		/// The game's own bytes under exactly this name in its SD or HD view.
		std::function<std::optional<Bytes>(const std::string& key, bool hd_view)> game_file;
	};

	struct ImportLimits {
		/// Of the model and of each child model.
		std::uint64_t model = 256ull << 20;
		std::uint64_t texture = 128ull << 20;
		/// Of everything that gets copied.
		std::uint64_t total = 1ull << 30;
		/// Levels of child models below the imported one.
		std::size_t child_depth = 4;
		/// Child model rows in one plan.
		std::size_t child_models = 64;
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

	/// What in a model names a file.
	enum class NamedBy {
		texture,
		emitter,
		attachment,
		popcorn
	};

	/// A place in a model's bytes that names the file of a row.
	struct EntryRef {
		/// The row of the naming model in ImportPlan::rows.
		std::size_t model_row = 0;
		/// The index in that model's mdx::scan_textures order for a texture, else in its mdx::scan_model_references order.
		std::size_t entry = 0;
		NamedBy by = NamedBy::texture;

		bool operator==(const EntryRef&) const = default;
	};

	struct ImportRow {
		RowKind kind = RowKind::texture;
		RowState state = RowState::missing;
		/// As the first model found naming the file stores it (any bytes). For the imported model itself: its file name.
		std::string name;
		/// The destination the name stands for, backslash separated. Safe to write only when `copy` is set.
		std::string path;
		/// `path` in lowercase.
		std::string key;
		/// Where the naming models, or for the model row the object, find this file after the import. Empty: the import does nothing
		/// for it.
		std::string target;
		/// The free name found for a rename, empty without one.
		std::string rename_path;
		/// Set exactly on other_file rows.
		std::optional<RowAction> action;
		/// `source` is to be written to `target`.
		bool copy = false;
		std::string note;
		/// Where models name this file. None for the model row. On a nested_model row: where the reference that is only listed is.
		std::vector<EntryRef> uses;
		/// The bytes of this file. For a model: with the renamed files it names patched in.
		std::optional<ImportFile> source;
	};

	struct ImportPlan {
		/// The model first, then its textures, then each child model in the order it was found (depth first, a model's references in
		/// file order) followed by the textures it is the first to name, then the references that are only listed, in the order they
		/// were found. A file named from several places has one row. Empty for a map or game model.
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
	using model_import::EntryRef;
	using model_import::ImportError;
	using model_import::ImportFile;
	using model_import::ImportFileOps;
	using model_import::ImportPlan;
	using model_import::ImportRequest;
	using model_import::ImportResult;
	using model_import::ImportRow;
	using model_import::MapLookup;
	using model_import::NamedBy;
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

	/// Where a model file goes: the map's file comes before the game's. A file the game has with other bytes, and no free new name,
	/// leaves the row without a target.
	void resolve_model(
		ImportRow& row,
		const MapPath& path,
		const Bytes& bytes,
		const ImportRequest& request,
		const MapLookup& lookup,
		std::set<std::string>& reserved
	) {
		if (const auto existing = lookup.map_file(path.key)) {
			resolve_against_map(row, *existing, path, FileRole::model, bytes, request, lookup, reserved);
		} else if (const GameMatch game = compare_with_game(lookup, path.key, FileRole::model, bytes); game == GameMatch::different) {
			resolve_against_game(row, path, FileRole::model, bytes, lookup, reserved);
		} else {
			row.state = game == GameMatch::same ? RowState::same_as_game : RowState::will_copy;
			row.target = path.display;
			row.copy = game == GameMatch::absent;
		}
	}

	/// For a file that neither the model's source nor the map or the game has.
	const char* not_found_note(const ImportRequest& request) {
		return request.source.effect_pack ? "Not found in the effect pack, in the map or in the game."
										  : "Not found beside the model, in the map or in the game.";
	}

	void plan_texture(ImportRow& row,const ImportRequest& request, const MapLookup& lookup, std::set<std::string>& reserved) {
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
				row.note = not_found_note(request);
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

	/// A stored file name as a destination: backslashes, without one leading ".\" (the preview accepts it too).
	std::string destination_of(std::string name) {
		std::ranges::replace(name, '/', '\\');
		if (name.starts_with(".\\")) {
			name.erase(0, 2);
		}
		return name;
	}
}

export namespace model_import {
	/// The file a model path of a particle emitter or an attachment stands for: relative to the map folder (not to the naming model's
	/// folder), backslash separated, ending in .mdx because a stored .mdl is read as .mdx. Empty: it names no model. The result has
	/// not passed the allowlist. How the game resolves these paths is unverified (the rules follow WarMash), so they are all here.
	std::optional<std::string> child_model_destination(const std::string_view stored) {
		const std::string path = destination_of(std::string(stored));
		const std::size_t name_start = path.rfind('\\') + 1; // 0 without a separator
		const std::size_t dot = path.rfind('.');
		if (dot == std::string::npos || dot <= name_start) {
			return std::nullopt;
		}
		const std::string extension = to_lowercase_copy(path.substr(dot));
		if (extension != ".mdl" && extension != ".mdx") {
			return std::nullopt;
		}
		return path.substr(0, dot) + ".mdx";
	}
}

namespace {
	/// The node flags of a particle emitter that say what its path names.
	constexpr std::uint32_t emitter_uses_mdl = 0x8000;
	constexpr std::uint32_t emitter_uses_tga = 0x10000;

	/// Whether the model reader accepts these bytes.
	std::expected<void, std::string> check_with_model_reader(const Bytes& bytes) {
		try {
			BinaryReader reader(decltype(BinaryReader::buffer)(bytes.begin(), bytes.end()));
			const mdx::MDX model(reader);
		} catch (const std::exception& e) {
			return std::unexpected(std::string(e.what()));
		}
		return {};
	}

	/// The names to change in one model's bytes.
	struct ModelPatches {
		std::vector<std::pair<mdx::RawTexture, std::string>> textures;
		std::vector<std::pair<mdx::RawModelReference, std::string>> models;

		bool empty() const {
			return textures.empty() && models.empty();
		}
	};

	std::expected<void, std::string> apply_patches(Bytes& bytes, const ModelPatches& patches) {
		for (const auto& [entry, name] : patches.textures) {
			if (const auto patched = mdx::patch_texture_name(bytes, entry, name); !patched) {
				return patched;
			}
		}
		for (const auto& [reference, name] : patches.models) {
			if (const auto patched = mdx::patch_model_reference(bytes, reference, name); !patched) {
				return patched;
			}
		}
		return {};
	}

	/// A model whose names are followed: the imported one, or a child model that was read.
	struct ModelNode {
		std::vector<mdx::RawTexture> textures;
		std::vector<mdx::RawModelReference> references;
		/// An index in `textures` and the row of the file it names.
		std::vector<std::pair<std::size_t, std::size_t>> texture_links;
		/// The same for `references`. A reference back to a model that leads here has none, so it stays as stored.
		std::vector<std::pair<std::size_t, std::size_t>> model_links;
		/// Of a child model: its file as found, with the hash of the bytes the names were read from, and its destination.
		ImportFile file;
		MapPath path;
	};

	/// The plan of a folder or memory model, in two passes. The first walks every model the import reaches, which reserves every name
	/// they use. The second decides each file, a model only after every file it names, because its bytes depend on theirs.
	class Planner {
		const ImportRequest& request;
		const MapLookup& lookup;
		/// The model, textures and child models, in the order of ImportPlan::rows.
		std::vector<ImportRow> files;
		/// The references that are only listed.
		std::vector<ImportRow> listed;
		/// By row in `files`. A map, so a node stays where it is while others are added.
		std::map<std::size_t, ModelNode> models;
		/// Every name the plan uses: a renamed file must not take one, or it would answer another reference.
		std::set<std::string> reserved;
		/// Rows in `files` by key.
		std::map<std::string, std::size_t> texture_rows;
		std::map<std::string, std::size_t> model_rows;
		/// Rows in `listed` by what makes two references one row.
		std::map<std::string, std::size_t> listed_rows;
		/// The models being walked: the one in hand and those that led to it.
		std::set<std::size_t> open;
		/// Rows of the walked models, each after every model it names (references back aside).
		std::vector<std::size_t> finished;
		std::size_t child_count = 0;

		/// Adds a reference to the row that `same` stands for. An empty `same` always makes a new row.
		void list(
			const std::string& same,
			const std::string& name,
			const std::string& path,
			std::string note,
			const std::optional<EntryRef> use
		) {
			if (!same.empty()) {
				const auto [found, added] = listed_rows.try_emplace(same, listed.size());
				if (!added) {
					if (use) {
						listed[found->second].uses.push_back(*use);
					}
					return;
				}
			}
			ImportRow row {
				.kind = RowKind::nested_model,
				.state = RowState::nested_model,
				.name = name,
				.path = path,
				.key = to_lowercase_copy(path),
				.note = std::move(note),
			};
			if (use) {
				row.uses.push_back(*use);
			}
			listed.push_back(std::move(row));
		}

		/// Adds the rows for everything the model in row `index` names, `depth` levels below the imported one.
		void walk(const std::size_t index, const std::size_t depth) {
			ModelNode& node = models.at(index);
			for (std::size_t i = 0; i < node.textures.size(); i++) {
				const mdx::RawTexture& entry = node.textures[i];
				if (entry.replaceable_id != 0 || entry.name_bytes.empty()) {
					continue;
				}
				const std::string path = destination_of(entry.name_bytes);
				const std::string key = to_lowercase_copy(path);
				const auto [found, added] = texture_rows.try_emplace(key, files.size());
				if (added) {
					files.push_back(ImportRow { .name = entry.name_bytes, .path = path, .key = key });
					reserved.insert(key);
				}
				files[found->second].uses.push_back(EntryRef { .model_row = index, .entry = i, .by = NamedBy::texture });
				node.texture_links.emplace_back(i, found->second);
			}

			open.insert(index);
			for (std::size_t i = 0; i < node.references.size(); i++) {
				follow(index, node, i, depth);
			}
			open.erase(index);
			finished.push_back(index);
		}

		/// One emitter, attachment or popcorn path of the model in row `index`.
		void follow(const std::size_t index, ModelNode& node, const std::size_t entry, const std::size_t depth) {
			const mdx::RawModelReference& reference = node.references[entry];
			const std::string& stored = reference.name_bytes;
			if (stored.empty()) {
				return;
			}
			const std::string plain = destination_of(stored);
			if (reference.kind == mdx::RawModelReference::Kind::popcorn) {
				reserved.insert(to_lowercase_copy(plain));
				list(
					{},
					stored,
					reference.name_ok ? stored : "(unreadable)",
					"The effect file of a popcorn emitter is not imported.",
					EntryRef { .model_row = index, .entry = entry, .by = NamedBy::popcorn }
				);
				return;
			}
			const bool emitter = reference.kind == mdx::RawModelReference::Kind::emitter;
			const EntryRef use { .model_row = index, .entry = entry, .by = emitter ? NamedBy::emitter : NamedBy::attachment };
			if (emitter && (reference.node_flags & emitter_uses_tga) != 0 && (reference.node_flags & emitter_uses_mdl) == 0) {
				reserved.insert(to_lowercase_copy(plain));
				list("image:" + to_lowercase_copy(plain), stored, stored, "The emitter shows an image, not a model.", use);
				return;
			}

			const std::string path = model_import::child_model_destination(stored).value_or(plain);
			const std::string key = to_lowercase_copy(path);
			reserved.insert(key);
			if (const auto known = model_rows.find(key); known != model_rows.end()) {
				const std::size_t row = known->second;
				if (!open.contains(row)) {
					files[row].uses.push_back(use);
					node.model_links.emplace_back(entry, row);
					return;
				}
				const std::string& named = files[row].path;
				list(
					std::format("back:{}:{}", index, key),
					stored,
					stored,
					std::format("Refers back to {}, which names it: the reference is kept as stored.", named.substr(named.rfind('\\') + 1)),
					use
				);
				return;
			}
			if (depth >= request.limits.child_depth) {
				const std::string note =
					std::format("Too deep: models are followed {} levels below the imported one.", request.limits.child_depth);
				list("deep:" + key, stored, stored, note, use);
				return;
			}
			if (child_count >= request.limits.child_models) {
				const std::string note = std::format("More than {} models: this one is not imported.", request.limits.child_models);
				list("many:" + key, stored, stored, note, use);
				return;
			}

			child_count++;
			const std::size_t row = files.size();
			files.push_back(ImportRow { .kind = RowKind::child_model, .name = stored, .path = path, .key = key, .uses = { use } });
			model_rows.emplace(key, row);
			node.model_links.emplace_back(entry, row);
			if (auto child = open_child(files[row], reference.name_ok)) {
				models.emplace(row, std::move(*child));
				walk(row, depth + 1);
			}
		}

		/// Finds and reads the file of a new child model row. Empty: there is nothing to walk, and the row says why or what is used.
		std::optional<ModelNode> open_child(ImportRow& row, const bool name_ends) {
			const auto refuse = [&](const RowState state, std::string note) -> std::optional<ModelNode> {
				row.state = state;
				row.note = std::move(note);
				return std::nullopt;
			};
			if (!name_ends) {
				return refuse(RowState::bad_path, "The stored path has no end.");
			}
			// Nothing is looked up for a path the allowlist refuses.
			const auto path = map_import::validate_map_path(row.path, FileRole::model);
			if (!path) {
				if (path.error().kind == map_import::PathRefusal::Kind::bad_path) {
					return refuse(RowState::bad_path, path.error().reason);
				}
				return refuse(RowState::not_supported, "The path names no .mdl or .mdx file.");
			}

			std::expected<std::optional<ImportFile>, std::string> found = std::optional<ImportFile>();
			if (request.source.find) {
				found = request.source.find(*path);
			}
			if (!found) {
				return refuse(RowState::bad_path, found.error());
			}
			if (!found->has_value()) {
				if (lookup.map_file(path->key)) {
					row.state = RowState::in_map;
					row.target = path->display;
				} else if (game_has(lookup, path->key, FileRole::model)) {
					row.state = RowState::game_file;
					row.target = path->display;
				} else {
					row.state = RowState::missing;
					row.note = not_found_note(request);
					if (request.source.find) {
						const MapPath text_path {
							.display = path->display.substr(0, path->display.size() - 4) + ".mdl",
							.key = path->key.substr(0, path->key.size() - 4) + ".mdl",
						};
						if (const auto text = request.source.find(text_path); text && text->has_value()) {
							// Never for an effect pack: a model entry that is not .mdx is unusable.
							row.note = "Only .mdx is imported: the model's folder has the .mdl file.";
						}
					}
				}
				return std::nullopt;
			}

			const ImportFile& file = **found;
			const auto too_large = [&] {
				return refuse(RowState::too_large, std::format("Larger than {} bytes.", request.limits.model));
			};
			if (file.size > request.limits.model) {
				return too_large();
			}
			const auto bytes = file.read();
			if (!bytes) {
				return refuse(RowState::unreadable, bytes.error());
			}
			// The file may have grown since its size was taken.
			if (bytes->size() > request.limits.model) {
				return too_large();
			}
			const auto damaged = [&](const std::string& reason) {
				return refuse(RowState::unreadable, "The model cannot be read: " + reason);
			};
			auto textures = mdx::scan_textures(*bytes);
			if (!textures) {
				return damaged(textures.error());
			}
			auto references = mdx::scan_model_references(*bytes);
			if (!references) {
				return damaged(references.error());
			}
			if (const auto checked = check_with_model_reader(*bytes); !checked) {
				return damaged(checked.error());
			}
			return ModelNode {
				.textures = std::move(*textures),
				.references = std::move(*references),
				.file = ImportFile { .size = bytes->size(), .read = file.read, .hash = model_import::content_hash(*bytes) },
				.path = *path,
			};
		}

		/// Whether a model has to be changed to find the file of a row, which it names as `stored`.
		static bool needs_patch(const ImportRow& file, const std::string_view stored) {
			if (file.target.empty()) {
				return false;
			}
			// The preview drops a leading ".\", the game is not known to: a file from the model's folder is named by its destination.
			const bool dotted = file.source && (stored.starts_with(".\\") || stored.starts_with("./"));
			return file.target != file.path || dotted;
		}

		/// What to change in a model. Every file it names has been decided.
		ModelPatches patches_for(const ModelNode& node) const {
			ModelPatches patches;
			for (const auto& [entry, row] : node.texture_links) {
				if (needs_patch(files[row], node.textures[entry].name_bytes)) {
					patches.textures.emplace_back(node.textures[entry], files[row].target);
				}
			}
			for (const auto& [entry, row] : node.model_links) {
				const std::string& stored = node.references[entry].name_bytes;
				if (needs_patch(files[row], stored)) {
					// The stored extension stays: a .mdl reference remains one.
					const std::string& target = files[row].target;
					patches.models.emplace_back(
						node.references[entry], target.substr(0, target.size() - 4) + stored.substr(stored.size() - 4)
					);
				}
			}
			return patches;
		}

		/// Patches a child model, then decides where it goes.
		std::expected<void, std::string> decide_child(const std::size_t index) {
			ImportRow& row = files[index];
			const ModelNode& node = models.at(index);
			auto bytes = node.file.read();
			if (!bytes || model_import::content_hash(*bytes) != node.file.hash) {
				row.state = RowState::unreadable;
				row.note = "The file changed while the import was planned.";
				return {};
			}
			const auto patches = std::make_shared<const ModelPatches>(patches_for(node));
			if (const auto patched = apply_patches(*bytes, *patches); !patched) {
				return patched;
			}
			// Read and patched again when written, so the plan holds no child model in memory.
			row.source = ImportFile {
				.size = bytes->size(),
				.read = [read = node.file.read, patches]() -> std::expected<Bytes, std::string> {
					auto again = read();
					if (again) {
						if (const auto patched = apply_patches(*again, *patches); !patched) {
							return std::unexpected(patched.error());
						}
					}
					return again;
				},
				.hash = model_import::content_hash(*bytes),
			};
			resolve_model(row, node.path, *bytes, request, lookup, reserved);
			if (row.target.empty()) {
				row.note = "No new name fits the path limits, so the game's file is used.";
			}
			return {};
		}

	  public:
		Planner(const ImportRequest& request, const MapLookup& lookup) : request(request), lookup(lookup) {}

		/// `textures` and `references` are the imported model's. Called once.
		std::expected<ImportPlan, std::string> run(
			const MapPath& model_path,
			std::vector<mdx::RawTexture> textures,
			std::expected<std::vector<mdx::RawModelReference>, std::string> references
		) {
			files.push_back(ImportRow {
				.kind = RowKind::model,
				.name = request.model_name,
				.path = model_path.display,
				.key = model_path.key,
			});
			reserved.insert(model_path.key);
			model_rows.emplace(model_path.key, 0);
			ModelNode& root = models[0];
			root.textures = std::move(textures);
			if (references) {
				root.references = std::move(*references);
			} else {
				// The model reader accepted the model, so it is still imported: only the models it names are not known.
				list(
					{},
					{},
					"(unreadable)",
					"The model's emitter and attachment paths cannot be read, so the models they name are not imported.",
					std::nullopt
				);
			}
			walk(0, 0);

			for (ImportRow& row : files) {
				if (row.kind == RowKind::texture) {
					plan_texture(row, request, lookup, reserved);
				}
			}
			for (const std::size_t index : finished) {
				if (index != 0) {
					if (const auto decided = decide_child(index); !decided) {
						return std::unexpected(decided.error());
					}
				}
			}

			const auto model_bytes = std::make_shared<Bytes>(request.model_bytes);
			if (const auto patched = apply_patches(*model_bytes, patches_for(root)); !patched) {
				return std::unexpected(patched.error());
			}
			ImportRow& model = files.front();
			model.source = ImportFile {
				.size = model_bytes->size(),
				.read = [model_bytes]() -> std::expected<Bytes, std::string> {
					return *model_bytes;
				},
				.hash = model_import::content_hash(*model_bytes),
			};
			resolve_model(model, model_path, *model_bytes, request, lookup, reserved);
			if (model.target.empty()) {
				return std::unexpected("the game has another model at " + model_path.display + " and no new name fits the path limits");
			}

			ImportPlan plan;
			plan.object_model_path = model.target;
			plan.rows = std::move(files);
			std::ranges::move(listed, std::back_inserter(plan.rows));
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
	};

	std::expected<ImportPlan, std::string> build_plan(const ImportRequest& request, const MapLookup& lookup) {
		if (request.origin == Origin::map || request.origin == Origin::game) {
			if (request.existing_path.empty()) {
				return std::unexpected("the model has no path in the map or the game");
			}
			ImportPlan plan;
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
		// Names come from the bytes themselves: they are what gets patched, and the model reader can see others in a damaged file.
		auto textures = mdx::scan_textures(request.model_bytes);
		if (!textures) {
			return std::unexpected("the model cannot be read: " + textures.error());
		}
		if (const auto checked = check_with_model_reader(request.model_bytes); !checked) {
			return std::unexpected("the model cannot be read: " + checked.error());
		}

		const std::string file_name = importable_model_name(request.model_name);
		const auto model_path = map_import::validate_map_path(
			request.model_folder.empty() ? file_name : request.model_folder + "\\" + file_name,
			FileRole::model
		);
		if (!model_path) {
			return std::unexpected("the model cannot go into this folder: " + model_path.error().reason);
		}
		return Planner(request, lookup).run(*model_path, std::move(*textures), mdx::scan_model_references(request.model_bytes));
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
				const FileRole role = row.kind == RowKind::texture ? FileRole::texture : FileRole::model;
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

	/// The files of a model read from an effect pack: the entries of that pack, by name key. Nothing beside the pack is looked at, so
	/// whatever the pack does not have is left to the map and the game. An entry that cannot be unpacked is a file that cannot be read,
	/// however often it was tried before: a plan made again says the same.
	ImportFileSource pack_file_source(std::shared_ptr<const WmPack> pack) {
		return ImportFileSource {
			.find = [pack = std::move(pack)](const map_import::MapPath& path) -> std::expected<std::optional<ImportFile>, std::string> {
				const auto index = pack ? pack->find_at_open(path.display) : std::nullopt;
				if (!index) {
					return std::optional<ImportFile>();
				}
				return std::optional(ImportFile {
					.size = pack->entries()[*index].raw_size,
					.read = [pack, index = *index]() -> std::expected<Bytes, std::string> {
						auto bytes = pack->unpack(index);
						if (!bytes) {
							return std::unexpected(std::format("The file in the effect pack cannot be used ({}).", bytes.error()));
						}
						return std::move(*bytes);
					},
				});
			},
			.effect_pack = true,
		};
	}

	/// For an absolute path that points into an effect pack on disk: fills the request's model and source from that entry (a .mdl name
	/// is read as .mdx), as a model from a folder, and leaves the folder to import into and the chosen actions alone. An error says why
	/// the model cannot be imported. No value: the path is no pack path (a folder may be named like a pack), and nothing changed.
	std::optional<std::expected<void, std::string>> read_pack_model(const fs::path& absolute, ImportRequest& request) {
		const auto in_pack = resolve_disk_pack_path(absolute);
		if (in_pack && !in_pack->has_value()) {
			return std::nullopt;
		}
		request.origin = Origin::folder;
		request.model_name.clear();
		request.model_bytes.clear();
		request.existing_path.clear();
		request.source = {};
		if (!in_pack) {
			return std::unexpected("the effect pack cannot be read: " + in_pack.error());
		}

		std::string name = (*in_pack)->entry;
		if (name.size() >= 4 && name_key(std::string_view(name).substr(name.size() - 4)) == ".mdl") {
			name.replace(name.size() - 3, 3, "mdx");
		}
		request.model_name = name.substr(name.find_last_of("/\\") + 1);

		const auto pack = open_pack_shared((*in_pack)->pack);
		if (!pack) {
			return std::unexpected(std::format("the effect pack cannot be read: {} ({})", pack.error().message, pack.error().code));
		}
		const auto index = (*pack)->find_at_open(name);
		if (!index || std::string_view((*pack)->entries()[*index].type.data(), 4) != "MODL") {
			return std::unexpected("the model is not in the effect pack");
		}
		// Before the entry is unpacked into memory.
		if ((*pack)->entries()[*index].raw_size > request.limits.model) {
			return std::unexpected(std::format("the model is larger than {} bytes", request.limits.model));
		}
		auto bytes = (*pack)->unpack(*index);
		if (!bytes) {
			return std::unexpected(std::format("the model in the effect pack cannot be used ({})", bytes.error()));
		}
		request.model_bytes = std::move(*bytes);
		request.source = pack_file_source(*pack);
		return std::expected<void, std::string>();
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
				&& x.rename_path == y.rename_path && x.action == y.action && x.copy == y.copy && x.uses == y.uses
				&& x.source.has_value() == y.source.has_value()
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
