#define DOCTEST_CONFIG_USE_STD_HEADERS
#include <string>
#include <doctest/doctest.h>

import std;
import MDX;
import ModelFolder;
import LayerAnimation;
import BinaryReader;
import BinaryWriter;
import <glm/glm.hpp>;

// The TXAN chunk (texture animations). An entry is its inclusive size followed by its tracks, so an entry without keys is 4 bytes
// long and must be read even when it is the last one of the chunk.

namespace {
	using Bytes = decltype(BinaryWriter::buffer);
	// mdx::TextureAnimation is not exported by the MDX module; its type is reachable through the member.
	using TextureAnimation = decltype(mdx::MDX::texture_animations)::value_type;

	mdx::MDX parse(const Bytes& bytes) {
		BinaryReader reader(bytes);
		return mdx::MDX(reader);
	}

	TextureAnimation scrolling(const float x) {
		TextureAnimation animation;
		animation.KTAT.interpolation_type = mdx::InterpolationType::linear;
		animation.KTAT.tracks.push_back({ 0, glm::vec3(x, 0.f, 0.f), {}, {} });
		animation.KTAT.tracks.push_back({ 100, glm::vec3(x, 1.f, 0.f), {}, {} });
		return animation;
	}

	/// One material whose layer uses texture animation 1, which has no keys. Animation 0 has two KTAT keys.
	mdx::MDX trackless_last_model() {
		mdx::MDX model {};
		model.textures.push_back(mdx::Texture { .replaceable_id = 0, .file_name = "Textures\\white.blp", .flags = 0 });
		mdx::Layer layer {};
		layer.texture_animation_id = 1;
		layer.alpha = 1.f;
		mdx::LayerTexture slot {};
		layer.textures.push_back(slot);
		mdx::Material material {};
		material.layers.push_back(layer);
		model.materials.push_back(material);
		model.texture_animations.push_back(scrolling(0.5f));
		model.texture_animations.emplace_back();
		return model;
	}

	void check_first_animation(const mdx::MDX& model) {
		const auto& ktat = model.texture_animations[0].KTAT;
		REQUIRE_EQ(ktat.tracks.size(), 2);
		CHECK_EQ(ktat.tracks[0].frame, 0);
		CHECK(ktat.tracks[0].value == glm::vec3(0.5f, 0.f, 0.f));
		CHECK_EQ(ktat.tracks[1].frame, 100);
		CHECK(ktat.tracks[1].value == glm::vec3(0.5f, 1.f, 0.f));
	}

	void check_empty(const TextureAnimation& animation) {
		CHECK(animation.KTAT.tracks.empty());
		CHECK(animation.KTAR.tracks.empty());
		CHECK(animation.KTAS.tracks.empty());
	}

	// Hand-built bytes (mdx::TrackTag is not exported)

	void put_u32(Bytes& out, const std::uint32_t value) {
		for (int i = 0; i < 4; i++) {
			out.push_back(static_cast<std::uint8_t>(value >> (8 * i)));
		}
	}

	void put_tag(Bytes& out, const std::string_view tag) {
		out.insert(out.end(), tag.begin(), tag.end());
	}

	void put_bytes(Bytes& out, const Bytes& bytes) {
		out.insert(out.end(), bytes.begin(), bytes.end());
	}

	/// A linear track without a global sequence: `claimed` keys in the header, `written` keys of a frame and three floats.
	Bytes vec3_track(const std::string_view tag, const std::uint32_t claimed, const std::uint32_t written) {
		Bytes out;
		put_tag(out, tag);
		put_u32(out, claimed);
		put_u32(out, 1);
		put_u32(out, 0xFFFFFFFF);
		for (std::uint32_t i = 0; i < written; i++) {
			put_u32(out, 10 * i);
			for (int j = 0; j < 3; j++) {
				put_u32(out, std::bit_cast<std::uint32_t>(1.5f));
			}
		}
		return out;
	}

	/// An entry whose inclusive size fits `tracks`.
	Bytes entry(const Bytes& tracks = {}) {
		Bytes out;
		put_u32(out, static_cast<std::uint32_t>(4 + tracks.size()));
		put_bytes(out, tracks);
		return out;
	}

	Bytes header() {
		Bytes out;
		put_tag(out, "MDLX");
		put_tag(out, "VERS");
		put_u32(out, 4);
		put_u32(out, 800);
		return out;
	}

	void put_chunk(Bytes& out, const std::string_view tag, const Bytes& body) {
		put_tag(out, tag);
		put_u32(out, static_cast<std::uint32_t>(body.size()));
		put_bytes(out, body);
	}

	/// Global sequences 111 and 222: a known chunk to place after TXAN.
	void put_glbs(Bytes& out) {
		Bytes body;
		put_u32(body, 111);
		put_u32(body, 222);
		put_chunk(out, "GLBS", body);
	}

