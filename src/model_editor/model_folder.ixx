export module ModelFolder;

import std;
import BinaryReader;
import Hierarchy;
import MDX;
import ModelCatalog;
import Utilities;
import no_init_allocator;
import types;
export import ModelTextureSource;

namespace fs = std::filesystem;

/// The non-GL, non-widget side of the model browser's Folder source: walking a folder on disk, counting and filtering what was found, and
/// reading one model file. Everything here is safe to call from a worker thread. Folders are only ever read.

export struct ModelFolderScan {
	/// Every folder below the root, relative to it, sorted without regard to letter case (a parent comes before its children).
	std::vector<fs::path> folders;
	/// The models, paths relative to the root, in the same order. The category is not used for a folder.
	std::vector<ModelEntry> models;
	/// Not empty when the folder could not be walked to the end.
	std::string error;
};

/// A `.mdx` or `.mdl` file, any letter case. Portraits are listed too: on disk they are files like any other.
export bool is_folder_model(const fs::path& path) {
	const std::string extension = model_catalog_key(utf8_from_path(path.extension()));
	return extension == ".mdx" || extension == ".mdl";
}

/// True when any part of the relative folder starts with `_` (backups, build folders and the like).
export bool is_underscore_folder(const fs::path& relative_folder) {
	return std::ranges::any_of(relative_folder, [](const fs::path& part) { return part.native().starts_with(fs::path("_").native()); });
}

/// The names of the models of an effect pack that its tables allow to be used, in record order. Safe on a worker thread. Never throws.
export std::expected<std::vector<std::string>, PackRefusal> list_pack_models(const fs::path& pack_file) {
	try {
		const auto pack = open_pack_shared(pack_file);
		if (!pack) {
			return std::unexpected(pack.error());
		}
		std::vector<std::string> names;
		for (const PackEntry& entry : (*pack)->entries()) {
			if (entry.status == PackEntryStatus::ok && std::string_view(entry.type.data(), entry.type.size()) == "MODL") {
				names.push_back(entry.name);
			}
		}
		return names;
	} catch (...) {
		return std::unexpected(PackRefusal { .code = "out_of_memory", .message = "not enough memory" });
	}
}

/// Walks `root`. `cancel` stops the walk early, `found` counts the models seen so far (for a progress line). With `list_packs` every
/// effect pack below the root is opened and each of its models is listed; a refused pack lists nothing. Never throws.
export ModelFolderScan scan_model_folder(
	const fs::path& root,
	const std::atomic<bool>* cancel = nullptr,
	std::atomic<std::size_t>* found = nullptr,
	const bool list_packs = false
) {
	ModelFolderScan scan;
	try {
		std::vector<std::pair<std::string, fs::path>> folders;
		std::vector<std::pair<std::string, ModelEntry>> models;

		std::error_code ec;
		// Packs are opened by absolute path only.
		const fs::path absolute_root = list_packs ? fs::absolute(root) : fs::path();
		const auto add_model = [&](fs::path relative, fs::path pack) {
			std::string key = model_catalog_key(utf8_from_path(relative));
			models.emplace_back(std::move(key), ModelEntry { std::move(relative), ModelCategory::Map, std::move(pack) });
			if (found) {
				++*found;
			}
		};
		auto it = fs::recursive_directory_iterator(root, fs::directory_options::skip_permission_denied, ec);
		for (; !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
			if (cancel && cancel->load()) {
				scan.error = "cancelled";
				return scan;
			}
			std::error_code entry_error;
			const bool folder = it->is_directory(entry_error);
			const bool file = !folder && it->is_regular_file(entry_error);
			const bool model = file && is_folder_model(it->path());
			const bool pack = list_packs && file && has_pack_extension(it->path());
			if (!folder && !model && !pack) {
				continue;
			}
			fs::path relative = it->path().lexically_relative(root);
			if (folder) {
				std::string key = model_catalog_key(utf8_from_path(relative));
				folders.emplace_back(std::move(key), std::move(relative));
			} else if (model) {
				add_model(std::move(relative), {});
			} else {
				const fs::path pack_file = absolute_root / relative;
				// A path is split at its first pack segment, so nothing reaches a pack below a folder that is named like one.
				const auto reached = parse_pack_path(pack_file / "model.mdx");
				if (!reached || !reached->has_value() || (*reached)->pack != pack_file) {
					continue;
				}
				if (const auto names = list_pack_models(pack_file)) {
					for (const std::string& name : *names) {
						add_model(relative / fs::path(std::u8string(name.begin(), name.end())), relative);
					}
				}
			}
		}
		if (ec) {
			scan.error = ec.message();
		}

		std::ranges::sort(folders);
		std::ranges::sort(models, [](const auto& a, const auto& b) {
			return std::tie(a.first, a.second.path) < std::tie(b.first, b.second.path);
		});
		for (auto& [key, path] : folders) {
			scan.folders.push_back(std::move(path));
		}
		for (auto& [key, entry] : models) {
			scan.models.push_back(std::move(entry));
		}
	} catch (const std::exception& e) {
		scan.error = e.what();
	}
	return scan;
}

