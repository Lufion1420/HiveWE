module;

#include <tracy/Tracy.hpp>

export module Doodads;

import std;
import std.compat;
import Rects;
import GLThreadPool;
import Terrain;
import Doodad;
import BinaryReader;
import BinaryWriter;
import Hierarchy;
import ResourceManager;
import SkinnedMesh;
import SkeletalModelInstance;
import PathingTexture;
import Utilities;
import Globals;
import MapInfo;
import MapFormatCheck;
import UnorderedMap;
import SLK;
import PathingMap;
import <glm/glm.hpp>;
import <glm/gtc/matrix_transform.hpp>;

namespace fs = std::filesystem;

// So we can make a generic that either accepts Doodad or Doodad*
template<class T>
concept DoodadLike = std::derived_from<std::remove_pointer_t<T>, Doodad>;

const Doodad& as_doodad(const Doodad* t) {
	return *t;
}

const Doodad& as_doodad(const Doodad& t) {
	return t;
}

/// The model file a doodad or destructible loads for one variation, from its `file` and `numvar` fields. Whatever extension `file`
/// carries (object data usually says .mdl), the game's models are .mdx.
export fs::path variation_model_path(fs::path file, const std::string& variations, const int variation) {
	const std::string stem = file.stem().string();
	// The extension is part of the new name: replace_extension would cut a dotted name such as "Fire.v2" at its own dot.
	file.replace_filename(stem + (variations == "1" ? "" : std::to_string(variation)) + ".mdx");
	return file;
}

/// A class for that contains doodad and takes care of loading/saving war3map.doo files
export class Doodads {
	// TODO: this shouldn't be holding these (forever) as the resources will never be released, NOR does it clear cache right now due to object editor usage
	hive::unordered_map<std::string, std::shared_ptr<SkinnedMesh>> id_to_mesh;
	std::mutex mesh_mutex;

	static constexpr int write_version = 8;
	static constexpr int write_subversion = 11;
	static constexpr int write_special_version = 0;

	/// Every id in this file takes up 4 bytes, so a shorter one is padded, as the reader cuts it at the first NUL. A longer one is
	/// refused, as writing it whole would shift the rest of the file and cutting it would name another object. Same as Units::write_id.
	static void write_id(BinaryWriter& writer, const std::string_view id) {
		if (id.size() > 4) {
			throw std::runtime_error(std::format("war3map.doo cannot hold the id {}, which is longer than 4 bytes", id));
		}
		std::array<char, 4> bytes {};
		id.copy(bytes.data(), bytes.size());
		writer.write_string(std::string_view(bytes.data(), bytes.size()));
	}

  public:
	std::vector<SpecialDoodad> special_doodads;
	std::vector<Doodad> doodads;

	/// The version save writes. A file of v12 or up saves as what it was, so its fields survive. Anything older saves as write_version.
	int format_version = write_version;

	bool load(const Terrain& terrain, const MapInfo& info) {
		format_version = write_version;

		BinaryReader reader = hierarchy.map_file_read("war3map.doo").value();

		std::uint32_t version = write_version;
		if (!read_records(reader, terrain.offset, info, doodads, special_doodads, version)) {
			return false;
		}
		format_version = version >= 12 ? static_cast<int>(version) : write_version;

		Doodad::auto_increment = 0;
		for (const Doodad& i : doodads) {
			Doodad::auto_increment = std::max(Doodad::auto_increment, i.creation_number);
		}

		return true;
	}

