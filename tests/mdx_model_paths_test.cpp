#define DOCTEST_CONFIG_USE_STD_HEADERS
#include <doctest/doctest.h>

#include <cstdlib>

import std;
import BinaryReader;
import MDX;
import MdxModelPaths;

namespace fs = std::filesystem;

// Asana 1220986694091496, Import to Map: the child model paths of PREM, ATCH and CORN entries, read from and written into MDX bytes. The
// bytes come from a model file, so they are untrusted.

namespace {
	using Bytes = std::vector<std::uint8_t>;
	using Kind = mdx::RawModelReference::Kind;

	void push_u32(Bytes& out, const std::uint32_t value) {
		for (int shift = 0; shift < 32; shift += 8) {
			out.push_back(static_cast<std::uint8_t>(value >> shift));
		}
	}

	void set_u32(Bytes& out, const std::size_t at, const std::uint32_t value) {
		for (int i = 0; i < 4; i++) {
			out.at(at + i) = static_cast<std::uint8_t>(value >> (i * 8));
		}
	}

	void push_text(Bytes& out, const std::string_view text) {
		out.insert(out.end(), text.begin(), text.end());
	}

	void append(Bytes& out, const Bytes& part) {
		out.insert(out.end(), part.begin(), part.end());
	}

	Bytes joined(const std::vector<Bytes>& parts) {
		Bytes out;
		for (const Bytes& part : parts) {
			append(out, part);
		}
		return out;
	}

	/// A chunk whose declared size need not match its body.
	Bytes chunk(const std::string_view tag, const std::uint32_t declared_size, const Bytes& body) {
		Bytes out;
		push_text(out, tag);
		push_u32(out, declared_size);
		append(out, body);
		return out;
	}

	Bytes chunk(const std::string_view tag, const Bytes& body) {
		return chunk(tag, static_cast<std::uint32_t>(body.size()), body);
	}

	Bytes mdx_file(const std::vector<Bytes>& chunks) {
		Bytes out;
		push_text(out, "MDLX");
		append(out, joined(chunks));
		return out;
	}

	/// A node of 96 bytes plus whatever stands for its tracks.
	Bytes node(const std::uint32_t flags, const std::size_t track_bytes = 0) {
		Bytes out;
		push_u32(out, static_cast<std::uint32_t>(96 + track_bytes));
		push_text(out, "Node");
		out.resize(4 + 80, 0);
		push_u32(out, 7);		   // object id
		push_u32(out, 0xFFFFFFFF); // parent id
		push_u32(out, flags);
		out.resize(96 + track_bytes, 0x5A);
		return out;
	}

	/// A name field padded with NULs. A name as long as the field leaves it without an end.
	Bytes name_field(const std::string_view name, const std::size_t size) {
		Bytes out;
		push_text(out, name);
		out.resize(size, 0);
		return out;
	}

	Bytes entry(const Bytes& entry_node, const std::size_t before_name, const Bytes& field, const Bytes& tail = {}) {
		Bytes out;
		push_u32(out, static_cast<std::uint32_t>(4 + entry_node.size() + before_name + field.size() + tail.size()));
		append(out, entry_node);
		out.resize(out.size() + before_name, 0x11);
		append(out, field);
		append(out, tail);
		return out;
	}

	Bytes emitter_entry(
		const std::string_view name, const std::uint32_t flags = 0x9000, const std::size_t track_bytes = 0, const std::size_t tail = 8
	) {
		return entry(node(flags, track_bytes), 16, name_field(name, 260), Bytes(tail, 0x22));
	}

	/// The tail is the reserved value, the attachment id and any track.
	Bytes attachment_entry(const std::string_view name, const std::uint32_t flags = 0x800, const std::size_t track_bytes = 0) {
		Bytes tail;
		push_u32(tail, 0xAABBCCDD);
		push_u32(tail, 3);
		return entry(node(flags, track_bytes), 0, name_field(name, 256), tail);
	}

	Bytes popcorn_entry(const std::string_view name, const std::uint32_t flags = 0x1000, const std::size_t track_bytes = 0) {
		return entry(node(flags, track_bytes), 32, name_field(name, 260), Bytes(260, 0x33));
	}

