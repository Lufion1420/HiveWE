export module ModelFolder;

import std;
import BinaryReader;
import Hierarchy;
import MDX;
import ModelCatalog;
import Utilities;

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

/// Walks `root`. `cancel` stops the walk early, `found` counts the models seen so far (for a progress line). Never throws.
export ModelFolderScan scan_model_folder(const fs::path& root, const std::atomic<bool>* cancel = nullptr, std::atomic<std::size_t>* found = nullptr) {
	ModelFolderScan scan;
	try {
		std::vector<std::pair<std::string, fs::path>> folders;
		std::vector<std::pair<std::string, fs::path>> models;

		std::error_code ec;
		auto it = fs::recursive_directory_iterator(root, fs::directory_options::skip_permission_denied, ec);
		for (; !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
			if (cancel && cancel->load()) {
				scan.error = "cancelled";
				return scan;
			}
			std::error_code entry_error;
			const bool folder = it->is_directory(entry_error);
			if (!folder && !(it->is_regular_file(entry_error) && is_folder_model(it->path()))) {
				continue;
			}
			fs::path relative = it->path().lexically_relative(root);
			std::string key = model_catalog_key(utf8_from_path(relative));
			(folder ? folders : models).emplace_back(std::move(key), std::move(relative));
			if (!folder && found) {
				++*found;
			}
		}
		if (ec) {
			scan.error = ec.message();
		}

		std::ranges::sort(folders);
		std::ranges::sort(models);
		for (auto& [key, path] : folders) {
			scan.folders.push_back(std::move(path));
		}
		for (auto& [key, path] : models) {
			scan.models.push_back(ModelEntry { std::move(path), ModelCategory::Map });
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
		fs::path folder = model.path.parent_path();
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
		const fs::path parent = models[i].path.parent_path();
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
/// a wrong magic number) and a model the renderers cannot draw safely (MDX::render_problem). Throws what the reader throws.
export std::expected<std::shared_ptr<mdx::MDX>, std::string> parse_drawable_mdx(BinaryReader& reader) {
	if (reader.buffer.size() < 4 || std::memcmp(reader.buffer.data(), "MDLX", 4) != 0) {
		return std::unexpected("This is not an MDX file.");
	}
	auto model = std::make_shared<mdx::MDX>(reader);
	if (const auto problem = model->render_problem()) {
		return std::unexpected("The model is damaged: " + *problem + ".");
	}
	return model;
}

/// Reads and parses a `.mdx` or `.mdl` file from disk (not through the Hierarchy). A model that cannot be drawn safely is an error.
export std::expected<std::shared_ptr<mdx::MDX>, std::string> load_model_from_disk(const fs::path& path) {
	const std::string extension = model_catalog_key(utf8_from_path(path.extension()));
	try {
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
	} catch (const std::exception& e) {
		return std::unexpected(std::format("{} is not a readable model: {}", utf8_from_path(path.filename()), e.what()));
	} catch (...) {
		return std::unexpected(std::format("{} is not a readable model", utf8_from_path(path.filename())));
	}
}

/// The model browser names a file on disk (Folder source) by its absolute path and a map or game model (Map and Game sources) by its
/// Hierarchy path. Reads and parses either; safe on a worker thread. Never throws.
export std::expected<std::shared_ptr<mdx::MDX>, std::string> load_browser_model(const fs::path& path) {
	if (path.is_absolute()) {
		return load_model_from_disk(path);
	}
	try {
		auto reader = hierarchy.open_file(path);
		if (!reader.has_value()) {
			return std::unexpected(reader.error());
		}
		return parse_drawable_mdx(reader.value());
	} catch (const std::exception& e) {
		return std::unexpected(std::format("{} is not a readable model: {}", utf8_from_path(path.filename()), e.what()));
	} catch (...) {
		return std::unexpected(std::format("{} is not a readable model", utf8_from_path(path.filename())));
	}
}

/// Only the models the old Browse Models window listed for a map: `.mdx` files that are not portraits (see is_model_file).
export void keep_map_models(ModelFolderScan& scan) {
	std::erase_if(scan.models, [](const ModelEntry& model) { return !is_model_file(model.path); });
}
