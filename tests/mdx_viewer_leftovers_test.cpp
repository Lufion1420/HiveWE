#define DOCTEST_CONFIG_USE_STD_HEADERS
#include <string>
#include <doctest/doctest.h>

import std;
import BinaryReader;
import BinaryWriter;
import LayerAnimation;
import MDX;
import ModelFolder;
import SkeletalModelInstance;
import <glm/glm.hpp>;
import <glm/gtc/quaternion.hpp>;

// Model viewer leftovers: keys hit exactly, models without sequences, and files without model data.

namespace fs = std::filesystem;

namespace {
	using Bytes = decltype(BinaryWriter::buffer);

	// Hand-built bytes (mdx::TrackTag is not exported)

	void put_u32(Bytes& out, const std::uint32_t value) {
		for (int i = 0; i < 4; i++) {
			out.push_back(static_cast<std::uint8_t>(value >> (8 * i)));
		}
	}

	void put_tag(Bytes& out, const std::string_view tag) {
		out.insert(out.end(), tag.begin(), tag.end());
	}

	/// MDLX + VERS
	Bytes header(const std::uint32_t version = 800) {
		Bytes out;
		put_tag(out, "MDLX");
		put_tag(out, "VERS");
		put_u32(out, 4);
		put_u32(out, version);
		return out;
	}

	std::expected<std::shared_ptr<mdx::MDX>, std::string> parse_viewer(const Bytes& bytes) {
		BinaryReader reader(bytes);
		return parse_drawable_mdx(reader);
	}

	// Exact keys

	constexpr int none = -1;

	template <typename T>
	mdx::TrackHeader<T> track(
		mdx::MDX& model,
		const mdx::InterpolationType type,
		const std::vector<std::pair<int, T>>& keys,
		const int global_sequence = none
	) {
		mdx::TrackHeader<T> header;
		header.id = model.unique_tracks++;
		header.interpolation_type = type;
		header.global_sequence_ID = global_sequence;
		for (const auto& [frame, value] : keys) {
			header.tracks.push_back({ frame, value, value, value });
		}
		return header;
	}

	std::shared_ptr<mdx::MDX> layer_model(
		const mdx::InterpolationType type,
		const std::vector<std::pair<int, float>>& keys,
		const int global_sequence = none
	) {
		auto model = std::make_shared<mdx::MDX>();
		model->sequences.push_back({ "Stand", 0, 300, 0.f, 0, 0.f, 0, {} });
		if (global_sequence != none) {
			model->global_sequences.push_back(300);
		}
		mdx::Layer layer {};
		layer.alpha = 0.5f;
		layer.KMTA = track<float>(*model, type, keys, global_sequence);
		mdx::Material material {};
		material.layers.push_back(layer);
		model->materials.push_back(material);
		return model;
	}

	float layer_alpha_at(SkeletalModelInstance& skeleton, const int frame) {
		skeleton.current_frame = frame;
		skeleton.global_time_ms = frame;
		skeleton.update(0.0, false);
		return skeleton.get_layer_visiblity(skeleton.model->materials[0].layers[0]);
	}

	/// The values of frames 0..300 reached one millisecond at a time.
	std::vector<float> stepped_values(const std::shared_ptr<mdx::MDX>& model) {
		SkeletalModelInstance skeleton(model);
		std::vector<float> values;
		for (int frame = 0; frame <= 300; ++frame) {
			values.push_back(layer_alpha_at(skeleton, frame));
		}
		return values;
	}

	float jumped_value(const std::shared_ptr<mdx::MDX>& model, const int frame) {
		SkeletalModelInstance skeleton(model);
		return layer_alpha_at(skeleton, frame);
	}
} // namespace

TEST_CASE("exact keys: a stepped layer alpha reads a key on its own frame, stepped to or jumped to") {
	const auto model = layer_model(mdx::InterpolationType::none, { { 0, 1.f }, { 100, 0.f }, { 200, 1.f } });
	const std::vector<float> values = stepped_values(model);
	CHECK(values[99] == 1.f);
	CHECK(values[100] == 0.f);
	CHECK(values[199] == 0.f);
	CHECK(values[200] == 1.f);
	CHECK(jumped_value(model, 100) == 0.f);
	CHECK(jumped_value(model, 200) == 1.f);
}