	std::vector<mdx::RawModelReference> scan(const Bytes& bytes) {
		const auto references = mdx::scan_model_references(bytes);
		if (!references) {
			FAIL(references.error());
		}
		return *references;
	}

	/// Chunks of all three kinds between chunks the scan skips.
	std::vector<Bytes> mixed_chunks() {
		Bytes version;
		push_u32(version, 1000);
		return {
			chunk("VERS", version),
			chunk("ATCH", joined({ attachment_entry("Units\\Child.mdl", 0x800, 20), attachment_entry("") })),
			chunk("ZZZZ", Bytes(5, 0xEE)),
			chunk("PREM", joined({ emitter_entry("Abilities\\Spark.mdl", 0x9000, 36), emitter_entry("b.mdx", 0x11000) })),
			chunk("CORN", popcorn_entry("Abilities\\Glow.pkfx")),
		};
	}

	/// A model written by HiveWE with emitters and attachments whose nodes and entries carry tracks.
	Bytes written_model(const std::uint32_t version) {
		mdx::MDX source;
		const auto add_track = [](auto& header) {
			typename std::remove_reference_t<decltype(header.tracks)>::value_type key {};
			header.tracks.push_back(key);
			header.tracks.push_back(key);
		};
		int id = 0;
		const std::vector<std::string> attachments = { "Units\\Hand.mdl", "", std::string(255, 'a') };
		for (const std::string& path : attachments) {
			decltype(source.attachments)::value_type attachment {};
			attachment.node.id = id++;
			attachment.node.parent_id = -1;
			attachment.node.flags = 0x800;
			add_track(attachment.node.KGTR);
			add_track(attachment.KATV);
			attachment.path = path;
			attachment.reserved = 0x01020304;
			source.attachments.push_back(attachment);
		}
		const std::vector<std::string> emitters = { "Abilities\\Spark.mdl", std::string(259, 'e'), "" };
		for (const std::string& path : emitters) {
			decltype(source.emitters1)::value_type emitter {};
			emitter.node.id = id++;
			emitter.node.parent_id = -1;
			emitter.node.flags = 0x9000;
			add_track(emitter.node.KGSC);
			add_track(emitter.KPEE);
			add_track(emitter.KPEV);
			emitter.path = path;
			source.emitters1.push_back(emitter);
		}
		const auto written = source.to_mdx(version);
		return Bytes(written.buffer.begin(), written.buffer.end());
	}

	struct ReaderNames {
		std::vector<std::string> emitters;
		std::vector<std::string> attachments;

		bool operator==(const ReaderNames&) const = default;
	};

	ReaderNames reader_names(const mdx::MDX& model) {
		ReaderNames names;
		for (const auto& emitter : model.emitters1) {
			names.emitters.push_back(emitter.path);
		}
		for (const auto& attachment : model.attachments) {
			names.attachments.push_back(attachment.path);
		}
		return names;
	}

	ReaderNames reader_names(const Bytes& bytes) {
		BinaryReader reader(decltype(BinaryReader::buffer)(bytes.begin(), bytes.end()));
		return reader_names(mdx::MDX(reader));
	}

	ReaderNames scanned_names(const std::vector<mdx::RawModelReference>& references) {
		ReaderNames names;
		for (const auto& reference : references) {
			if (reference.kind == Kind::emitter) {
				names.emitters.push_back(reference.name_bytes);
			} else if (reference.kind == Kind::attachment) {
				names.attachments.push_back(reference.name_bytes);
			}
		}
		return names;
	}

	/// Every byte outside the field is as before, and the field holds the name followed by NULs.
	void check_only_field_changed(
		const Bytes& original, const Bytes& patched, const std::size_t offset, const std::size_t size, const std::string_view name
	) {
		REQUIRE(patched.size() == original.size());
		std::size_t wrong = 0;
		for (std::size_t i = 0; i < patched.size(); i++) {
			std::uint8_t expected = original[i];
			if (i >= offset && i < offset + size) {
				expected = i - offset < name.size() ? static_cast<std::uint8_t>(name[i - offset]) : 0;
			}
			wrong += patched[i] != expected;
		}
		CHECK(wrong == 0);
	}
} // namespace

