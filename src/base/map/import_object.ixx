export module ImportObject;

import std;
import INI;
import ObjectIds;
import SLK;
import Utilities;

// The new doodad or destructible Import to Map makes for an imported model (Asana 1220970799990460).

export namespace model_import {
	enum class ObjectKind {
		doodad,
		destructible
	};

	/// The base object offered the first time: Sign Post, which has no pathing, and Barrel.
	constexpr std::string_view default_object_base(const ObjectKind kind) {
		return kind == ObjectKind::doodad ? "LOsp" : "LTbr";
	}

	struct NewObject {
		ObjectKind kind = ObjectKind::doodad;
		std::string id;
		/// The object it is a copy of, apart from new_object_fields.
		std::string base_id;
		/// The imported model, ending .mdx (or .mdl, for a model that was already in the map or the game).
		std::string model_path;
		std::string name;
		/// A key of the WorldEditData section DoodadCategories or DestructibleCategories.
		std::string category;
	};

	/// What the new object does not take from its base, as lowercase column and value.
	std::vector<std::pair<std::string, std::string>> new_object_fields(
		const ObjectKind kind,
		const std::string_view model_path,
		const std::string_view name,
		const std::string_view category
	) {
		std::string file(model_path);
		std::ranges::replace(file, '/', '\\');
		// Object data names models .mdl, as the stock objects do; the game and HiveWE load the .mdx.
		if (to_lowercase_copy(file).ends_with(".mdx")) {
			file.replace(file.size() - 3, 3, "mdl");
		}

		std::vector<std::pair<std::string, std::string>> fields = {
			{ "name", std::string(name) },
			{ "file", std::move(file) },
			// One model, without a variation number behind its name.
			{ "numvar", "1" },
			{ "category", std::string(category) },
			{ "tilesets", "*" },
		};
		if (kind == ObjectKind::destructible) {
			// The base's replaceable texture must not reach the imported model. Both fields: a texture id with an empty file would make
			// HiveWE replace that texture with nothing.
			fields.emplace_back("texid", "0");
			fields.emplace_back("texfile", "");
			// Inferred: a lightweight destructible is drawn in a simpler way that an arbitrary model may not survive.
			fields.emplace_back("lightweight", "0");
		}
		return fields;
	}

	/// Why the object cannot be made, or nothing when it can. `world_edit` is WorldEditData.
	std::expected<void, std::string>
	check_new_object(const NewObject& object, const slk::SLK& doodads, const slk::SLK& destructibles, const ini::INI& world_edit) {
		if (!is_valid_object_id(object.id)) {
			return std::unexpected("the ID must be 4 ASCII letters or digits");
		}
		if (!id_free_for_doodads(object.id, doodads, destructibles)) {
			return std::unexpected("the ID is already used by a doodad or destructible");
		}
		const slk::SLK& table = object.kind == ObjectKind::doodad ? doodads : destructibles;
		if (!table.base_data.contains(object.base_id) || !table.row_headers.contains(object.base_id)) {
			return std::unexpected("there is no base object " + object.base_id);
		}
		const std::string path = to_lowercase_copy(object.model_path);
		if (!path.ends_with(".mdx") && !path.ends_with(".mdl")) {
			return std::unexpected("the object needs the path of a model");
		}
		// The object trees look the category up without a fallback.
		const std::string_view section = object.kind == ObjectKind::doodad ? "DoodadCategories" : "DestructibleCategories";
		if (!world_edit.key_exists(section, object.category)) {
			return std::unexpected("there is no category " + object.category);
		}
		return {};
	}

	/// Adds the object to the table of its kind. `insert_row` has to call the function it is given exactly once: the table model passes
	/// it to addRow, so views see one new row that already has its category. Nothing changes after an error.
	std::expected<void, std::string> create_imported_object(
		const NewObject& object,
		slk::SLK& doodads,
		slk::SLK& destructibles,
		const ini::INI& world_edit,
		const std::function<void(const std::function<void()>&)>& insert_row
	) {
		if (auto checked = check_new_object(object, doodads, destructibles, world_edit); !checked) {
			return checked;
		}
		slk::SLK& table = object.kind == ObjectKind::doodad ? doodads : destructibles;
		auto fields = new_object_fields(object.kind, object.model_path, object.name, object.category);
		insert_row([&] {
			table.copy_row(object.base_id, object.id, true);
			for (auto& [field, value] : fields) {
				table.set_shadow_data(field, object.id, std::move(value));
			}
		});
		return {};
	}
}
