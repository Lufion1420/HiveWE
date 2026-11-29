export module ObjectIds;

import std;
import SLK;
import Utilities;

namespace {
	/// A letter and three digits, as custom object ids usually are (h000).
	bool is_sequential_custom_id(const std::string_view id) {
		return id.size() == 4 && std::isalpha(static_cast<unsigned char>(id[0])) && std::isdigit(static_cast<unsigned char>(id[1]))
			&& std::isdigit(static_cast<unsigned char>(id[2])) && std::isdigit(static_cast<unsigned char>(id[3]));
	}
}

/// The id suggested for a new custom object in `slk`: the first free letter-and-number id. The letter is that of `source_id` when it is
/// such an id, else that of the lowest custom id in the table, else the first character of `source_id`, else A. Numbers used in
/// `also_used` are skipped too. Empty when all thousand are taken.
export std::string next_sequential_custom_id(
	const slk::SLK& slk,
	const std::optional<std::string_view> source_id = std::nullopt,
	const slk::SLK* also_used = nullptr
) {
	char prefix = 0;
	if (source_id && is_sequential_custom_id(*source_id)) {
		prefix = static_cast<char>((*source_id)[0]);
	}

	if (!prefix) {
		std::string best_custom_id;
		for (const auto& [id, values] : slk.shadow_data) {
			if (!values.contains("oldid") || !is_sequential_custom_id(id)) {
				continue;
			}

			if (best_custom_id.empty() || id < best_custom_id) {
				best_custom_id = id;
			}
		}

		if (!best_custom_id.empty()) {
			prefix = best_custom_id.front();
		}
	}

	if (!prefix && source_id && !source_id->empty()) {
		prefix = static_cast<char>((*source_id)[0]);
	}

	if (!prefix) {
		prefix = 'A';
	}

	std::array<bool, 1000> used {};
	for (const slk::SLK* table : { &slk, also_used }) {
		if (!table) {
			continue;
		}
		for (const auto& [id, index] : table->row_headers) {
			if (!is_sequential_custom_id(id) || id.front() != prefix) {
				continue;
			}

			used[std::stoi(id.substr(1))] = true;
		}
	}

	for (int number = 0; number < static_cast<int>(used.size()); ++number) {
		if (!used[number]) {
			return std::format("{}{:03d}", prefix, number);
		}
	}

	return {};
}

/// Whether `id` may become a new doodad or destructible: 4 ASCII letters or digits that neither table knows. Placed doodads and
/// destructibles share war3map.doo, so an id in both tables would stand for only one of them.
export bool id_free_for_doodads(const std::string_view id, const slk::SLK& doodads, const slk::SLK& destructibles) {
	if (!is_valid_object_id(id)) {
		return false;
	}
	return std::ranges::none_of(std::array { &doodads, &destructibles }, [&](const slk::SLK* table) {
		// Edits can be left for an id without a row; a new object would take them over.
		return table->row_headers.contains(id) || table->base_data.contains(id) || table->shadow_data.contains(id)
			|| table->raw_modifications.contains(id);
	});
}