TEST_CASE("model paths: the scan names the same child models as the model reader") {
	for (const std::uint32_t version : { 800u, 1000u }) {
		CAPTURE(version);
		const Bytes bytes = written_model(version);
		const auto references = scan(bytes);
		REQUIRE(references.size() == 6);

		const ReaderNames expected = reader_names(bytes);
		REQUIRE(expected.emitters.size() == 3);
		REQUIRE(expected.attachments.size() == 3);
		CHECK(scanned_names(references) == expected);

		// The writer puts ATCH before PREM.
		for (std::size_t i = 0; i < references.size(); i++) {
			CAPTURE(i);
			const mdx::RawModelReference& reference = references[i];
			const bool attachment = i < 3;
			CHECK(reference.kind == (attachment ? Kind::attachment : Kind::emitter));
			CHECK(reference.name_size == (attachment ? 256 : 260));
			CHECK(reference.node_flags == (attachment ? 0x800u : 0x9000u));
			CHECK(reference.name_ok);
			REQUIRE(reference.name_offset + reference.name_size <= bytes.size());
			const auto field = bytes.begin() + reference.name_offset;
			const std::string stored(field, field + reference.name_bytes.size());
			CHECK(stored == reference.name_bytes);
		}
		CHECK(references[0].name_bytes == "Units\\Hand.mdl");
		CHECK(references[1].name_bytes.empty());
		CHECK(references[2].name_bytes == std::string(255, 'a'));
		CHECK(references[3].name_bytes == "Abilities\\Spark.mdl");
		CHECK(references[4].name_bytes == std::string(259, 'e'));
		CHECK(references[5].name_bytes.empty());
	}
}

TEST_CASE("model paths: entries are read in file order from where their node ends") {
	const Bytes bytes = mdx_file(mixed_chunks());
	const auto references = scan(bytes);
	REQUIRE(references.size() == 5);

	const std::vector<std::tuple<Kind, std::string, std::uint32_t, std::size_t>> expected = {
		{ Kind::attachment, "Units\\Child.mdl", 0x800, 256 },
		{ Kind::attachment, "", 0x800, 256 },
		{ Kind::emitter, "Abilities\\Spark.mdl", 0x9000, 260 },
		{ Kind::emitter, "b.mdx", 0x11000, 260 },
		{ Kind::popcorn, "Abilities\\Glow.pkfx", 0x1000, 260 },
	};
	for (std::size_t i = 0; i < expected.size(); i++) {
		CAPTURE(i);
		const auto& [kind, name, flags, size] = expected[i];
		CHECK(references[i].kind == kind);
		CHECK(references[i].name_bytes == name);
		CHECK(references[i].node_flags == flags);
		CHECK(references[i].name_size == size);
		CHECK(references[i].name_ok);
	}
	// MDLX, VERS (12 bytes) and the ATCH header, then the first entry's size and its node with 20 bytes of tracks.
	CHECK(references[0].name_offset == 4 + 12 + 8 + 4 + 116);
	// The popcorn chunk is last: its name is followed by the 260 bytes of the visibility guide.
	CHECK(references[4].name_offset == bytes.size() - 260 - 260);
}

TEST_CASE("model paths: a file without these chunks and repeated chunks") {
	const Bytes empty_chunks = mdx_file({ chunk("PREM", Bytes {}), chunk("ATCH", Bytes {}), chunk("CORN", Bytes {}) });
	for (const Bytes& bytes : { mdx_file({}), mdx_file({ chunk("VERS", Bytes(4, 0)) }), empty_chunks }) {
		CHECK(scan(bytes).empty());
	}
	// The model reader appends the entries of a repeated chunk, so the scan lists them too.
	const auto twice = scan(mdx_file({ chunk("PREM", emitter_entry("a.mdl")), chunk("PREM", emitter_entry("b.mdl")) }));
	REQUIRE(twice.size() == 2);
	CHECK(twice[0].name_bytes == "a.mdl");
	CHECK(twice[1].name_bytes == "b.mdl");
}