TEST_CASE("exact keys: the last key of the window is read on its own frame") {
	const auto model = layer_model(mdx::InterpolationType::none, { { 0, 1.f }, { 300, 0.f } });
	const std::vector<float> values = stepped_values(model);
	CHECK(values[299] == 1.f);
	CHECK(values[300] == 0.f);
}

TEST_CASE("exact keys: layer alpha agrees with the texture track sampler on every frame") {
	using enum mdx::InterpolationType;
	for (const auto type : { none, linear, hermite }) {
		for (const int global_sequence : { -1, 0 }) {
			CAPTURE(static_cast<int>(type));
			CAPTURE(global_sequence);
			const auto model = layer_model(type, { { 0, 1.f }, { 100, 0.25f }, { 200, 0.75f } }, global_sequence);
			const mdx::Layer& layer = model->materials[0].layers[0];
			const std::vector<float> values = stepped_values(model);
			// A global clock of 300 on a 300 long global sequence is frame 0 again
			for (int frame = 0; frame < 300; ++frame) {
				CAPTURE(frame);
				const auto time = layer_animation::track_time(*model, 0, frame, frame);
				const float wanted = layer_animation::sample_track(layer.KMTA, time, layer.alpha);
				CHECK(std::abs(values[frame] - wanted) < 1e-5f);
				CHECK(std::abs(jumped_value(model, frame) - wanted) < 1e-5f);
			}
		}
	}
}

TEST_CASE("exact keys: geoset alpha and node translation read a key on its own frame") {
	auto model = std::make_shared<mdx::MDX>();
	model->sequences.push_back({ "Stand", 0, 300, 0.f, 0, 0.f, 0, {} });
	mdx::GeosetAnimation animation {};
	animation.alpha = 1.f;
	animation.KGAO = track<float>(*model, mdx::InterpolationType::none, { { 0, 1.f }, { 100, 0.f }, { 200, 1.f } });
	model->animations.push_back(animation);
	auto& bone = model->bones.emplace_back();
	bone.node.id = 0;
	bone.node.parent_id = -1;
	bone.node.flags = 0x100;
	bone.node.KGTR = track<glm::vec3>(
		*model, mdx::InterpolationType::none, { { 0, glm::vec3(1.f) }, { 100, glm::vec3(2.f) }, { 200, glm::vec3(3.f) } }
	);
	model->pivots.resize(1, glm::vec3(0.f));

	SkeletalModelInstance skeleton(model);
	for (int frame = 0; frame <= 100; ++frame) {
		skeleton.current_frame = frame;
		skeleton.update(0.0, false);
	}
	CHECK(skeleton.get_geoset_animation_visiblity(model->animations[0]) == 0.f);
	CHECK(skeleton.world_matrices[0][3].x == 2.f);
}

namespace {
	/// One KTAT (linear, global sequence 0 of length 1000) that moves from 0 to 1 in X. No SEQS chunk.
	Bytes scrolling_without_sequences() {
		Bytes out = header();
		put_tag(out, "GLBS");
		put_u32(out, 4);
		put_u32(out, 1000);

		Bytes track_bytes;
		put_tag(track_bytes, "KTAT");
		put_u32(track_bytes, 2); // keys
		put_u32(track_bytes, 1); // linear
		put_u32(track_bytes, 0); // global sequence
		for (const auto& [frame, x] : { std::pair { 0u, 0.f }, std::pair { 1000u, 1.f } }) {
			put_u32(track_bytes, frame);
			for (const float value : { x, 0.f, 0.f }) {
				put_u32(track_bytes, std::bit_cast<std::uint32_t>(value));
			}
		}
		put_tag(out, "TXAN");
		put_u32(out, static_cast<std::uint32_t>(4 + track_bytes.size()));
		put_u32(out, static_cast<std::uint32_t>(4 + track_bytes.size()));
		out.insert(out.end(), track_bytes.begin(), track_bytes.end());
		return out;
	}

	std::shared_ptr<mdx::MDX> load(const Bytes& bytes) {
		BinaryReader reader(bytes);
		return std::make_shared<mdx::MDX>(reader);
	}

	/// The U translation of texture animation 0 at the instance's clock, as both renderers sample it.
	float scroll_at(SkeletalModelInstance& skeleton) {
		const auto time = layer_animation::track_time(
			*skeleton.model, skeleton.sequence_index, skeleton.current_frame, skeleton.global_clock_ms()
		);
		return layer_animation::texture_animation_transform(*skeleton.model, 0, time).translation.x;
	}