	/// Parses war3map.doo into the two vectors and touches nothing else. False when the magic number is wrong.
	static bool read_records(
		BinaryReader& reader,
		const glm::vec2 terrain_offset,
		const MapInfo& info,
		std::vector<Doodad>& out_doodads,
		std::vector<SpecialDoodad>& out_special_doodads,
		std::uint32_t& out_version
	) {
		const std::string magic_number = reader.read_string(4);
		if (magic_number != "W3do") {
			std::println("Invalid war3map.doo file: Magic number is not W3do");
			return false;
		}
		const uint32_t version = reader.read<uint32_t>();
		map_format::require_accepted("war3map.doo", map_format::doo_versions, version);
		out_version = version;

		// The new fields exist from v12 on and the unknown int from v13 on. v9 to v11 are refused above.
		const bool has_v12_fields = version >= 12;
		const bool has_v13_fields = version >= 13;

		const uint32_t subversion = reader.read<uint32_t>();
		if (has_v12_fields && subversion != 11) {
			throw std::runtime_error(std::format("war3map.doo version {} has subversion {}, which has not been seen", version, subversion));
		}

		const bool has_skin = info.game_version_major * 100 + info.game_version_minor >= 132;
		if (has_v12_fields && !has_skin) {
			throw std::runtime_error(std::format(
				"war3map.doo version {} is paired with a war3map.w3i game version of {}.{}, which has not been seen",
				version,
				info.game_version_major,
				info.game_version_minor
			));
		}

		out_doodads.resize(
			reader.read_count(42 + (has_skin ? 4 : 0) + (version >= 8 ? 8 : 0) + (has_v12_fields ? 16 : 0) + (has_v13_fields ? 4 : 0))
		);
		for (auto&& i : out_doodads) {
			i.id = reader.read_string(4);
			i.variation = reader.read<uint32_t>();
			const glm::vec3 position = reader.read<glm::vec3>();
			if (!std::isfinite(position.x) || !std::isfinite(position.y)) {
				throw std::runtime_error(std::format("Doodad {} has a position that is not a number", i.id));
			}
			i.position = (position - glm::vec3(terrain_offset, 0)) / 128.f;
			i.angle = reader.read<float>();
			i.scale = reader.read<glm::vec3>();

			if (has_skin) {
				i.skin_id = reader.read_string(4);
			} else {
				i.skin_id = i.id;
			}

			if (has_v12_fields) {
				i.group_id = reader.read<uint32_t>();
			}

			const uint8_t flags = reader.read<uint8_t>();
			i.file_flags = flags;
			i.state = Doodad::state_from_flags(flags);
			i.fixed_z = flags & Doodad::fixed_z_flag;
			i.life = reader.read<uint8_t>();

			if (version >= 8) {
				i.item_table_pointer = reader.read<int32_t>();
				i.item_sets.resize(reader.read_count(4));
				for (auto&& j : i.item_sets) {
					j.items.resize(reader.read_count(8));
					for (auto& [chance, id] : j.items) {
						id = reader.read_string(4);
						chance = reader.read<uint32_t>();
					}
				}
			}

			if (has_v13_fields) {
				i.unknown_v13 = reader.read<int32_t>();
			}

			i.creation_number = reader.read<uint32_t>();

			if (has_v12_fields) {
				i.stored_roll = reader.read<float>();
				i.stored_pitch = reader.read<float>();
				if (!std::isfinite(i.stored_roll) || !std::isfinite(i.stored_pitch)) {
					throw std::runtime_error(std::format("Doodad {} has a roll or pitch that is not a number", i.id));
				}

				i.lights.resize(reader.read_count(36));
				for (auto& light : i.lights) {
					light.index = reader.read<uint32_t>();
					light.is_shadow_casting = reader.read<uint32_t>();
					light.color = reader.read<std::array<uint8_t, 4>>();
					light.intensity = reader.read<float>();
					light.shadow_start = reader.read<float>();
					light.shadow_end = reader.read<float>();
					light.quadratic_falloff = reader.read<float>();
					light.linear_falloff = reader.read<float>();
					light.damping = reader.read<float>();
				}
			}
		}

		// Terrain Doodads
		const uint32_t special_format_version = reader.read<uint32_t>();
		if (has_v12_fields && special_format_version != 0) {
			throw std::runtime_error(std::format(
				"war3map.doo version {} has special doodad version {}, which has not been seen",
				version,
				special_format_version
			));
		}

		out_special_doodads.resize(reader.read_count(16));
		for (auto&& i : out_special_doodads) {
			i.id = reader.read_string(4);
			i.variation = reader.read<uint32_t>();
			i.position = glm::ivec3(reader.read<glm::ivec2>(), 0);
			i.old_position = i.position;
		}

		if (has_v12_fields && reader.remaining() != 0) {
			throw std::runtime_error(
				std::format("war3map.doo version {} has leftover bytes after its last special doodad: {}", version, reader.remaining())
			);
		}

		return true;
	}