TEST_CASE("model paths: a name without an end inside its field is marked") {
	const auto references = scan(mdx_file({
		chunk("ATCH", joined({ attachment_entry(std::string(256, 'a')), attachment_entry(std::string(255, 'b')) })),
		chunk("PREM", joined({ emitter_entry(std::string(260, 'c')), emitter_entry("\xF6.mdl") })),
		chunk("CORN", popcorn_entry(std::string(260, 'd'))),
	}));
	REQUIRE(references.size() == 5);
	CHECK_FALSE(references[0].name_ok);
	// The reserved value after the field is not part of the name.
	CHECK(references[0].name_bytes == std::string(256, 'a'));
	CHECK(references[1].name_ok);
	CHECK(references[1].name_bytes == std::string(255, 'b'));
	CHECK_FALSE(references[2].name_ok);
	CHECK(references[2].name_bytes == std::string(260, 'c'));
	CHECK(references[3].name_ok);
	CHECK(references[3].name_bytes == "\xF6.mdl");
	CHECK_FALSE(references[4].name_ok);
}

TEST_CASE("model paths: an entry may end with its path and not one byte earlier") {
	// The tag, the bytes between the node and the name, and the name field size.
	const std::vector<std::tuple<std::string, std::size_t, std::size_t>> kinds = {
		{ "PREM", 16, 260 },
		{ "ATCH", 0, 256 },
		{ "CORN", 32, 260 },
	};
	for (const auto& [tag, before_name, name_size] : kinds) {
		CAPTURE(tag);
		const Bytes exact = entry(node(0, 12), before_name, name_field("x.mdl", name_size));
		const auto references = scan(mdx_file({ chunk(tag, exact) }));
		REQUIRE(references.size() == 1);
		CHECK(references[0].name_bytes == "x.mdl");

		Bytes short_entry = exact;
		short_entry.pop_back();
		set_u32(short_entry, 0, static_cast<std::uint32_t>(short_entry.size()));
		CHECK_FALSE(mdx::scan_model_references(mdx_file({ chunk(tag, short_entry) })).has_value());
		// The bytes of a following entry do not count for this one.
		CHECK_FALSE(mdx::scan_model_references(mdx_file({ chunk(tag, joined({ short_entry, exact })) })).has_value());
	}
}