	void check_clock(const std::shared_ptr<mdx::MDX>& model, const bool frozen_in_views) {
		SkeletalModelInstance map_instance(model);
		SkeletalModelInstance view_instance(model);
		view_instance.freeze_globals_without_sequences = true;
		for (const long long time : { 0ll, 250ll, 999ll }) {
			CAPTURE(time);
			map_instance.global_time_ms = time;
			view_instance.global_time_ms = time;
			// The map is never frozen
			CHECK(map_instance.global_clock_ms() == time);
			CHECK(std::abs(scroll_at(map_instance) - time / 1000.f) < 1e-5f);
			const long long wanted = frozen_in_views ? 0 : time;
			CHECK(view_instance.global_clock_ms() == wanted);
			CHECK(std::abs(scroll_at(view_instance) - wanted / 1000.f) < 1e-5f);
		}
		// Without a set time the clock is the wall clock, except where it is frozen
		map_instance.global_time_ms.reset();
		view_instance.global_time_ms.reset();
		CHECK(map_instance.global_clock_ms() > 0);
		CHECK((view_instance.global_clock_ms() == 0) == frozen_in_views);
	}
} // namespace

TEST_CASE("no sequences: the model views hold global tracks at time 0 and the map does not") {
	const auto model = load(scrolling_without_sequences());
	REQUIRE(model->sequences.size() == 1); // the stand validate adds
	CHECK(model->stand_added_by_validate);
	CHECK(model->without_sequences());
	check_clock(model, true);
}

TEST_CASE("no sequences: a stand of zero length that is in the file is not frozen") {
	// Saving the loaded model writes the added stand as a real one
	const auto model = load(load(scrolling_without_sequences())->to_mdx(800).buffer);
	REQUIRE(model->sequences.size() == 1);
	CHECK(model->sequences[0].end_frame == model->sequences[0].start_frame);
	CHECK_FALSE(model->without_sequences());
	check_clock(model, false);
}

TEST_CASE("no sequences: a sequence added after loading ends the freeze") {
	const auto model = load(scrolling_without_sequences());
	model->sequences.push_back({ "Birth", 0, 1000, 0.f, 0, 0.f, 0, {} });
	CHECK_FALSE(model->without_sequences());
	check_clock(model, false);
}

TEST_CASE("no sequences: an MDL model without sequences is frozen too") {
	auto parsed = mdx::MDX::from_mdl("Version {\n\tFormatVersion 800,\n}\nGlobalSequences 1 {\n\tDuration 1000,\n}\n");
	REQUIRE(parsed.has_value());
	const auto model = std::make_shared<mdx::MDX>(std::move(parsed.value()));
	REQUIRE(model->sequences.empty());
	REQUIRE(model->global_sequences.size() == 1);
	CHECK(model->without_sequences());

	SkeletalModelInstance skeleton(model);
	skeleton.global_time_ms = 250;
	CHECK(skeleton.global_clock_ms() == 250);
	skeleton.freeze_globals_without_sequences = true;
	CHECK(skeleton.global_clock_ms() == 0);
}

TEST_CASE("empty files: other inputs are left to the existing checks") {
	const auto problem = [](const Bytes& bytes) {
		return mdx::empty_file_problem(bytes);
	};
	for (std::size_t size = 0; size < 4; ++size) {
		CAPTURE(size);
		const Bytes whole = header();
		const Bytes bytes(whole.begin(), whole.begin() + size);
		CHECK_FALSE(problem(bytes).has_value());
		CHECK(parse_viewer(bytes).error() == "This is not an MDX file.");
	}
	Bytes wrong = header();
	wrong[0] = 'X';
	CHECK_FALSE(problem(wrong).has_value());
	CHECK(parse_viewer(wrong).error() == "This is not an MDX file.");

	// VERS cut before its version: the reader's own error
	Bytes cut = header();
	cut.resize(12);
	CHECK_FALSE(problem(cut).has_value());
	BinaryReader reader(cut);
	CHECK_THROWS_AS(parse_drawable_mdx(reader), std::out_of_range);

	const auto with_chunk = [](Bytes bytes, const std::string_view tag, const std::size_t size) {
		put_tag(bytes, tag);
		put_u32(bytes, static_cast<std::uint32_t>(size));
		bytes.resize(bytes.size() + size, 0);
		return bytes;
	};
	Bytes no_version;
	put_tag(no_version, "MDLX");
	for (const Bytes& bytes : {
			 with_chunk(header(), "MODL", 372),
			 with_chunk(no_version, "MODL", 372),
			 with_chunk(with_chunk(header(), "MODL", 372), "SEQS", 132),
			 with_chunk(header(), "XXXX", 0),
		 }) {
		CAPTURE(bytes.size());
		CHECK_FALSE(problem(bytes).has_value());
		const auto model = parse_viewer(bytes);
		CHECK_MESSAGE(model.has_value(), model.error_or(""));
	}
}