	void save(const Terrain& terrain) const {
		BinaryWriter writer;
		writer.write_string("W3do");
		writer.write<uint32_t>(format_version);
		writer.write<uint32_t>(write_subversion);

		const bool has_v12_fields = format_version >= 12;
		const bool has_v13_fields = format_version >= 13;

		writer.write<uint32_t>(doodads.size());
		for (auto&& i : doodads) {
			write_id(writer, i.id);
			writer.write<uint32_t>(i.variation);
			writer.write<glm::vec3>(i.final_position(terrain) * 128.f + glm::vec3(terrain.offset, 0));
			writer.write<float>(i.angle);
			writer.write<glm::vec3>(i.scale);

			write_id(writer, i.skin_id);

			if (has_v12_fields) {
				writer.write<uint32_t>(i.group_id);
			}

			writer.write<uint8_t>(i.flags());
			writer.write<uint8_t>(i.life);

			writer.write<int32_t>(i.item_table_pointer);
			writer.write<uint32_t>(i.item_sets.size());
			for (auto&& j : i.item_sets) {
				writer.write<uint32_t>(j.items.size());
				for (const auto& [chance, id] : j.items) {
					write_id(writer, id);
					writer.write<uint32_t>(chance);
				}
			}

			if (has_v13_fields) {
				writer.write<int32_t>(i.unknown_v13);
			}

			writer.write<uint32_t>(i.creation_number);

			if (has_v12_fields) {
				writer.write<float>(i.stored_roll);
				writer.write<float>(i.stored_pitch);
				writer.write<uint32_t>(i.lights.size());
				for (const auto& light : i.lights) {
					writer.write<uint32_t>(light.index);
					writer.write<uint32_t>(light.is_shadow_casting);
					writer.write<std::array<uint8_t, 4>>(light.color);
					writer.write<float>(light.intensity);
					writer.write<float>(light.shadow_start);
					writer.write<float>(light.shadow_end);
					writer.write<float>(light.quadratic_falloff);
					writer.write<float>(light.linear_falloff);
					writer.write<float>(light.damping);
				}
			}
		}

		writer.write<uint32_t>(write_special_version);

		writer.write<uint32_t>(special_doodads.size());
		for (auto&& i : special_doodads) {
			write_id(writer, i.id);
			writer.write<uint32_t>(i.variation);
			writer.write<glm::ivec2>(glm::ivec2(i.old_position.x, i.old_position.y));
		}

		hierarchy.map_file_write("war3map.doo", writer.buffer);
	}