TEST_CASE("model paths: damaged and hostile files are refused") {
	Bytes wrong_magic = mdx_file({});
	wrong_magic[3] = 'Y';
	Bytes cut_header = mdx_file({});
	push_text(cut_header, "PREM");
	cut_header.push_back(0);

	std::vector<std::pair<std::string, Bytes>> damaged = {
		{ "empty file", {} },
		{ "shorter than the magic", { 'M', 'D', 'L' } },
		{ "not MDLX", wrong_magic },
		{ "truncated chunk header", cut_header },
		{ "chunk size 0xFFFFFFFF", mdx_file({ chunk("PREM", 0xFFFFFFFF, emitter_entry("a.mdl")) }) },
		{ "other chunk size 0xFFFFFFFF", mdx_file({ chunk("ZZZZ", 0xFFFFFFFF, Bytes(8, 0)), chunk("PREM", emitter_entry("a.mdl")) }) },
		{ "chunk past the end after PREM", mdx_file({ chunk("PREM", emitter_entry("a.mdl")), chunk("ZZZZ", 1, Bytes {}) }) },
	};

	const std::vector<std::pair<std::string, Bytes>> kinds = {
		{ "PREM", emitter_entry("a.mdl") },
		{ "ATCH", attachment_entry("a.mdl") },
		{ "CORN", popcorn_entry("a.pkfx") },
	};
	for (const auto& [tag, good] : kinds) {
		const auto size = static_cast<std::uint32_t>(good.size());
		// Offset 0 holds the entry size and offset 4 the node size.
		const auto with = [&](const std::string& what, const std::size_t at, const std::uint32_t value) {
			Bytes bad = good;
			set_u32(bad, at, value);
			damaged.emplace_back(tag + " " + what, mdx_file({ chunk(tag, bad) }));
			damaged.emplace_back(tag + " second entry, " + what, mdx_file({ chunk(tag, joined({ good, bad })) }));
		};
		for (const std::uint32_t value : { 0u, 1u, 3u, 4u, 7u, 8u, 99u }) {
			with(std::format("entry size {}", value), 0, value);
		}
		with("entry past the chunk", 0, size + 1);
		with("entry size 0xFFFFFFFF", 0, 0xFFFFFFFF);
		with("entry size 0xFFFFFFFC", 0, 0xFFFFFFFC);
		for (const std::uint32_t value : { 0u, 4u, 95u }) {
			with(std::format("node size {}", value), 4, value);
		}
		with("node past the entry", 4, size - 3);
		with("node that leaves no path", 4, size - 4);
		with("node size 0xFFFFFFFF", 4, 0xFFFFFFFF);
		with("node size 0xFFFFFFF0", 4, 0xFFFFFFF0);

		for (std::size_t extra = 1; extra < 4; extra++) {
			damaged.emplace_back(tag + " trailing bytes", mdx_file({ chunk(tag, joined({ good, Bytes(extra, 0) })) }));
		}
		// An entry that reaches past its chunk into the next one.
		damaged.emplace_back(
			tag + " entry into the next chunk",
			mdx_file({ chunk(tag, size - 1, Bytes(good.begin(), good.end())), chunk("ZZZZ", Bytes(8, 0)) })
		);
	}

	for (const auto& [what, bytes] : damaged) {
		CAPTURE(what);
		const auto result = mdx::scan_model_references(bytes);
		REQUIRE_FALSE(result.has_value());
		CHECK_FALSE(result.error().empty());
	}
}

TEST_CASE("model paths: every cut of a model") {
	const std::vector<Bytes> chunks = mixed_chunks();
	const Bytes whole = mdx_file(chunks);
	// Cuts between two chunks leave a valid file.
	std::set<std::size_t> boundaries = { 4 };
	std::size_t end = 4;
	for (const Bytes& part : chunks) {
		end += part.size();
		boundaries.insert(end);
	}
	REQUIRE(end == whole.size());
	for (std::size_t length = 0; length <= whole.size(); length++) {
		CAPTURE(length);
		// Its own allocation, so a read past the end leaves the buffer.
		const Bytes cut(whole.begin(), whole.begin() + length);
		CHECK(mdx::scan_model_references(cut).has_value() == boundaries.contains(length));
	}
}

TEST_CASE("model paths: every cut of a chunk body") {
	const std::vector<std::pair<std::string, std::vector<Bytes>>> chunks = {
		{ "PREM", { emitter_entry("a.mdl", 0, 16), emitter_entry("b.mdl") } },
		{ "ATCH", { attachment_entry("a.mdl", 0x800, 16), attachment_entry("b.mdl") } },
		{ "CORN", { popcorn_entry("a.pkfx", 0, 16), popcorn_entry("b.pkfx") } },
	};
	for (const auto& [tag, entries] : chunks) {
		CAPTURE(tag);
		const Bytes body = joined(entries);
		for (std::size_t length = 0; length <= body.size(); length++) {
			CAPTURE(length);
			// The chunk size matches the cut, so only the entry bounds can refuse it.
			const Bytes cut = mdx_file({ chunk(tag, Bytes(body.begin(), body.begin() + length)) });
			const bool whole_entries = length == 0 || length == entries[0].size() || length == body.size();
			CHECK(mdx::scan_model_references(cut).has_value() == whole_entries);
		}
	}
}