// Real-model sweep, skipped unless HIVEWE_MDX_DIR names a folder of extracted .mdx files. Prints how many models the three rendering
// and viewer rules of this file touch.
TEST_CASE("model viewer rules: stock models in HIVEWE_MDX_DIR") {
#pragma warning(suppress : 4996) // getenv: read on a single-threaded test.
	const char* const dir = std::getenv("HIVEWE_MDX_DIR");
	if (dir == nullptr || *dir == '\0') {
		MESSAGE("HIVEWE_MDX_DIR not set, model viewer sweep skipped");
		return;
	}

	std::size_t files = 0;
	std::size_t refused = 0;
	std::size_t frozen = 0;
	std::size_t modulate_layers = 0;
	std::size_t modulate_models = 0;
	for (const auto& file : fs::recursive_directory_iterator(dir)) {
		std::string extension = file.path().extension().string();
		std::ranges::transform(extension, extension.begin(), [](const char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; });
		if (!file.is_regular_file() || extension != ".mdx") {
			continue;
		}
		++files;
		const auto u8name = file.path().u8string();
		const std::string name(u8name.begin(), u8name.end());
		CAPTURE(name);
		std::ifstream stream(file.path(), std::ios::binary);
		REQUIRE(stream.is_open());
		const Bytes bytes { std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>() };
		CHECK_FALSE(mdx::empty_file_problem(bytes).has_value());

		try {
			const auto model = load(bytes);
			bool global_track = false;
			const auto note = [&](const auto& header) {
				global_track = global_track || (header.global_sequence_ID >= 0 && !header.tracks.empty());
			};
			model->for_each_track(note);
			for (const auto& emitter : model->emitters2) { // not in for_each_track
				note(emitter.KP2S);
				note(emitter.KP2L);
				note(emitter.KP2V);
			}
			if (model->without_sequences() && global_track && !model->global_sequences.empty()) {
				++frozen;
				std::println("no sequences but global tracks: {}", name);
			}
			std::size_t layers = 0;
			for (const auto& material : model->materials) {
				layers += std::ranges::count_if(material.layers, [](const mdx::Layer& layer) {
					return !layer.hd && (layer.blend_mode == 5 || layer.blend_mode == 6);
				});
			}
			modulate_layers += layers;
			modulate_models += layers > 0 ? 1 : 0;
		} catch (const std::exception& e) {
			++refused;
			std::println("{}: the model reader refused it: {}", name, e.what());
		}
	}
	std::println(
		"models: {}, reader refused: {}, no sequences with global tracks: {}, SD Modulate layers: {} in {} models",
		files,
		refused,
		frozen,
		modulate_layers,
		modulate_models
	);
	CHECK(files > 0);
}

TEST_CASE("empty files: the viewer refuses a file without any chunk but VERS") {
	Bytes magic_only;
	put_tag(magic_only, "MDLX");
	Bytes twice = header();
	put_tag(twice, "VERS");
	put_u32(twice, 4);
	put_u32(twice, 800);

	for (const Bytes& bytes : { magic_only, header(800), header(1000), header(1800), twice }) {
		CAPTURE(bytes.size());
		const auto model = parse_viewer(bytes);
		REQUIRE_FALSE(model.has_value());
		CHECK(model.error().contains(std::format("holds no model data ({} bytes)", bytes.size())));
		// The reader itself stays as lenient as before (merge export, Map Protector, import and the map use it)
		BinaryReader reader(bytes);
		CHECK_NOTHROW(mdx::MDX { reader });
	}
}