	void create(Terrain& terrain, PathingMap& pathing_map) {
		ZoneScoped("Creating Doodads");
		// Phase 1: Pre-load unique meshes to avoid thread pool starvation.
		// Without this, multiple threads block on shared_future::get() inside ResourceManager
		// while only 1 thread actually constructs the shared mesh.
		{
			std::unordered_set<std::string> seen;
			std::vector<std::future<void>> mesh_futures;

			for (const auto& i : doodads) {
				std::string key = i.id + std::to_string(i.variation);
				if (seen.insert(key).second) {
					std::string id = i.id;
					int variation = i.variation;
					mesh_futures.push_back(gl_thread_pool.submit([this, id, variation] {
						get_mesh(id, variation);
					}));
				}
			}
			for (const auto& i : special_doodads) {
				std::string key = i.id + std::to_string(i.variation);
				if (seen.insert(key).second) {
					std::string id = i.id;
					int variation = i.variation;
					mesh_futures.push_back(gl_thread_pool.submit([this, id, variation] {
						get_mesh(id, variation);
					}));
				}
			}

			wait_for_all(mesh_futures);
		}

		// Phase 2: Init doodads. All meshes are now cached in id_to_mesh,
		// so get_mesh() returns immediately without blocking in ResourceManager.
		std::vector<std::future<void>> futures;
		futures.reserve(doodads.size() + special_doodads.size());

		for (auto& i : doodads) {
			futures.push_back(gl_thread_pool.submit([&] {
				i.init(i.id, get_mesh(i.id, i.variation), terrain);
			}));
		}
		for (auto& i : special_doodads) {
			futures.push_back(gl_thread_pool.submit([&] {
				i.init(i.id, get_mesh(i.id, i.variation), terrain);
			}));
		}

		wait_for_all(futures);

		// Blit doodad pathing
		for (const auto& i : doodads) {
			if (!i.pathing) {
				continue;
			}

			pathing_map.blit_pathing_texture(i.position, glm::degrees(i.angle) + 90, i.pathing);
		}
		pathing_map.upload_dynamic_pathing();

		// Update terrain exists
		update_special_doodad_pathing(TerrainRect(0, 0, terrain.width, terrain.height), terrain);
	}

	// Will assign a creation number
	Doodad& add_doodad(std::string id, const int variation, const glm::vec3 position, const Terrain& terrain) {
		Doodad doodad;
		doodad.skin_id = id;
		doodad.id = std::move(id);
		doodad.variation = variation;
		doodad.mesh = get_mesh(doodad.id, variation);
		doodad.position = position;
		doodad.scale = {1, 1, 1};
		doodad.angle = 0;
		doodad.creation_number = ++Doodad::auto_increment;
		doodad.skeleton = SkeletalModelInstance(doodad.mesh->mdx);

		const bool is_doodad = doodads_slk.row_headers.contains(id);
		const slk::SLK& slk = is_doodad ? doodads_slk : destructibles_slk;
		const std::string_view pathing_texture_path = slk.data<std::string_view>("pathtex", id);

		// TODO: call Doodad::init() instead?
		if (!pathing_texture_path.empty()) {
			if (auto result = resource_manager.load<PathingTexture>(pathing_texture_path)) {
				doodad.pathing = *result;
			} else {
				std::println("Error loading pathing texture for doodad with ID: {} ({})", id, result.error());
			}
		}

		doodad.update(terrain);

		doodads.push_back(doodad);
		return doodads.back();
	}

	// You will have to manually set a creation number and valid skin ID
	Doodad& add_doodad(const Doodad& doodad) {
		doodads.push_back(doodad);
		return doodads.back();
	}

	void remove_doodad(Doodad* doodad) {
		const auto iterator = doodads.begin() + std::distance(doodads.data(), doodad);
		doodads.erase(iterator);
	}

	void remove_special_doodad(SpecialDoodad* doodad) {
		const auto iterator = special_doodads.begin() + std::distance(special_doodads.data(), doodad);
		special_doodads.erase(iterator);
	}

	void remove_doodads(const std::unordered_set<Doodad*>& list) {
		std::erase_if(doodads, [&](Doodad& doodad) {
			return list.contains(&doodad);
		});
	}

	void remove_special_doodads(const std::unordered_set<SpecialDoodad*>& list) {
		std::erase_if(special_doodads, [&](SpecialDoodad& doodad) {
			return list.contains(&doodad);
		});
	}

	std::vector<Doodad*> query_area(const TerrainRectF& area) {
		std::vector<Doodad*> result;

		for (auto&& i : doodads) {
			if (area.contains(i.position.x, i.position.y)) {
				result.push_back(&i);
			}
		}
		return result;
	}