/// Models in each folder including its subfolders, keyed by utf8_from_path of the relative folder ("" is the root). A folder without any
/// has no entry. Without `show_underscore` the models below `_` folders are not counted anywhere.
export std::unordered_map<std::string, std::size_t> folder_model_counts(const ModelFolderScan& scan, const bool show_underscore) {
	std::unordered_map<std::string, std::size_t> counts;
	for (const ModelEntry& model : scan.models) {
		fs::path folder = listing_folder(model);
		if (!show_underscore && is_underscore_folder(folder)) {
			continue;
		}
		for (; !folder.empty(); folder = folder.parent_path()) {
			++counts[utf8_from_path(folder)];
		}
		++counts[""];
	}
	return counts;
}

/// Indices into `models` of those in `folder` (relative, empty for the root) that match `query` (as filter_model_entries does, on the
/// relative path).
export std::vector<std::size_t> filter_folder_models(
	const std::span<const ModelEntry> models,
	const fs::path& folder,
	const bool include_subfolders,
	const bool show_underscore,
	const std::string_view query
) {
	std::vector<std::size_t> result;
	for (const std::size_t i : filter_model_entries(models, std::nullopt, query)) {
		const fs::path parent = listing_folder(models[i]);
		if (!show_underscore && is_underscore_folder(parent)) {
			continue;
		}
		const bool below = std::mismatch(folder.begin(), folder.end(), parent.begin(), parent.end()).first == folder.end();
		if (include_subfolders ? below : parent == folder) {
			result.push_back(i);
		}
	}
	return result;
}

/// Parses MDX bytes for the Model Editor and its browser: refuses a file that is not MDX at all (MDX::load leaves an empty model for
/// a wrong magic number), one without model data (mdx::empty_file_problem) and a model the renderers cannot draw safely
/// (MDX::render_problem). Throws what the reader throws.
export std::expected<std::shared_ptr<mdx::MDX>, std::string> parse_drawable_mdx(BinaryReader& reader) {
	if (reader.buffer.size() < 4 || std::memcmp(reader.buffer.data(), "MDLX", 4) != 0) {
		return std::unexpected("This is not an MDX file.");
	}
	if (const auto problem = mdx::empty_file_problem(reader.buffer)) {
		return std::unexpected("The model is empty: " + *problem + ".");
	}
	auto model = std::make_shared<mdx::MDX>(reader);
	if (const auto problem = model->render_problem()) {
		return std::unexpected("The model is damaged: " + *problem + ".");
	}
	return model;
}

/// A model read for viewing, with where it looks for its textures. Both come from one read, so a pack model takes its textures from the
/// pack it was read from.
export struct LoadedModel {
	std::shared_ptr<mdx::MDX> mdx;
	ModelTextureSource textures;
};

namespace {
	/// A path that ends with its pack names no model (spec rule 7).
	std::unexpected<std::string> refuse_bare_pack_path(const fs::path& path) {
		fs::path named = path;
		while (!named.has_filename() && named.has_relative_path()) {
			named = named.parent_path();
		}
		std::println("[wmpack] {} names no model inside the pack", utf8_from_path(path));
		return std::unexpected(std::format("{} names no model inside the pack", utf8_from_path(named.filename())));
	}

	/// A `.mdx` or `.mdl` file.
	std::expected<std::shared_ptr<mdx::MDX>, std::string> read_model_file(const fs::path& path) {
		const std::string extension = model_catalog_key(utf8_from_path(path.extension()));
		if (extension == ".mdl") {
			const auto file = read_text_file(path);
			auto result = mdx::MDX::from_mdl(file);
			if (!result.has_value()) {
				return std::unexpected(result.error());
			}
			auto model = std::make_shared<mdx::MDX>(std::move(result.value()));
			if (const auto problem = model->render_problem()) {
				return std::unexpected("The model is damaged: " + *problem + ".");
			}
			return model;
		}
		if (extension == ".mdx") {
			auto reader = read_file(path);
			if (!reader.has_value()) {
				return std::unexpected(reader.error());
			}
			return parse_drawable_mdx(reader.value());
		}
		return std::unexpected("Unsupported file type");
	}
}