TEST_CASE("model paths: patching a model path changes only its name field") {
	for (const std::uint32_t version : { 800u, 1000u }) {
		CAPTURE(version);
		const Bytes original = written_model(version);
		const auto references = scan(original);
		const ReaderNames before = reader_names(original);

		// The first attachment and the first emitter, with a shorter name, a longer one, the longest one and none.
		for (const std::size_t index : { std::size_t { 0 }, std::size_t { 3 } }) {
			const mdx::RawModelReference& target = references[index];
			const std::size_t size = target.kind == Kind::attachment ? 256 : 260;
			const std::vector<std::string> names = { "a.mdl", "war3mapImported\\Child_2.mdl", std::string(size - 1, 'z'), "" };
			for (const std::string& name : names) {
				CAPTURE(index);
				CAPTURE(name);
				Bytes patched = original;
				REQUIRE(mdx::patch_model_reference(patched, target, name).has_value());
				check_only_field_changed(original, patched, target.name_offset, size, name);

				ReaderNames expected = before;
				(target.kind == Kind::attachment ? expected.attachments : expected.emitters)[0] = name;
				CHECK(reader_names(patched) == expected);
				CHECK(scanned_names(scan(patched)) == expected);
			}
		}
	}
}

TEST_CASE("model paths: patching an attachment leaves the four bytes after its 256") {
	const Bytes original = mdx_file({ chunk("ATCH", attachment_entry("a.mdl")) });
	const mdx::RawModelReference reference = scan(original).front();
	const std::string longest(255, 'z');

	// The size of the field follows from the kind, whatever the reference says.
	for (const std::size_t claimed : { std::size_t { 256 }, std::size_t { 260 }, std::size_t { 100000 } }) {
		CAPTURE(claimed);
		mdx::RawModelReference changed = reference;
		changed.name_size = claimed;
		Bytes patched = original;
		REQUIRE(mdx::patch_model_reference(patched, changed, longest).has_value());
		check_only_field_changed(original, patched, reference.name_offset, 256, longest);
		const std::size_t after = reference.name_offset + 256;
		CHECK(Bytes(patched.begin() + after, patched.begin() + after + 4) == Bytes { 0xDD, 0xCC, 0xBB, 0xAA });
	}
}

TEST_CASE("model paths: a patch that is not allowed writes nothing") {
	const Bytes original = mdx_file({
		chunk("PREM", emitter_entry("a.mdl", 0, 0, 0)),
		chunk("ATCH", attachment_entry("b.mdl")),
		chunk("CORN", popcorn_entry("c.pkfx")),
		chunk("PREM", emitter_entry(std::string(260, 'n'))),
	});
	const auto references = scan(original);
	REQUIRE(references.size() == 4);
	const mdx::RawModelReference& emitter = references[0];
	const mdx::RawModelReference& attachment = references[1];
	Bytes bytes = original;

	CHECK_FALSE(mdx::patch_model_reference(bytes, emitter, std::string(260, 'z')).has_value());
	CHECK_FALSE(mdx::patch_model_reference(bytes, emitter, std::string(1000, 'z')).has_value());
	CHECK_FALSE(mdx::patch_model_reference(bytes, attachment, std::string(256, 'z')).has_value());
	CHECK_FALSE(mdx::patch_model_reference(bytes, attachment, std::string(259, 'z')).has_value());
	CHECK_FALSE(mdx::patch_model_reference(bytes, emitter, std::string_view("a\0b.mdl", 7)).has_value());
	CHECK_FALSE(mdx::patch_model_reference(bytes, references[2], "d.pkfx").has_value());
	CHECK_FALSE(mdx::patch_model_reference(bytes, references[3], "d.mdl").has_value());
	for (const mdx::RawModelReference& reference : { emitter, attachment }) {
		constexpr std::size_t huge = std::numeric_limits<std::size_t>::max();
		for (const std::size_t offset : { original.size() - 100, original.size(), original.size() + 1, huge }) {
			CAPTURE(offset);
			mdx::RawModelReference outside = reference;
			outside.name_offset = offset;
			CHECK_FALSE(mdx::patch_model_reference(bytes, outside, "d.mdl").has_value());
		}
	}
	// Double parentheses: doctest would otherwise print both files.
	CHECK((bytes == original));

	// A field that ends where the bytes end is inside them, one byte less is not.
	Bytes exact(original.begin(), original.begin() + emitter.name_offset + 260);
	CHECK(mdx::patch_model_reference(exact, emitter, std::string(259, 'z')).has_value());
	Bytes cut(original.begin(), original.begin() + emitter.name_offset + 259);
	CHECK_FALSE(mdx::patch_model_reference(cut, emitter, "d.mdl").has_value());
}

