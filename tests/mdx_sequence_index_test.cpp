#include <cstdint>
#include <string>
#include <utility>
#include <vector>
#include <doctest/doctest.h>

import MDX;
import BinaryReader;
import BinaryWriter;

namespace {
	/// A model whose file order differs from start frame order, which MDX::validate sorts by.
	mdx::MDX unsorted_model() {
		mdx::MDX model;
		model.sequences = {
			mdx::Sequence { .name = "Stand", .start_frame = 2000, .end_frame = 3000 },
			mdx::Sequence { .name = "Death", .start_frame = 4000, .end_frame = 5000 },
			mdx::Sequence { .name = "Attack", .start_frame = 0, .end_frame = 1000 },
		};
		return model;
	}

	std::vector<std::pair<std::string, uint32_t>> indices(const mdx::MDX& model) {
		std::vector<std::pair<std::string, uint32_t>> result;
		for (const auto& sequence : model.sequences) {
			result.emplace_back(sequence.name.c_str(), sequence.file_index);
		}
		return result;
	}

	/// The SEQS chunk's tag, size and entries (132 bytes each).
	std::string sequence_chunk(const auto& bytes) {
		const std::string text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
		const auto start = text.find("SEQS");
		REQUIRE(start != std::string::npos);
		return text.substr(start, 8 + 3 * 132);
	}
} // namespace

TEST_CASE("MDX sequences keep their file index when load reorders them") {
	auto bytes = unsorted_model().to_mdx(800).buffer;
	BinaryReader reader(bytes);
	const mdx::MDX loaded(reader);

	REQUIRE(loaded.sequences.size() == 3);
	CHECK(indices(loaded) == std::vector<std::pair<std::string, uint32_t>> { { "Attack", 2 }, { "Stand", 0 }, { "Death", 1 } });
}

TEST_CASE("saving an MDX keeps the file order of its sequences") {
	// Sorted by start frame as well as not, with extents set so that load has nothing to fill in.
	for (const bool sorted : { false, true }) {
		auto model = unsorted_model();
		if (sorted) {
			std::swap(model.sequences[0], model.sequences[2]);
			std::swap(model.sequences[1], model.sequences[2]);
		}
		model.extent.maximum = glm::vec3(1.f);
		float size = 1.f;
		for (auto& sequence : model.sequences) {
			sequence.extent.maximum = glm::vec3(size++);
		}
		const auto original = model.to_mdx(800).buffer;

		auto bytes = original;
		BinaryReader reader(bytes);
		const mdx::MDX loaded(reader);
		const auto saved = loaded.to_mdx(800).buffer;
		CHECK(sequence_chunk(saved) == sequence_chunk(original));

		// A second round trip changes no byte at all.
		auto saved_bytes = saved;
		BinaryReader saved_reader(saved_bytes);
		const mdx::MDX reloaded(saved_reader);
		CHECK(indices(reloaded) == indices(loaded));
		CHECK(reloaded.to_mdx(800).buffer == saved);
	}
}

TEST_CASE("saving a loaded MDX as MDL keeps the file order of its sequences") {
	auto bytes = unsorted_model().to_mdx(800).buffer;
	BinaryReader reader(bytes);
	mdx::MDX loaded(reader);

	const auto parsed = mdx::MDX::from_mdl(loaded.to_mdl(800));

	REQUIRE(parsed.has_value());
	CHECK(indices(parsed.value()) == std::vector<std::pair<std::string, uint32_t>> { { "Stand", 0 }, { "Death", 1 }, { "Attack", 2 } });
	// The open model keeps its own order.
	CHECK(indices(loaded) == std::vector<std::pair<std::string, uint32_t>> { { "Attack", 2 }, { "Stand", 0 }, { "Death", 1 } });
}

TEST_CASE("MDL sequences record their file index") {
	auto model = unsorted_model();
	const auto parsed = mdx::MDX::from_mdl(model.to_mdl(800));

	REQUIRE(parsed.has_value());
	CHECK(indices(parsed.value()) == std::vector<std::pair<std::string, uint32_t>> { { "Stand", 0 }, { "Death", 1 }, { "Attack", 2 } });
}