/// Reads and parses one model of an effect pack; its textures come from the same pack first. A `.mdl` entry name is read as `.mdx`.
/// A model that cannot be drawn safely is an error. Safe on a worker thread. Never throws.
export std::expected<LoadedModel, std::string> load_pack_model(const PackPath& path) {
	std::string pack_name;
	std::string name;
	try {
		pack_name = utf8_from_path(path.pack.filename());
		name = path.entry;
		if (name.size() >= 4 && name_key(std::string_view(name).substr(name.size() - 4)) == ".mdl") {
			name.replace(name.size() - 3, 3, "mdx");
		}

		const auto pack = open_pack_shared(path.pack);
		if (!pack) {
			return std::unexpected(
				std::format("{} is not a readable effect pack: {} ({})", pack_name, pack.error().message, pack.error().code)
			);
		}
		// Also an entry an earlier unpack found broken: it is in the pack, and unpack says again why it cannot be used.
		const auto index = (*pack)->find_at_open(name);
		if (!index) {
			return std::unexpected(std::format("{} is not in {}", name, pack_name));
		}
		const PackEntry& entry = (*pack)->entries()[*index];
		if (std::string_view(entry.type.data(), entry.type.size()) != "MODL") {
			return std::unexpected(std::format("{} in {} is not a model", name, pack_name));
		}
		auto raw = (*pack)->unpack(*index);
		if (!raw) {
			return std::unexpected(std::format("{} in {} cannot be used ({})", name, pack_name, raw.error()));
		}
		BinaryReader reader(std::vector<u8, default_init_allocator<u8>>(raw->begin(), raw->end()));
		*raw = {};
		auto model = parse_drawable_mdx(reader);
		if (!model) {
			return std::unexpected(model.error());
		}
		return LoadedModel { std::move(*model), ModelTextureSource::from_pack(*pack) };
	} catch (const std::exception& e) {
		return std::unexpected(std::format("{} in {} is not a readable model: {}", name, pack_name, e.what()));
	} catch (...) {
		return std::unexpected(std::format("{} in {} is not a readable model", name, pack_name));
	}
}

/// Reads and parses a `.mdx` or `.mdl` file from disk (not through the Hierarchy), or, for an absolute path into an effect pack, that
/// entry. A model that cannot be drawn safely is an error.
export std::expected<LoadedModel, std::string> load_model_from_disk(const fs::path& path) {
	try {
		if (path.is_absolute()) {
			// Before the extension is looked at: the path of a pack entry ends in .mdx but names no file.
			const auto in_pack = resolve_disk_pack_path(path);
			if (!in_pack) {
				if (in_pack.error() == bare_pack_path_error) {
					return refuse_bare_pack_path(path);
				}
				return std::unexpected(std::format("{}: {}", utf8_from_path(path.filename()), in_pack.error()));
			}
			if (in_pack->has_value()) {
				return load_pack_model(**in_pack);
			}
			if (has_pack_extension(path)) {
				return refuse_bare_pack_path(path);
			}
		}
		auto model = read_model_file(path);
		if (!model) {
			return std::unexpected(model.error());
		}
		return LoadedModel { std::move(*model), ModelTextureSource::beside(path) };
	} catch (const std::exception& e) {
		return std::unexpected(std::format("{} is not a readable model: {}", utf8_from_path(path.filename()), e.what()));
	} catch (...) {
		return std::unexpected(std::format("{} is not a readable model", utf8_from_path(path.filename())));
	}
}

/// The model browser names a file on disk (Folder source) by its absolute path and a map or game model (Map and Game sources) by its
/// Hierarchy path. Reads and parses either; safe on a worker thread. Never throws.
export std::expected<LoadedModel, std::string> load_browser_model(const fs::path& path) {
	if (path.is_absolute()) {
		return load_model_from_disk(path);
	}
	try {
		if (const auto in_pack = parse_pack_path(path); !in_pack && in_pack.error() == bare_pack_path_error) {
			return refuse_bare_pack_path(path);
		}
		auto reader = hierarchy.open_file(path);
		if (!reader.has_value()) {
			return std::unexpected(reader.error());
		}
		auto model = parse_drawable_mdx(reader.value());
		if (!model) {
			return std::unexpected(model.error());
		}
		return LoadedModel { std::move(*model), {} };
	} catch (const std::exception& e) {
		return std::unexpected(std::format("{} is not a readable model: {}", utf8_from_path(path.filename()), e.what()));
	} catch (...) {
		return std::unexpected(std::format("{} is not a readable model", utf8_from_path(path.filename())));
	}
}

/// What a model's thumbnail is stamped with besides its path, so that a changed file is drawn again: the modification time of the file
/// (a relative path lies below `map_directory`), and for an absolute path into an effect pack the pack file's size and modification
/// time. No value when no such file is on disk. Never throws.
export std::optional<std::string> model_file_stamp(const fs::path& model, const fs::path& map_directory) {
	try {
		std::error_code ec;
		if (model.is_absolute()) {
			if (const auto in_pack = resolve_disk_pack_path(model); in_pack && in_pack->has_value()) {
				const fs::path& pack = (*in_pack)->pack;
				const std::uintmax_t size = fs::file_size(pack, ec);
				if (ec) {
					return std::nullopt;
				}
				const auto time = fs::last_write_time(pack, ec);
				if (ec) {
					return std::nullopt;
				}
				return std::format("{}-{}", size, time.time_since_epoch().count());
			}
		}
		const fs::path on_disk = map_directory / model; // an absolute path stays as it is
		if (!fs::is_regular_file(on_disk, ec)) {
			return std::nullopt;
		}
		return std::to_string(fs::last_write_time(on_disk, ec).time_since_epoch().count());
	} catch (...) {
		return std::nullopt;
	}
}

/// Only the models the old Browse Models window listed for a map: `.mdx` files that are not portraits (see is_model_file).
export void keep_map_models(ModelFolderScan& scan) {
	std::erase_if(scan.models, [](const ModelEntry& model) { return !is_model_file(model.path); });
}