	/// Returns an AABB in pathing map tiles (4x4 per whole tile) surrounding the doodads accounting for their pathing maps
	template<class Container>
		requires DoodadLike<typename Container::value_type>
	PathingRect get_pathing_bounding_box(const Container& doodads) const {
		PathingRect pathing_area;
		for (const auto& i : doodads) {
			pathing_area |= as_doodad(i).get_pathing_bounding_box();
		}
		return pathing_area;
	}

	template<class Container>
		requires DoodadLike<typename Container::value_type>
	void update_doodad_pathing(const Container& doodads, PathingMap& pathing_map) {
		const PathingRect update_pathing_area = get_pathing_bounding_box(doodads);
		update_doodad_pathing(update_pathing_area, pathing_map);
	}

	/// The input area should be in pathing map tiles.
	void update_doodad_pathing(const PathingRect& area, PathingMap& pathing_map) {
		pathing_map.dynamic_clear_area(area);

		const TerrainRectF doodad_area = area.to_terrain_f();
		// Arbitrarily extend it to find doodads that blit into the space we just cleared
		// Will break if there is a doodad with a pathing map bigger than this
		const TerrainRectF new_area = doodad_area.adjusted(-8, -8, 8, 8);
		const auto doodads_to_blit = query_area(new_area);
		for (const auto& i : doodads_to_blit) {
			if (!i->pathing) {
				continue;
			}
			pathing_map.blit_pathing_texture(i->position, glm::degrees(i->angle) + 90, i->pathing);
		}
		pathing_map.upload_dynamic_pathing();
	}

	/// The input area should be in whole tile fractions (of 128 WC3 units).
	void update_special_doodad_pathing(const TerrainRectF& area, Terrain& terrain) const {
		TerrainRectF new_area = area.adjusted(-6.f, -6.f, 6.f, 6.f);
		new_area = new_area.intersected({0, 0, static_cast<float>(terrain.width), static_cast<float>(terrain.height)});

		for (int i = new_area.left(); i < new_area.right(); i++) {
			for (int j = new_area.top(); j < new_area.bottom(); j++) {
				terrain.corner_special_doodad[terrain.ci(i, j)] = 0;
			}
		}

		new_area = area.adjusted(-6, -6, 6, 6);

		for (const auto& i : special_doodads) {
			if (!new_area.contains(i.position.x, i.position.y)) {
				continue;
			}

			if (!i.pathing) {
				continue;
			}

			for (int j = 0; j < i.pathing->width / 4; j++) {
				for (int k = 0; k < i.pathing->height / 4; k++) {
					const int x = i.position.x - i.pathing->width / 8.f + j;
					const int y = i.position.y - i.pathing->height / 8.f + k;

					if (x < 0 || y < 0 || x >= terrain.width || y >= terrain.height) {
						continue;
					}

					terrain.corner_special_doodad[terrain.ci(x, y)] = 1;
				}
			}
		}

		terrain.update_ground_exists(area.to_terrain_rect());
	}

	void process_doodad_field_change(const std::string& id, const std::string& field, const Terrain& terrain) {
		context->makeCurrent();

		if (field == "file" || field == "numvar") {
			// id_to_mesh requires a variation too so we will just have to check a bunch of them
			// ToDo just use the numvar field from the SLKs
			for (int i = 0; i < 20; i++) {
				std::lock_guard lock(mesh_mutex);
				id_to_mesh.erase(id + std::to_string(i));
			}
			for (auto& i : doodads) {
				if (i.id == id) {
					i.mesh = get_mesh(id, i.variation);
					i.skeleton = SkeletalModelInstance(i.mesh->mdx);
					i.update(terrain);
				}
			}
		}

		if (field == "maxroll" || field == "maxpitch" || field.starts_with("vert")) {
			for (auto& i : doodads) {
				if (i.id == id) {
					i.update(terrain);
				}
			}
		}

		if (field == "pathtex") {
			const std::string_view pathing_texture_path = doodads_slk.data<std::string_view>("pathtex", id);

			if (auto result = resource_manager.load<PathingTexture>(pathing_texture_path)) {
				for (auto& i : doodads) {
					if (i.id == id) {
						i.pathing = *result;
					}
				}
			} else {
				return;
			}
		}
	}