	void check_glbs(const mdx::MDX& model) {
		REQUIRE_EQ(model.global_sequences.size(), 2);
		CHECK_EQ(model.global_sequences[0], 111);
		CHECK_EQ(model.global_sequences[1], 222);
	}

	/// MDLX + VERS + TXAN(body) + GLBS
	Bytes txan_then_glbs(const Bytes& body) {
		Bytes out = header();
		put_chunk(out, "TXAN", body);
		put_glbs(out);
		return out;
	}

	std::uint32_t u32_at(const Bytes& bytes, const std::size_t position) {
		std::uint32_t value;
		std::memcpy(&value, bytes.data() + position, 4);
		return value;
	}

	/// Offset of a top-level chunk tag, walking tags and sizes after MDLX.
	std::optional<std::size_t> find_chunk(const Bytes& bytes, const std::string_view tag) {
		std::size_t position = 4;
		while (position + 8 <= bytes.size()) {
			if (std::memcmp(bytes.data() + position, tag.data(), 4) == 0) {
				return position;
			}
			position += 8 + static_cast<std::size_t>(u32_at(bytes, position + 4));
		}
		return std::nullopt;
	}
} // namespace

TEST_CASE("MDX TXAN: a trackless last texture animation survives write and read") {
	for (const std::uint32_t version : { 800u, 1200u }) {
		INFO(version);
		// Taken from a loaded model: loading adds a bone, a sequence and pivots to a bare one
		const Bytes bytes = parse(trackless_last_model().to_mdx(version).buffer).to_mdx(version).buffer;
		mdx::MDX loaded;
		REQUIRE_NOTHROW(loaded = parse(bytes));
		REQUIRE_EQ(loaded.texture_animations.size(), 2);
		check_first_animation(loaded);
		check_empty(loaded.texture_animations[1]);
		REQUIRE_EQ(loaded.materials.size(), 1);
		CHECK_EQ(loaded.materials[0].layers[0].texture_animation_id, 1);
		CHECK(loaded.to_mdx(version).buffer == bytes);
	}
}

TEST_CASE("MDX TXAN: the chunk after a trackless last texture animation is read from its start") {
	for (const std::uint32_t version : { 800u, 1200u }) {
		INFO(version);
		mdx::MDX model = trackless_last_model();
		model.gliders = { 3, 7 };
		const Bytes bytes = model.to_mdx(version).buffer;
		mdx::MDX loaded;
		REQUIRE_NOTHROW(loaded = parse(bytes));
		CHECK_EQ(loaded.texture_animations.size(), 2);
		CHECK(loaded.gliders == std::vector<std::uint32_t> { 3, 7 });
	}
}

TEST_CASE("MDX TXAN: a chunk of only trackless texture animations is read whole") {
	for (const std::uint32_t version : { 800u, 1200u }) {
		INFO(version);
		mdx::MDX model {};
		model.texture_animations.resize(3);
		const Bytes bytes = model.to_mdx(version).buffer;
		mdx::MDX loaded;
		REQUIRE_NOTHROW(loaded = parse(bytes));
		REQUIRE_EQ(loaded.texture_animations.size(), 3);
		for (const auto& animation : loaded.texture_animations) {
			check_empty(animation);
		}
	}
}

TEST_CASE("MDX TXAN: hand-built chunk before another chunk with a trackless last entry") {
	Bytes body = entry(vec3_track("KTAT", 1, 1));
	put_bytes(body, entry());
	mdx::MDX model;
	REQUIRE_NOTHROW(model = parse(txan_then_glbs(body)));
	REQUIRE_EQ(model.texture_animations.size(), 2);
	CHECK_EQ(model.texture_animations[0].KTAT.tracks.size(), 1);
	check_empty(model.texture_animations[1]);
	check_glbs(model);
}

TEST_CASE("MDX TXAN: an empty chunk gives no texture animations and the next chunk is read") {
	mdx::MDX model;
	REQUIRE_NOTHROW(model = parse(txan_then_glbs({})));
	CHECK(model.texture_animations.empty());
	check_glbs(model);
}

TEST_CASE("MDX TXAN: a chunk size past the end of the file is refused") {
	Bytes bytes = header();
	put_tag(bytes, "TXAN");
	put_u32(bytes, 8);
	put_bytes(bytes, entry());
	CHECK_THROWS_AS(parse(bytes), std::runtime_error);
}