// Real-model sweep, skipped unless HIVEWE_MDX_DIR names a folder of extracted .mdx files (no Blizzard assets in the repo). The importer
// takes child model names from the scan, so on every model the reader loads both must give the same names.
TEST_CASE("model paths: stock models in HIVEWE_MDX_DIR name the same child models") {
#pragma warning(suppress : 4996) // getenv: read on a single-threaded test.
	const char* const dir = std::getenv("HIVEWE_MDX_DIR");
	if (dir == nullptr || *dir == '\0') {
		MESSAGE("HIVEWE_MDX_DIR not set, stock model path sweep skipped");
		return;
	}

	std::size_t files = 0;
	std::size_t reader_refused = 0;
	std::size_t checked = 0;
	std::size_t scan_refused = 0;
	std::size_t mismatched = 0;
	std::size_t emitters = 0;
	std::size_t attachments = 0;
	std::size_t emitter_names = 0;
	std::size_t attachment_names = 0;
	std::size_t popcorns = 0;
	std::size_t popcorn_pkfx = 0;
	std::size_t endless_names = 0;
	for (const auto& file : fs::recursive_directory_iterator(dir)) {
		std::string extension = file.path().extension().string();
		const auto lower = [](const char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; };
		std::ranges::transform(extension, extension.begin(), lower);
		if (!file.is_regular_file() || extension != ".mdx") {
			continue;
		}
		files++;
		const std::string name = file.path().string();
		CAPTURE(name);
		std::ifstream stream(file.path(), std::ios::binary);
		REQUIRE(stream.is_open());
		const Bytes bytes { std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>() };

		ReaderNames expected;
		std::size_t reader_popcorns = 0;
		try {
			BinaryReader reader(decltype(BinaryReader::buffer)(bytes.begin(), bytes.end()));
			const mdx::MDX model(reader);
			expected = reader_names(model);
			reader_popcorns = model.corn_emitters.size();
		} catch (const std::exception& e) {
			reader_refused++;
			std::println("{}: the model reader refused it: {}", name, e.what());
			continue;
		}
		checked++;

		const auto references = mdx::scan_model_references(bytes);
		if (!references) {
			scan_refused++;
			std::println("{}: the scan refused it: {}", name, references.error());
			continue;
		}
		const ReaderNames found = scanned_names(*references);
		std::size_t found_popcorns = 0;
		for (const auto& reference : *references) {
			endless_names += !reference.name_ok;
			if (reference.kind == Kind::popcorn) {
				found_popcorns++;
				const std::string& path = reference.name_bytes;
				if (path.ends_with(".pkfx") || path.ends_with(".pkb")) {
					popcorn_pkfx++;
				} else {
					std::println("{}: popcorn path '{}'", name, path);
				}
			}
		}
		popcorns += found_popcorns;
		if (found != expected || found_popcorns != reader_popcorns) {
			mismatched++;
			std::println("{}: the scan and the model reader differ", name);
			continue;
		}
		emitters += found.emitters.size();
		attachments += found.attachments.size();
		emitter_names += std::ranges::count_if(found.emitters, [](const std::string& path) { return !path.empty(); });
		attachment_names += std::ranges::count_if(found.attachments, [](const std::string& path) { return !path.empty(); });
	}
	std::println("stock models checked: {} (of {} .mdx files, {} refused by the model reader)", checked, files, reader_refused);
	std::println("emitter references compared: {} ({} with a name)", emitters, emitter_names);
	std::println("attachment references compared: {} ({} with a name)", attachments, attachment_names);
	std::println("popcorn entries read: {} ({} naming a .pkfx or .pkb)", popcorns, popcorn_pkfx);
	std::println("names without an end: {}, scan refusals: {}, mismatches: {}", endless_names, scan_refused, mismatched);
	CHECK(checked > 0);
	CHECK(emitter_names + attachment_names > 0);
	CHECK(scan_refused == 0);
	CHECK(mismatched == 0);
}