	void process_destructible_field_change(const std::string& id, const std::string& field, const Terrain& terrain) {
		context->makeCurrent();

		if (field == "file" || field == "numvar") {
			// id_to_mesh requires a variation too so we will just have to check a bunch of them
			// ToDo just use the numvar field from the SLKs
			for (int i = 0; i < 20; i++) {
				std::lock_guard lock(mesh_mutex);
				id_to_mesh.erase(id + std::to_string(i));
			}
			for (auto& i : doodads) {
				if (i.id == id) {
					i.mesh = get_mesh(id, i.variation);
					i.skeleton = SkeletalModelInstance(i.mesh->mdx);
					i.update(terrain);
					i.skeleton.update(0.016f);
				}
			}
		}

		if (field == "maxroll" || field == "maxpitch" || field.starts_with("color")) {
			for (auto& i : doodads) {
				if (i.id == id) {
					i.update(terrain);
				}
			}
		}

		if (field == "pathtex") {
			const std::string_view pathing_texture_path = destructibles_slk.data<std::string_view>("pathtex", id);

			if (auto result = resource_manager.load<PathingTexture>(pathing_texture_path)) {
				for (auto& i : doodads) {
					if (i.id == id) {
						i.pathing = *result;
					}
				}
			} else {
				return;
			}
		}
	}

	std::shared_ptr<SkinnedMesh> get_mesh(std::string id, const int variation) {
		std::string full_id = id + std::to_string(variation);
		{
			std::lock_guard lock(mesh_mutex);
			if (const auto found = id_to_mesh.find(full_id); found != id_to_mesh.end()) {
				return found->second;
			}
		}

		fs::path mesh_path;
		std::string variations;
		std::string replaceable_id;
		fs::path texture_name;

		if (doodads_slk.row_headers.contains(id)) {
			// Is doodad
			mesh_path = doodads_slk.data("file", id);
			variations = doodads_slk.data("numvar", id);
		} else {
			mesh_path = destructibles_slk.data("file", id);
			variations = destructibles_slk.data("numvar", id);

			replaceable_id = destructibles_slk.data("texid", id);
			texture_name = destructibles_slk.data("texfile", id);
			texture_name.replace_extension("");
		}

		const std::string stem = mesh_path.stem().string();
		mesh_path = variation_model_path(mesh_path, variations, variation);

		if (doodads_slk.row_headers.contains(id)) {
			// Use base model when variation doesn't exist, only for doodads (WE/game behaviour)
			if (!hierarchy.file_exists(mesh_path)) {
				mesh_path.remove_filename() /= stem + ".mdx";
			}
		}

		mesh_path = fs::path(string_replaced(mesh_path.string(), "\\", "/"));

		std::expected<std::shared_ptr<SkinnedMesh>, std::string> result;
		if (is_number(replaceable_id) && texture_name != "_") {
			result = resource_manager.load<SkinnedMesh>(
				mesh_path,
				texture_name.string(),
				std::make_optional(std::make_pair(std::stoi(replaceable_id), texture_name.replace_extension("").string()))
			);
		} else {
			result = resource_manager.load<SkinnedMesh>(mesh_path, "", std::nullopt);
		}

		if (!result) {
			std::println("Invalid model file for {} with file path: {} ({})", id, mesh_path.string(), result.error());
			result = resource_manager.load<SkinnedMesh>("Objects/Invalidmodel/Invalidmodel.mdx", "", std::nullopt);
		}

		auto mesh = result.value();
		{
			std::lock_guard lock(mesh_mutex);
			id_to_mesh.emplace(full_id, mesh);
		}
		return mesh;
	}
};