TEST_CASE("MDX TXAN: an entry size that does not fit its chunk is refused") {
	for (const std::uint32_t size : { 0u, 3u, 8u, 0xFFFFFFFFu }) {
		INFO(size);
		Bytes body;
		put_u32(body, size);
		CHECK_THROWS_AS(parse(txan_then_glbs(body)), std::runtime_error);
	}
	// Two stray bytes after the last entry of the chunk
	Bytes body = entry();
	body.push_back(0);
	body.push_back(0);
	CHECK_THROWS_AS(parse(txan_then_glbs(body)), std::runtime_error);
}

TEST_CASE("MDX TXAN: tracks that do not end at the entry end are refused") {
	{
		// Claims two keys, holds one: the second would be read from the next chunk
		CHECK_THROWS_AS(parse(txan_then_glbs(entry(vec3_track("KTAT", 2, 1)))), std::runtime_error);
	}
	{
		// Two spare bytes: too few for another tag
		Bytes tracks = vec3_track("KTAT", 1, 1);
		tracks.push_back(0);
		tracks.push_back(0);
		CHECK_THROWS_AS(parse(txan_then_glbs(entry(tracks))), std::runtime_error);
	}
}

TEST_CASE("MDX TXAN: a huge key count is refused before any key is read") {
	const Bytes bytes = txan_then_glbs(entry(vec3_track("KTAT", 0xFFFFFFFF, 1)));
	BinaryReader reader(bytes);
	CHECK_THROWS_AS(mdx::MDX { reader }, std::out_of_range);
	// header 16, chunk tag and size 8, entry size 4, track tag 4, count 4
	CHECK_EQ(reader.position, 36);
}

TEST_CASE("MDX TXAN: an unknown track tag skips the rest of its entry and keeps the model") {
	Bytes tracks = vec3_track("KTAS", 1, 1);
	put_bytes(tracks, vec3_track("KZZZ", 1, 1));
	put_bytes(tracks, vec3_track("KTAT", 1, 1));
	Bytes body = entry(tracks);
	put_bytes(body, entry(vec3_track("KTAT", 2, 2)));

	mdx::MDX model;
	REQUIRE_NOTHROW(model = parse(txan_then_glbs(body)));
	REQUIRE_EQ(model.texture_animations.size(), 2);
	CHECK_EQ(model.texture_animations[0].KTAS.tracks.size(), 1);
	// What follows the unknown tag has no known position, so it is not read
	CHECK(model.texture_animations[0].KTAT.tracks.empty());
	CHECK_EQ(model.texture_animations[1].KTAT.tracks.size(), 2);
	check_glbs(model);
}

TEST_CASE("MDX TXAN: every cut of a file ending in TXAN is refused without hanging") {
	mdx::MDX model = trackless_last_model();
	model.texture_animations.insert(model.texture_animations.begin() + 1, scrolling(0.25f));
	const Bytes bytes = model.to_mdx(800).buffer;
	const auto txan = find_chunk(bytes, "TXAN");
	REQUIRE(txan.has_value());
	REQUIRE_EQ(*txan + 8 + u32_at(bytes, *txan + 4), bytes.size()); // TXAN is the last chunk

	mdx::MDX whole;
	REQUIRE_NOTHROW(whole = parse(bytes));
	CHECK_EQ(whole.texture_animations.size(), 3);

	// Cut right before the tag: a valid file without the chunk
	mdx::MDX without;
	REQUIRE_NOTHROW(without = parse(Bytes(bytes.begin(), bytes.begin() + *txan)));
	CHECK(without.texture_animations.empty());

	std::size_t refused = 0;
	for (std::size_t size = *txan + 1; size < bytes.size(); size++) {
		try {
			parse(Bytes(bytes.begin(), bytes.begin() + size));
		} catch (const std::exception&) {
			refused++;
		}
	}
	CHECK_EQ(refused, bytes.size() - *txan - 1);

	// The sweep above stops at the chunk bound. Here the declared chunk size is lowered with the cut, so the entry checks run.
	const std::size_t body = *txan + 8;
	std::vector<std::size_t> starts; // body offset of every entry, then the body size
	for (std::size_t at = body; at < bytes.size(); at += u32_at(bytes, at)) {
		starts.push_back(at - body);
	}
	starts.push_back(bytes.size() - body);
	REQUIRE_EQ(starts.size(), 4);

	const auto lower = [](Bytes& out, const std::size_t at, const std::size_t value) {
		const std::uint32_t narrow = static_cast<std::uint32_t>(value);
		std::memcpy(out.data() + at, &narrow, 4);
	};

	for (std::size_t length = 0; length < bytes.size() - body; length++) {
		INFO(length);
		Bytes cut(bytes.begin(), bytes.begin() + body + length);
		lower(cut, *txan + 4, length);

		std::size_t entry_index = 0;
		while (starts[entry_index + 1] <= length) {
			entry_index++;
		}
		const std::size_t inside = length - starts[entry_index];
		if (inside == 0) {
			// Whole entries only: a valid file
			mdx::MDX loaded;
			CHECK_NOTHROW(loaded = parse(cut));
			CHECK_EQ(loaded.texture_animations.size(), entry_index);
			continue;
		}
		// The cut entry still claims its full size
		CHECK_THROWS_AS(parse(cut), std::exception);

		// With its size lowered too, the track checks run. Only an entry without any track bytes is valid then.
		if (inside >= 4) {
			lower(cut, body + starts[entry_index], inside);
			if (inside == 4) {
				mdx::MDX loaded;
				CHECK_NOTHROW(loaded = parse(cut));
				CHECK_EQ(loaded.texture_animations.size(), entry_index + 1);
			} else {
				CHECK_THROWS_AS(parse(cut), std::exception);
			}
		}
	}
}

TEST_CASE("MDX TXAN: a layer on a trackless texture animation draws with the identity transform") {
	BinaryReader reader(trackless_last_model().to_mdx(800).buffer);
	std::expected<std::shared_ptr<mdx::MDX>, std::string> parsed;
	REQUIRE_NOTHROW(parsed = parse_drawable_mdx(reader));
	REQUIRE_MESSAGE(parsed.has_value(), parsed.error());
	const mdx::MDX& model = **parsed;
	const mdx::Layer& layer = model.materials[0].layers[0];
	REQUIRE_EQ(layer.texture_animation_id, 1);
	REQUIRE_EQ(model.texture_animations.size(), 2);

	layer_animation::TrackTime time;
	time.has_sequence = true;
	time.sequence_end = 100;
	time.frame = 50;
	CHECK(layer_animation::texture_animation_transform(model, layer.texture_animation_id, time) == layer_animation::UvTransform {});
	// The clock does move animation 0, so the identity above is not from a dead clock
	CHECK_FALSE(layer_animation::texture_animation_transform(model, 0, time) == layer_animation::UvTransform {});
}

// Real-model sweep, skipped unless HIVEWE_MDX_DIR names a folder of extracted .mdx files (no Blizzard assets in the repo).
// The entries are counted by an independent chunk walk and compared with what MDX::load keeps.
TEST_CASE("MDX TXAN: stock models in HIVEWE_MDX_DIR keep every texture animation") {
#pragma warning(suppress : 4996) // getenv: read on a single-threaded test.
	const char* const dir = std::getenv("HIVEWE_MDX_DIR");
	if (dir == nullptr || *dir == '\0') {
		MESSAGE("HIVEWE_MDX_DIR not set, stock MDX texture animation sweep skipped");
		return;
	}

	std::size_t checked = 0;
	std::size_t trackless_last = 0;
	for (const auto& file : std::filesystem::recursive_directory_iterator(dir)) {
		std::wstring extension = file.path().extension().wstring();
		std::ranges::transform(extension, extension.begin(), [](const wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
		if (!file.is_regular_file() || extension != L".mdx") {
			continue;
		}
		const std::u8string name = file.path().filename().u8string();
		const std::string label(name.begin(), name.end());
		INFO(label);
		std::ifstream stream(file.path(), std::ios::binary);
		REQUIRE(stream.is_open());
		const std::vector<char> raw((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
		const Bytes bytes(raw.begin(), raw.end());

		std::size_t entries = 0;
		std::uint32_t last_size = 0;
		bool has_txan = false;
		bool walk_ok = true;
		std::size_t position = 4;
		while (position + 8 <= bytes.size()) {
			const std::size_t body = position + 8;
			const std::size_t size = u32_at(bytes, position + 4);
			if (std::memcmp(bytes.data() + position, "TXAN", 4) == 0) {
				has_txan = true;
				if (size > bytes.size() - body) {
					walk_ok = false;
					break;
				}
				std::size_t at = body;
				while (at < body + size) {
					const std::uint32_t entry_size = at + 4 <= body + size ? u32_at(bytes, at) : 0;
					if (entry_size < 4 || entry_size > body + size - at) {
						walk_ok = false;
						break;
					}
					last_size = entry_size;
					entries++;
					at += entry_size;
				}
			}
			position = body + size;
		}
		if (!has_txan) {
			continue;
		}
		checked++;
		trackless_last += last_size == 4;
		CHECK_MESSAGE(walk_ok, label, ": the TXAN entries do not fill the chunk");

		try {
			const mdx::MDX model = parse(bytes);
			CHECK_MESSAGE(model.texture_animations.size() == entries, label, ": loaded ", model.texture_animations.size(), " of ", entries);
		} catch (const std::exception& e) {
			FAIL_CHECK(label, ": refused: ", e.what());
		}
	}
	std::printf("stock TXAN models checked: %zu, trackless last entries: %zu\n", checked, trackless_last);
	CHECK(checked > 0);
}
