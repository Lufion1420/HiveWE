#define DOCTEST_CONFIG_USE_STD_HEADERS
#include <doctest/doctest.h>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <winioctl.h>
#include <zlib.h>

import std;
import Hierarchy;
import Imports;
import MDX;
import MdxModelPaths;
import MdxTexturePaths;
import ModelImport;
import types;
import WmPack;

#include "wmpack_builder.h"

namespace fs = std::filesystem;

// Asana 1220970799990460, Import to Map: writing a plan into a map folder. Every folder here is under the temp folder.

namespace {
	using model_import::Bytes;
	using model_import::ImportFileOps;
	using model_import::ImportPlan;
	using model_import::ImportRequest;
	using model_import::ImportRow;
	using model_import::RowAction;
	using model_import::RowState;

	Bytes bytes_of(const std::string_view text) {
		return Bytes(text.begin(), text.end());
	}

	Bytes blp(const std::string_view content) {
		return bytes_of("BLP1" + std::string(content));
	}

	void push_u32(Bytes& out, const std::uint32_t value) {
		for (int shift = 0; shift < 32; shift += 8) {
			out.push_back(static_cast<std::uint8_t>(value >> shift));
		}
	}

	Bytes model_naming(const std::vector<std::string>& names) {
		Bytes out = bytes_of("MDLXVERS");
		push_u32(out, 4);
		push_u32(out, 800);
		const Bytes tag = bytes_of("TEXS");
		out.insert(out.end(), tag.begin(), tag.end());
		push_u32(out, static_cast<std::uint32_t>(names.size() * 268));
		for (const std::string& name : names) {
			push_u32(out, 0);
			out.insert(out.end(), name.begin(), name.end());
			out.insert(out.end(), 260 - name.size(), std::uint8_t { 0 });
			push_u32(out, 3);
		}
		return out;
	}

	/// model_naming with an attachment for each of `models`.
	Bytes model_calling(const std::vector<std::string>& models, const std::vector<std::string>& textures = {}) {
		Bytes out = model_naming(textures);
		for (std::size_t i = 0; i < models.size(); i++) {
			const Bytes tag = bytes_of("ATCH");
			out.insert(out.end(), tag.begin(), tag.end());
			push_u32(out, 4 + 96 + 256 + 8);
			push_u32(out, 4 + 96 + 256 + 8);
			push_u32(out, 96);
			out.insert(out.end(), 80, std::uint8_t { 0 });
			push_u32(out, static_cast<std::uint32_t>(i));
			push_u32(out, 0xFFFFFFFF);
			push_u32(out, 0x800);
			out.insert(out.end(), models[i].begin(), models[i].end());
			out.insert(out.end(), 256 - models[i].size() + 8, std::uint8_t { 0 });
		}
		return out;
	}

	void write_file(const fs::path& file, const Bytes& bytes) {
		fs::create_directories(file.parent_path());
		std::ofstream out(file, std::ios::binary);
		out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
		out.close();
		REQUIRE(out.good());
	}

	Bytes read_bytes(const fs::path& file) {
		std::ifstream in(file, std::ios::binary);
		REQUIRE(in.good());
		return Bytes(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
	}

	/// Every file and folder below `root`, with the files' contents.
	std::map<std::wstring, std::string> snapshot(const fs::path& root) {
		std::map<std::wstring, std::string> result;
		for (const auto& entry : fs::recursive_directory_iterator(root)) {
			std::string content = "<folder>";
			// A reparse point of our own cannot be asked what it is.
			std::error_code ec;
			if (entry.is_regular_file(ec)) {
				std::ifstream in(entry.path(), std::ios::binary);
				content.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
			}
			result[entry.path().lexically_relative(root).wstring()] = content;
		}
		return result;
	}

	/// A model folder, a map folder and a folder beside them that nothing may touch.
	struct Setup {
		fs::path root;
		fs::path effect;
		fs::path map;
		fs::path outside;

		explicit Setup(const std::string& name) : root(fs::temp_directory_path() / "hivewe_model_import_execute_test" / name) {
			std::error_code ec;
			fs::remove_all(root, ec);
			effect = root / "effect";
			map = root / "map";
			outside = root / "outside";
			fs::create_directories(effect);
			fs::create_directories(map);
			write_file(outside / "sentinel.blp", blp("sentinel"));
		}
		~Setup() {
			std::error_code ec;
			fs::remove_all(root, ec);
		}
		Setup(const Setup&) = delete;
		Setup& operator=(const Setup&) = delete;

		/// The production planner on these folders, with no game data open.
		ImportPlan plan(const std::vector<std::string>& names, std::map<std::string, RowAction> actions = {}) const {
			return plan_model(model_naming(names), std::move(actions));
		}

		ImportPlan plan_model(Bytes model, std::map<std::string, RowAction> actions = {}) const {
			const Hierarchy game;
			ImportRequest request;
			request.model_name = "effect.mdx";
			request.model_bytes = std::move(model);
			request.actions = std::move(actions);
			request.source = model_import::folder_file_source(effect);
			auto result = model_import::plan_import(request, model_import::hierarchy_lookup(map, game));
			REQUIRE_MESSAGE(result.has_value(), (result ? std::string() : result.error()));
			return std::move(*result);
		}
	};

	const ImportRow& row_of(const ImportPlan& plan, const std::string& key) {
		const auto found = std::ranges::find(plan.rows, key, &ImportRow::key);
		REQUIRE_MESSAGE(found != plan.rows.end(), key);
		return *found;
	}

	/// The real calls, except that the `nth` rename fails.
	ImportFileOps failing_move(const int nth) {
		ImportFileOps ops = model_import::windows_file_ops();
		ops.move_file = [real = ops.move_file, count = std::make_shared<int>(0), nth](const fs::path& from, const fs::path& to)
			-> std::expected<void, std::string> {
			if (++*count == nth) {
				return std::unexpected("injected");
			}
			return real(from, to);
		};
		return ops;
	}

	/// The real calls, except that the `nth` write stops halfway.
	ImportFileOps failing_create(const int nth) {
		ImportFileOps ops = model_import::windows_file_ops();
		ops.create_file = [real = ops.create_file, count = std::make_shared<int>(0), nth](
							  const fs::path& file,
							  const std::span<const std::uint8_t> bytes
						  ) -> std::expected<void, std::string> {
			if (++*count == nth) {
				REQUIRE(real(file, bytes.first(bytes.size() / 2)).has_value());
				return std::unexpected("injected");
			}
			return real(file, bytes);
		};
		return ops;
	}

	/// The real calls, counting everything that would change the disk.
	ImportFileOps counting(const std::shared_ptr<int>& calls) {
		const ImportFileOps real = model_import::windows_file_ops();
		return ImportFileOps {
			.create_file = [real, calls](const fs::path& file, const std::span<const std::uint8_t> bytes) {
				++*calls;
				return real.create_file(file, bytes);
			},
			.move_file = [real, calls](const fs::path& from, const fs::path& to) {
				++*calls;
				return real.move_file(from, to);
			},
			.delete_file = [real, calls](const fs::path& file) {
				++*calls;
				return real.delete_file(file);
			},
		};
	}

	/// Execution is refused before anything is written, renamed or deleted.
	void check_refused(const Setup& setup, const ImportPlan& plan, const std::string& mentions) {
		const auto before = snapshot(setup.root);
		const auto calls = std::make_shared<int>(0);
		const auto result = model_import::execute_import(plan, setup.map, counting(calls));
		REQUIRE_FALSE(result.has_value());
		CAPTURE(result.error().message);
		CHECK(result.error().message.contains(mentions));
		CHECK(result.error().removed_files == 0);
		CHECK(result.error().not_undone.empty());
		CHECK(*calls == 0);
		CHECK(snapshot(setup.root) == before);
	}

	bool make_junction(const fs::path& link, const fs::path& target) {
		const std::string command = "mklink /J \"" + link.string() + "\" \"" + target.string() + "\" >nul 2>nul";
		return std::system(command.c_str()) == 0;
	}

	/// A reparse point with a tag of our own, which no driver handles. The tag's bit 0x20000000 marks a name surrogate, its bit
	/// 0x10000000 a folder that may have content.
	struct OwnReparsePoint {
		fs::path path;
		DWORD tag;
		bool made = false;

		struct Data {
			DWORD tag;
			WORD length;
			WORD reserved;
			GUID guid;
			DWORD payload;
		};
		static constexpr GUID guid = { 0x6d1c9a52, 0x3f0b, 0x4b8e, { 0x9a, 0x11, 0x52, 0x7c, 0x0e, 0x4d, 0x83, 0x2f } };

		OwnReparsePoint(fs::path file, const DWORD tag) : path(std::move(file)), tag(tag) {
			Data data { .tag = tag, .length = sizeof(DWORD), .reserved = 0, .guid = guid, .payload = 1 };
			made = control(FSCTL_SET_REPARSE_POINT, data, sizeof(Data));
		}
		~OwnReparsePoint() {
			// Fails harmlessly when the test replaced or removed the file.
			Data data { .tag = tag, .length = 0, .reserved = 0, .guid = guid, .payload = 0 };
			control(FSCTL_DELETE_REPARSE_POINT, data, REPARSE_GUID_DATA_BUFFER_HEADER_SIZE);
		}
		OwnReparsePoint(const OwnReparsePoint&) = delete;
		OwnReparsePoint& operator=(const OwnReparsePoint&) = delete;

		bool control(const DWORD code, Data& data, const DWORD size) const {
			const HANDLE handle = CreateFileW(
				path.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr
			);
			if (handle == INVALID_HANDLE_VALUE) {
				return false;
			}
			DWORD returned = 0;
			const BOOL done = DeviceIoControl(handle, code, &data, size, nullptr, 0, &returned, nullptr);
			CloseHandle(handle);
			return done;
		}
	};
}

TEST_CASE("import execute: the planned files arrive byte for byte and the import list names them") {
	const Setup setup("happy");
	write_file(setup.effect / "a.blp", blp("a"));
	write_file(setup.effect / "Textures\\Deep\\b.blp", blp(std::string(70000, 'b')));
	write_file(setup.map / "war3map.w3i", bytes_of("info"));
	// A crashed save left this under a name the import uses.
	write_file(setup.map / "a.blp.hivewe-tmp", bytes_of("stale"));
	const auto outside = snapshot(setup.outside);
	const ImportPlan plan = setup.plan({ "a.blp", "Textures\\Deep\\b.blp" });
	REQUIRE(plan.files_to_copy == 3);

	// A map folder path as Map holds it, with a separator at the end.
	const auto result = model_import::execute_import(plan, setup.map / "");
	REQUIRE_MESSAGE(result.has_value(), (result ? std::string() : result.error().message));
	CHECK(
		result->written == std::vector<std::string> { "war3mapImported\\effect.mdx", "a.blp", "Textures\\Deep\\b.blp" }
	);
	CHECK(result->leftovers.empty());
	CHECK(read_bytes(setup.map / "war3mapImported\\effect.mdx") == model_naming({ "a.blp", "Textures\\Deep\\b.blp" }));
	CHECK(read_bytes(setup.map / "a.blp") == blp("a"));
	CHECK(read_bytes(setup.map / "Textures\\Deep\\b.blp") == blp(std::string(70000, 'b')));
	CHECK(read_bytes(setup.map / "war3map.w3i") == bytes_of("info"));
	CHECK(snapshot(setup.map).size() == 7);
	CHECK(snapshot(setup.outside) == outside);

	MapFiles saved;
	{
		const MapWriteCapture capture(saved);
		Imports().save(setup.map);
	}
	const std::vector<u8>& list = saved.at("war3map.imp");
	REQUIRE(list.size() > 8);
	CHECK(list[4] == 3);
	std::set<std::string> names;
	for (std::size_t i = 8; i < list.size();) {
		CHECK(list[i] == 13);
		const auto end = std::find(list.begin() + i + 1, list.end(), u8 { 0 });
		REQUIRE(end != list.end());
		names.emplace(list.begin() + i + 1, end);
		i = static_cast<std::size_t>(end - list.begin()) + 1;
	}
	CHECK(names == std::set<std::string> { "a.blp", "Textures\\Deep\\b.blp", "war3mapImported\\effect.mdx" });
}

TEST_CASE("import execute: a renamed texture leaves the map's file and changes only its name in the model") {
	const Setup setup("rename");
	write_file(setup.effect / "x.blp", blp("mine"));
	write_file(setup.effect / "y.blp", blp("y"));
	write_file(setup.map / "x.blp", blp("theirs"));
	const Bytes source = model_naming({ "x.blp", "y.blp" });
	const ImportPlan plan = setup.plan({ "x.blp", "y.blp" });
	REQUIRE(row_of(plan, "x.blp").target == "x_2.blp");

	REQUIRE(model_import::execute_import(plan, setup.map).has_value());
	CHECK(read_bytes(setup.map / "x.blp") == blp("theirs"));
	CHECK(read_bytes(setup.map / "x_2.blp") == blp("mine"));
	const Bytes written = read_bytes(setup.map / "war3mapImported\\effect.mdx");
	REQUIRE(written.size() == source.size());
	const auto entries = mdx::scan_textures(source);
	for (std::size_t i = 0; i < written.size(); i++) {
		if (i < (*entries)[0].offset + 4 || i >= (*entries)[0].offset + 4 + 260) {
			REQUIRE(written[i] == source[i]);
		}
	}
	CHECK(mdx::scan_textures(written).value()[0].name_bytes == "x_2.blp");
}

TEST_CASE("import execute: replace puts the new content in place and leaves nothing beside it") {
	const Setup setup("replace");
	write_file(setup.effect / "x.blp", blp("mine"));
	write_file(setup.map / "x.blp", blp("theirs"));
	const ImportPlan plan = setup.plan({ "x.blp" }, { { "x.blp", RowAction::replace } });

	const auto result = model_import::execute_import(plan, setup.map);
	REQUIRE(result.has_value());
	CHECK(result->leftovers.empty());
	CHECK(read_bytes(setup.map / "x.blp") == blp("mine"));
	CHECK_FALSE(fs::exists(setup.map / "x.blp.import-old.hivewe-tmp"));
	CHECK_FALSE(fs::exists(setup.map / "x.blp.hivewe-tmp"));
}

TEST_CASE("import execute: after a failed write or rename the map folder is as before") {
	const Setup setup("rollback");
	write_file(setup.effect / "x.blp", blp("mine"));
	write_file(setup.effect / "new\\deeper\\y.blp", blp("y"));
	write_file(setup.effect / "z.blp", blp("z"));
	write_file(setup.map / "x.blp", blp("theirs"));
	write_file(setup.map / "war3mapImported\\kept.blp", blp("kept"));
	// Replaced first, so every later failure comes after a replace.
	const ImportPlan plan = setup.plan({ "x.blp", "new\\deeper\\y.blp", "z.blp" }, { { "x.blp", RowAction::replace } });
	REQUIRE(plan.files_to_copy == 4);
	const auto before = snapshot(setup.root);

	// Four writes.
	for (int nth = 1; nth <= 4; nth++) {
		CAPTURE(nth);
		const auto result = model_import::execute_import(plan, setup.map, failing_create(nth));
		REQUIRE_FALSE(result.has_value());
		CHECK(result.error().message.contains("injected"));
		CHECK(result.error().removed_files == 0);
		CHECK(result.error().not_undone.empty());
		CHECK(snapshot(setup.root) == before);
	}
	// Five renames: the model, the old x aside, x, y and z.
	const std::vector<std::size_t> removed = { 0, 1, 1, 2, 3 };
	for (int nth = 1; nth <= 5; nth++) {
		CAPTURE(nth);
		const auto result = model_import::execute_import(plan, setup.map, failing_move(nth));
		REQUIRE_FALSE(result.has_value());
		CHECK(result.error().message.contains("injected"));
		CHECK(result.error().removed_files == removed[nth - 1]);
		CHECK(result.error().not_undone.empty());
		CHECK(snapshot(setup.root) == before);
	}
	// And the sixth rename does not exist.
	CHECK(model_import::execute_import(plan, setup.map, failing_move(6)).has_value());
}

TEST_CASE("import execute: a source that changed or cannot be read stops the import") {
	const Setup setup("source");
	write_file(setup.effect / "sub\\x.blp", blp("mine"));
	ImportPlan plan = setup.plan({ "sub\\x.blp" });
	const auto before = snapshot(setup.map);

	// Other bytes of the same size: they were never compared with the map and the game.
	write_file(setup.effect / "sub\\x.blp", blp("MINE"));
	auto result = model_import::execute_import(plan, setup.map);
	CHECK_FALSE(result.has_value());
	if (!result) {
		CHECK(result.error().message.contains("changed"));
	}
	CHECK(snapshot(setup.map) == before);
	fs::remove(setup.map / "sub\\x.blp");
	fs::remove(setup.map / "sub");
	fs::remove(setup.map / "war3mapImported\\effect.mdx");
	fs::remove(setup.map / "war3mapImported");

	write_file(setup.effect / "sub\\x.blp", blp("mine, but longer"));
	result = model_import::execute_import(plan, setup.map);
	REQUIRE_FALSE(result.has_value());
	CHECK(result.error().message.contains("changed"));
	CHECK(snapshot(setup.map) == before);

	fs::remove(setup.effect / "sub\\x.blp");
	result = model_import::execute_import(plan, setup.map);
	REQUIRE_FALSE(result.has_value());
	CHECK(result.error().message.contains("cannot be read"));
	CHECK(snapshot(setup.map) == before);

	// An exception from a source ends in an error too.
	plan.rows[1].source->read = []() -> std::expected<Bytes, std::string> {
		throw std::runtime_error("thrown");
	};
	result = model_import::execute_import(plan, setup.map);
	REQUIRE_FALSE(result.has_value());
	CHECK(result.error().message.contains("thrown"));
	CHECK(snapshot(setup.map) == before);
}

TEST_CASE("import execute: a file that appears after the plan is not overwritten") {
	const Setup setup("appears");
	write_file(setup.effect / "new\\x.blp", blp("mine"));
	write_file(setup.effect / "y.blp", blp("y"));
	const ImportPlan plan = setup.plan({ "new\\x.blp", "y.blp" });
	REQUIRE(row_of(plan, "y.blp").state == RowState::will_copy);

	write_file(setup.map / "y.blp", blp("someone else's"));
	const auto before = snapshot(setup.root);
	const auto result = model_import::execute_import(plan, setup.map);
	CHECK_FALSE(result.has_value());
	CHECK(read_bytes(setup.map / "y.blp") == blp("someone else's"));
	CHECK(snapshot(setup.root) == before);
	if (!result) {
		CHECK(result.error().removed_files == 2);
		CHECK(result.error().not_undone.empty());
	}
}

TEST_CASE("import execute: what cannot be undone is reported") {
	const Setup setup("undo_fails");
	write_file(setup.effect / "x.blp", blp("mine"));
	write_file(setup.effect / "y.blp", blp("y"));
	write_file(setup.map / "x.blp", blp("theirs"));
	const ImportPlan plan = setup.plan({ "x.blp", "y.blp" }, { { "x.blp", RowAction::replace } });

	// Renames: the model, x aside, x, then y fails, then putting x back fails.
	ImportFileOps ops = model_import::windows_file_ops();
	ops.move_file = [real = ops.move_file, count = std::make_shared<int>(0)](const fs::path& from, const fs::path& to)
		-> std::expected<void, std::string> {
		if (++*count >= 4) {
			return std::unexpected("injected");
		}
		return real(from, to);
	};
	ops.delete_file = [real = ops.delete_file](const fs::path& file) -> std::expected<void, std::string> {
		if (file.filename() == "effect.mdx") {
			return std::unexpected("held");
		}
		return real(file);
	};
	const auto result = model_import::execute_import(plan, setup.map, ops);
	REQUIRE_FALSE(result.has_value());
	CHECK(result.error().removed_files == 1);
	REQUIRE(result.error().not_undone.size() == 2);
	CHECK(result.error().not_undone[0].contains("x.blp.import-old.hivewe-tmp"));
	CHECK(result.error().not_undone[1].contains("effect.mdx"));
	// The previous content is still there, and the next replace does not destroy it.
	CHECK(read_bytes(setup.map / "x.blp.import-old.hivewe-tmp") == blp("theirs"));
	CHECK_FALSE(fs::exists(setup.map / "y.blp"));
	CHECK_FALSE(fs::exists(setup.map / "y.blp.hivewe-tmp"));
}

TEST_CASE("import execute: a replaced file that cannot be deleted afterwards is listed") {
	const Setup setup("leftover");
	write_file(setup.effect / "x.blp", blp("mine"));
	write_file(setup.map / "x.blp", blp("theirs"));
	const ImportPlan plan = setup.plan({ "x.blp" }, { { "x.blp", RowAction::replace } });
	ImportFileOps ops = model_import::windows_file_ops();
	ops.delete_file = [real = ops.delete_file](const fs::path& file) -> std::expected<void, std::string> {
		if (file.native().ends_with(L".import-old.hivewe-tmp")) {
			return std::unexpected("held");
		}
		return real(file);
	};
	const auto result = model_import::execute_import(plan, setup.map, ops);
	REQUIRE(result.has_value());
	CHECK(result->leftovers == std::vector<std::string> { "x.blp.import-old.hivewe-tmp" });
	CHECK(read_bytes(setup.map / "x.blp") == blp("mine"));
	CHECK(read_bytes(setup.map / "x.blp.import-old.hivewe-tmp") == blp("theirs"));

	// It is in the way of the next replace, which would otherwise lose it.
	write_file(setup.effect / "x.blp", blp("third"));
	check_refused(setup, setup.plan({ "x.blp" }, { { "x.blp", RowAction::replace } }), "x.blp.import-old.hivewe-tmp");
}

TEST_CASE("import execute: a read-only file is not replaced") {
	const Setup setup("read_only");
	write_file(setup.effect / "x.blp", blp("mine"));
	write_file(setup.map / "x.blp", blp("theirs"));
	const ImportPlan plan = setup.plan({ "x.blp" }, { { "x.blp", RowAction::replace } });
	REQUIRE(SetFileAttributesW((setup.map / "x.blp").c_str(), FILE_ATTRIBUTE_READONLY));
	check_refused(setup, plan, "read-only");
	CHECK((GetFileAttributesW((setup.map / "x.blp").c_str()) & FILE_ATTRIBUTE_READONLY) != 0);
	SetFileAttributesW((setup.map / "x.blp").c_str(), FILE_ATTRIBUTE_NORMAL);
}

TEST_CASE("import execute: folders and files in the way are refused before any write") {
	const Setup setup("in_the_way");
	write_file(setup.effect / "a.blp", blp("a"));
	write_file(setup.effect / "sub\\b.blp", blp("b"));
	const ImportPlan plan = setup.plan({ "a.blp", "sub\\b.blp" });
	REQUIRE(plan.files_to_copy == 3);

	fs::create_directories(setup.map / "sub\\b.blp");
	check_refused(setup, plan, "is a folder");
	fs::remove_all(setup.map / "sub");

	write_file(setup.map / "sub", bytes_of("a file"));
	check_refused(setup, plan, "a file where a folder is needed");

	const auto missing = model_import::execute_import(plan, setup.root / "no map");
	REQUIRE_FALSE(missing.has_value());
	CHECK_FALSE(fs::exists(setup.root / "no map"));
	CHECK_FALSE(model_import::execute_import(plan, {}).has_value());
}

TEST_CASE("import execute: nothing is written through a link in the map folder") {
	const Setup setup("links");
	write_file(setup.effect / "a.blp", blp("a"));
	write_file(setup.effect / "linked\\b.blp", blp("b"));
	const ImportPlan plan = setup.plan({ "a.blp", "linked\\b.blp" });
	REQUIRE(row_of(plan, "linked\\b.blp").copy);

	const fs::path junction = setup.map / "linked";
	if (make_junction(junction, setup.outside)) {
		check_refused(setup, plan, "link");
		CHECK(snapshot(setup.outside).size() == 1);

		// A junction at the destination itself.
		fs::remove(junction);
		REQUIRE(make_junction(setup.map / "a.blp", setup.outside));
		check_refused(setup, plan, "link");
		fs::remove(setup.map / "a.blp");

		// The map folder itself may be a link.
		const fs::path through = setup.root / "map link";
		REQUIRE(make_junction(through, setup.map));
		CHECK(model_import::execute_import(plan, through).has_value());
		CHECK(read_bytes(setup.map / "linked\\b.blp") == blp("b"));
		fs::remove(through);
		fs::remove_all(setup.map);
		fs::create_directories(setup.map);
	} else {
		WARN_MESSAGE(false, "skipped: no junction could be made");
	}

	std::error_code ec;
	fs::create_symlink(setup.outside / "sentinel.blp", setup.map / "a.blp", ec);
	if (!ec) {
		check_refused(setup, plan, "link");
		fs::remove(setup.map / "a.blp");
	} else {
		MESSAGE("skipped: no file symlink without the privilege");
	}
	CHECK(read_bytes(setup.outside / "sentinel.blp") == blp("sentinel"));
}

TEST_CASE("import execute: a plan that leaves the allowlist is refused") {
	const Setup setup("forged");
	write_file(setup.effect / "a.blp", blp("a"));
	const ImportPlan good = setup.plan({ "a.blp" });
	for (const std::string target :
		 { "..\\outside\\evil.blp", "war3map.w3i", "a.blp:stream", "C:\\evil.blp", "", "a.exe", "x.hivewe-tmp", "effect.mdx" }) {
		CAPTURE(target);
		ImportPlan plan = good;
		plan.rows[1].target = target;
		check_refused(setup, plan, "may not be written");
	}
	ImportPlan twice = good;
	twice.rows.push_back(twice.rows[1]);
	twice.rows.back().target = "A.BLP";
	check_refused(setup, twice, "two files");

	ImportPlan nested = good;
	nested.rows[1].kind = model_import::RowKind::nested_model;
	check_refused(setup, nested, "not a file");

	ImportPlan no_source = good;
	no_source.rows[1].source.reset();
	check_refused(setup, no_source, "not a file");

	// A child model may only go where a model may.
	ImportPlan child = good;
	child.rows[1].kind = model_import::RowKind::child_model;
	check_refused(setup, child, "may not be written");
}

TEST_CASE("import execute: child models and their textures arrive patched, all of them or none") {
	const Setup setup("children");
	const Bytes first = model_calling({ "sub\\grand.mdl" }, { "first.blp" });
	const Bytes second = model_calling({});
	const Bytes grand = model_calling({}, { "grand.blp" });
	const Bytes root = model_calling({ "first.mdl", "second.mdl" });
	write_file(setup.effect / "first.mdx", first);
	write_file(setup.effect / "second.mdx", second);
	write_file(setup.effect / "sub\\grand.mdx", grand);
	write_file(setup.effect / "first.blp", blp("first"));
	write_file(setup.effect / "grand.blp", blp("grand"));
	// Other files at the grandchild's and a texture's paths, so two models are patched.
	write_file(setup.map / "sub\\grand.mdx", bytes_of("the map's model"));
	write_file(setup.map / "grand.blp", blp("theirs"));
	const ImportPlan plan = setup.plan_model(root);
	REQUIRE(plan.files_to_copy == 6);
	const auto before = snapshot(setup.root);

	// Six renames, one per file.
	for (int nth = 1; nth <= 6; nth++) {
		CAPTURE(nth);
		const auto result = model_import::execute_import(plan, setup.map, failing_move(nth));
		REQUIRE_FALSE(result.has_value());
		CHECK(result.error().removed_files == static_cast<std::size_t>(nth - 1));
		CHECK(result.error().not_undone.empty());
		CHECK(snapshot(setup.root) == before);
	}

	// A nested_model row is never written, whatever it says.
	ImportPlan forged = plan;
	const auto child = std::ranges::find(forged.rows, "second.mdx", &ImportRow::key);
	REQUIRE(child != forged.rows.end());
	child->kind = model_import::RowKind::nested_model;
	check_refused(setup, forged, "not a file");

	const auto result = model_import::execute_import(plan, setup.map);
	REQUIRE_MESSAGE(result.has_value(), (result ? std::string() : result.error().message));
	CHECK(
		result->written
		== std::vector<std::string> { "war3mapImported\\effect.mdx", "first.mdx", "first.blp", "sub\\grand_2.mdx", "grand_2.blp",
									  "second.mdx" }
	);
	CHECK(read_bytes(setup.map / "war3mapImported\\effect.mdx") == root);
	CHECK(read_bytes(setup.map / "second.mdx") == second);
	CHECK(read_bytes(setup.map / "first.blp") == blp("first"));
	CHECK(read_bytes(setup.map / "grand_2.blp") == blp("grand"));
	CHECK(read_bytes(setup.map / "sub\\grand.mdx") == bytes_of("the map's model"));
	CHECK(read_bytes(setup.map / "grand.blp") == blp("theirs"));

	// Only the renamed names differ from the sources.
	const Bytes first_written = read_bytes(setup.map / "first.mdx");
	REQUIRE(first_written.size() == first.size());
	const auto references = mdx::scan_model_references(first);
	REQUIRE(references.has_value());
	const std::size_t name_at = references->front().name_offset;
	for (std::size_t i = 0; i < first.size(); i++) {
		if (i < name_at || i >= name_at + 256) {
			REQUIRE(first_written[i] == first[i]);
		}
	}
	CHECK(mdx::scan_model_references(first_written).value().front().name_bytes == "sub\\grand_2.mdl");
	CHECK(mdx::scan_textures(read_bytes(setup.map / "sub\\grand_2.mdx")).value().front().name_bytes == "grand_2.blp");
}

TEST_CASE("import execute: a child model that changed after the plan stops the import") {
	const Setup setup("child_changed");
	Bytes child = model_calling({ "grand.mdl" });
	write_file(setup.effect / "child.mdx", child);
	write_file(setup.effect / "grand.mdx", model_calling({}));
	// One plan whose child is written as read, one whose child is patched.
	const ImportPlan plain = setup.plan_model(model_calling({ "child.mdl" }));
	write_file(setup.map / "grand.mdx", bytes_of("the map's model"));
	const ImportPlan patched = setup.plan_model(model_calling({ "child.mdl" }));
	const auto before = snapshot(setup.map);

	child.back() ^= 1;
	write_file(setup.effect / "child.mdx", child);
	for (const ImportPlan* plan : { &plain, &patched }) {
		const auto result = model_import::execute_import(*plan, setup.map);
		REQUIRE_FALSE(result.has_value());
		CHECK(result.error().message.contains("changed"));
		CHECK(snapshot(setup.map) == before);
	}

	// Cut so short that the name to patch is outside it.
	child.resize(20);
	write_file(setup.effect / "child.mdx", child);
	const auto result = model_import::execute_import(patched, setup.map);
	REQUIRE_FALSE(result.has_value());
	CHECK(result.error().message.contains("cannot be read"));
	CHECK(snapshot(setup.map) == before);
}

TEST_CASE("import execute: a path that would reach MAX_PATH is refused") {
	const Setup setup("long");
	// The texture's temporary file is at 259 characters with a name of `fits` characters.
	constexpr std::size_t fits = 60;
	constexpr std::size_t suffix = std::string_view(".hivewe-tmp").size();
	const std::size_t root_length = 259 - suffix - 1 - fits;
	const std::size_t base_length = fs::absolute(setup.root).native().size();
	REQUIRE(root_length > base_length + 1);
	const fs::path map = setup.root / std::string(root_length - base_length - 1, 'm');
	REQUIRE(fs::absolute(map).native().size() == root_length);
	fs::create_directories(map);

	const Hierarchy game;
	const auto plan_for = [&](const std::size_t length, const bool replace) {
		const std::string name = std::string(length - 4, 'n') + ".blp";
		write_file(setup.effect / name, blp("mine"));
		ImportRequest request;
		request.model_name = "m.mdx";
		request.model_bytes = model_naming({ name });
		request.model_folder = "";
		request.source = model_import::folder_file_source(setup.effect);
		if (replace) {
			request.actions[name] = RowAction::replace;
		}
		auto result = model_import::plan_import(request, model_import::hierarchy_lookup(map, game));
		REQUIRE(result.has_value());
		return std::move(*result);
	};

	const auto too_long = model_import::execute_import(plan_for(fits + 1, false), map);
	REQUIRE_FALSE(too_long.has_value());
	CHECK(too_long.error().message.contains("too long"));
	CHECK(snapshot(map).empty());
	CHECK(model_import::execute_import(plan_for(fits, false), map).has_value());
	fs::remove(map / "m.mdx");

	// Replacing needs a name that is 11 characters longer.
	for (const std::size_t length : { fits - 10, fits - 11 }) {
		CAPTURE(length);
		const std::string name = std::string(length - 4, 'n') + ".blp";
		write_file(map / name, blp("theirs"));
		const auto result = model_import::execute_import(plan_for(length, true), map);
		CHECK(result.has_value() == (length == fits - 11));
		CHECK(read_bytes(map / name) == blp(length == fits - 11 ? "mine" : "theirs"));
		fs::remove(map / name);
		fs::remove(map / "m.mdx");
	}
}

TEST_CASE("import execute: only a name surrogate reparse point counts as a link") {
	const Setup setup("reparse");
	// Not Microsoft's, not a name surrogate: like a cloud placeholder, the file or folder itself.
	constexpr DWORD plain_tag = 0x00000F17;
	constexpr DWORD plain_folder_tag = 0x10000F17;
	constexpr DWORD surrogate_tag = 0x20000F17;
	static_assert(!IsReparseTagNameSurrogate(plain_tag) && !IsReparseTagNameSurrogate(plain_folder_tag));
	static_assert(IsReparseTagNameSurrogate(surrogate_tag));
	// What Windows answers when it will not touch a file or folder because of such a tag (seen on Server 2022).
	const std::string unserved_tag_error = std::format("Windows error {}", ERROR_CANT_ACCESS_FILE);

	SUBCASE("a file in the model folder") {
		write_file(setup.effect / "plain.blp", blp("plain"));
		write_file(setup.effect / "surrogate.blp", blp("surrogate"));
		const OwnReparsePoint plain(setup.effect / "plain.blp", plain_tag);
		const OwnReparsePoint surrogate(setup.effect / "surrogate.blp", surrogate_tag);
		if (!plain.made || !surrogate.made) {
			WARN_MESSAGE(false, "skipped: no reparse point could be made");
			return;
		}
		const ImportPlan plan = setup.plan({ "plain.blp", "surrogate.blp" });
		// No driver serves the tag, so the file cannot be read here; it is not refused as a link.
		CHECK(row_of(plan, "plain.blp").state != RowState::bad_path);
		CHECK(row_of(plan, "surrogate.blp").state == RowState::bad_path);
	}

	SUBCASE("a replaced file in the map") {
		write_file(setup.effect / "x.blp", blp("mine"));
		write_file(setup.map / "x.blp", blp("theirs"));
		{
			const OwnReparsePoint surrogate(setup.map / "x.blp", surrogate_tag);
			if (!surrogate.made) {
				WARN_MESSAGE(false, "skipped: no reparse point could be made");
				return;
			}
			check_refused(setup, setup.plan({ "x.blp" }, { { "x.blp", RowAction::replace } }), "link");
		}
		const auto before = snapshot(setup.root);
		std::optional<OwnReparsePoint> plain(std::in_place, setup.map / "x.blp", plain_tag);
		REQUIRE(plain->made);
		const auto result = model_import::execute_import(setup.plan({ "x.blp" }, { { "x.blp", RowAction::replace } }), setup.map);
		// Not refused as a link, so the rename is tried. Whether Windows renames a file whose tag no driver serves differs between
		// versions.
		if (result) {
			CHECK(read_bytes(setup.map / "x.blp") == blp("mine"));
		} else {
			CHECK(result.error().message == "x.blp cannot be replaced: " + unserved_tag_error);
			CHECK(result.error().removed_files == 1);
			CHECK(result.error().not_undone.empty());
			// The old file can only be read without the reparse point.
			plain.reset();
			CHECK(snapshot(setup.root) == before);
		}
	}

	SUBCASE("a folder in the model folder and in the map") {
		fs::create_directories(setup.effect / "cloud");
		fs::create_directories(setup.map / "cloud");
		const auto before = snapshot(setup.map);
		const OwnReparsePoint source(setup.effect / "cloud", plain_folder_tag);
		std::optional<OwnReparsePoint> destination(std::in_place, setup.map / "cloud", plain_folder_tag);
		std::ofstream source_file(setup.effect / "cloud" / "x.blp", std::ios::binary);
		source_file << "BLP1mine";
		source_file.close();
		if (!source.made || !destination->made || !source_file.good()) {
			MESSAGE("skipped: no folder with a reparse point of our own and a file in it could be made");
			return;
		}
		const ImportPlan plan = setup.plan({ "cloud\\x.blp" });
		CHECK(row_of(plan, "cloud\\x.blp").state == RowState::will_copy);
		const auto result = model_import::execute_import(plan, setup.map);
		// As above: Windows may refuse to work in such a folder, but it is not refused as a link.
		if (result) {
			CHECK(read_bytes(setup.map / "cloud" / "x.blp") == blp("mine"));
			fs::remove(setup.map / "cloud" / "x.blp");
		} else {
			CAPTURE(result.error().message);
			CHECK(result.error().message.contains(unserved_tag_error));
			CHECK(result.error().not_undone.empty());
			destination.reset();
			CHECK(snapshot(setup.map) == before);
		}
		fs::remove(setup.effect / "cloud" / "x.blp");
	}
}

// Effect packs, step 2 brief D: Import to Map of a model inside a .wmpack, into a copy of the shipped test map.

namespace {
	/// The shipped test map, copied into the setup's map folder. The original is only read.
	void copy_test_map(const Setup& setup) {
		const fs::path original = fs::path(__FILE__).parent_path().parent_path() / "data" / "test map";
		REQUIRE(fs::is_regular_file(original / "war3map.w3i"));
		fs::copy(original, setup.map, fs::copy_options::recursive | fs::copy_options::overwrite_existing);
	}

	/// The Model Editor's path to a plan: the entry is read, then the production planner runs.
	std::expected<ImportPlan, std::string> plan_pack(const Setup& setup, const fs::path& path, std::map<std::string, RowAction> actions = {}) {
		const Hierarchy game;
		ImportRequest request;
		request.actions = std::move(actions);
		const auto read = model_import::read_pack_model(path, request);
		REQUIRE(read.has_value());
		if (!*read) {
			return std::unexpected(read->error());
		}
		return model_import::plan_import(request, model_import::hierarchy_lookup(setup.map, game));
	}

	/// The files an import added to or changed in a folder. Nothing may have gone away.
	std::set<std::wstring> changed_files(const std::map<std::wstring, std::string>& before, const std::map<std::wstring, std::string>& after) {
		std::set<std::wstring> changed;
		for (const auto& [name, content] : after) {
			const auto found = before.find(name);
			if (content != "<folder>" && (found == before.end() || found->second != content)) {
				changed.insert(name);
			}
		}
		for (const auto& [name, content] : before) {
			CHECK(after.contains(name));
		}
		return changed;
	}

	/// Root model "fx\Shot.mdx" with a stored and a compressed texture and a child model that has its own texture.
	struct PackedEffect {
		Bytes child = model_calling({}, { "c.blp" });
		Bytes root = model_calling({ "Fx\\Child.mdl" }, { "a.blp", "Textures\\Deep\\b.blp", "beside.blp" });
		Bytes a = blp("packed a");
		Bytes b = blp(std::string(70000, 'b'));
		Bytes c = blp("packed c");

		std::vector<wmpack_build::Item> items() const {
			wmpack_build::Item compressed = wmpack_build::zlib_item(wmpack_build::deflate_bytes(b), b);
			compressed.name = "textures/deep/B.blp";
			compressed.format = "BLP1";
			return { wmpack_build::model_item("fx/Shot.mdx", root), wmpack_build::blp_item("a.blp", a), compressed,
				wmpack_build::model_item("fx\\child.mdx", child), wmpack_build::blp_item("c.blp", c) };
		}

		/// The pack, and beside it files of the same names that must never be read.
		fs::path write(const Setup& setup, const std::vector<wmpack_build::Item>& entries) const {
			const fs::path file = setup.effect / "effect.wmpack";
			write_file(file, wmpack_build::build(entries));
			for (const char* decoy : { "a.blp", "c.blp", "beside.blp", "Textures\\Deep\\b.blp", "fx\\a.blp", "fx\\beside.blp" }) {
				write_file(setup.effect / decoy, blp("beside the pack"));
			}
			write_file(setup.effect / "Fx\\Child.mdx", model_naming({ "beside.blp" }));
			return file;
		}
	};

	/// A rewrite, with a write time the pack did not have before.
	void rewrite_pack(const fs::path& file, const Bytes& bytes) {
		const auto written = fs::last_write_time(file);
		write_file(file, bytes);
		fs::last_write_time(file, written + std::chrono::seconds(10));
	}
}

TEST_CASE("import execute: a model from an effect pack arrives in a map copy with the pack's files byte for byte") {
	const Setup setup("pack happy");
	copy_test_map(setup);
	const PackedEffect effect;
	const fs::path pack = effect.write(setup, effect.items());
	const auto beside = snapshot(setup.effect);
	const auto before = snapshot(setup.map);

	const ImportPlan plan = plan_pack(setup, pack / "fx" / "Shot.mdx").value();
	CHECK(row_of(plan, "beside.blp").state == RowState::missing);
	const auto result = model_import::execute_import(plan, setup.map);
	REQUIRE_MESSAGE(result.has_value(), (result ? std::string() : result.error().message));
	CHECK(result->leftovers.empty());
	CHECK(changed_files(before, snapshot(setup.map))
		== std::set<std::wstring> { L"war3mapImported\\Shot.mdx", L"a.blp", L"Textures\\Deep\\b.blp", L"Fx\\Child.mdx", L"c.blp" });
	CHECK(read_bytes(setup.map / "war3mapImported\\Shot.mdx") == effect.root);
	CHECK(read_bytes(setup.map / "a.blp") == effect.a);
	CHECK(read_bytes(setup.map / "Textures\\Deep\\b.blp") == effect.b);
	CHECK(read_bytes(setup.map / "Fx\\Child.mdx") == effect.child);
	CHECK(read_bytes(setup.map / "c.blp") == effect.c);
	CHECK(snapshot(setup.effect) == beside);

	MapFiles saved;
	{
		const MapWriteCapture capture(saved);
		Imports().save(setup.map);
	}
	const std::vector<u8>& list = saved.at("war3map.imp");
	const std::string_view names(reinterpret_cast<const char*>(list.data()), list.size());
	CHECK(names.contains("war3mapImported\\Shot.mdx"));
	CHECK(names.contains("Textures\\Deep\\b.blp"));

	// The same model again, with the entry spelled .mdl: everything is there already.
	const ImportPlan again = plan_pack(setup, pack / "fx" / "SHOT.mdl").value();
	CHECK(again.files_to_copy == 0);
	CHECK(row_of(again, "a.blp").state == RowState::same_in_map);
}

TEST_CASE("import execute: an effect pack's files that collide with the map's follow the picked action") {
	const PackedEffect effect;
	for (const std::optional<RowAction> action : { std::optional<RowAction>(), std::optional(RowAction::replace), std::optional(RowAction::skip) }) {
		const Setup setup("pack collision");
		copy_test_map(setup);
		write_file(setup.map / "a.blp", blp("the map's"));
		const fs::path pack = effect.write(setup, effect.items());
		const auto before = snapshot(setup.map);

		std::map<std::string, RowAction> actions;
		if (action) {
			actions["a.blp"] = *action;
		}
		const ImportPlan plan = plan_pack(setup, pack / "fx" / "Shot.mdx", actions).value();
		const ImportRow& row = row_of(plan, "a.blp");
		CHECK(row.state == RowState::other_file);
		REQUIRE(model_import::execute_import(plan, setup.map).has_value());
		const Bytes model = read_bytes(setup.map / "war3mapImported\\Shot.mdx");
		if (action == RowAction::replace) {
			CHECK(read_bytes(setup.map / "a.blp") == effect.a);
			CHECK(model == effect.root);
		} else if (action == RowAction::skip) {
			CHECK(read_bytes(setup.map / "a.blp") == blp("the map's"));
			CHECK(model == effect.root);
		} else {
			CHECK(row.target != row.path);
			CHECK(read_bytes(setup.map / "a.blp") == blp("the map's"));
			CHECK(read_bytes(setup.map / row.target) == effect.a);
			CHECK(model != effect.root);
		}
		// Only a replace changes a file the map had.
		CHECK((snapshot(setup.map).at(L"a.blp") == before.at(L"a.blp")) == (action != RowAction::replace));
	}
}

TEST_CASE("import execute: a damaged entry of an effect pack is left out, the same way every time") {
	const Setup setup("pack damaged entry");
	copy_test_map(setup);
	const PackedEffect effect;
	std::vector<wmpack_build::Item> entries = effect.items();
	entries[1].crc ^= 1; // a.blp
	const fs::path pack = effect.write(setup, entries);
	const auto before = snapshot(setup.map);

	const auto first = plan_pack(setup, pack / "fx" / "Shot.mdx");
	const auto second = plan_pack(setup, pack / "fx" / "Shot.mdx");
	CHECK(row_of(first.value(), "a.blp").state == RowState::unreadable);
	CHECK(row_of(first.value(), "a.blp").note == "The file in the effect pack cannot be used (crc_mismatch).");
	CHECK_FALSE(row_of(first.value(), "a.blp").copy);
	CHECK(model_import::same_plan(first, second));
	REQUIRE(model_import::execute_import(*second, setup.map).has_value());
	CHECK(changed_files(before, snapshot(setup.map))
		== std::set<std::wstring> { L"war3mapImported\\Shot.mdx", L"Textures\\Deep\\b.blp", L"Fx\\Child.mdx", L"c.blp" });
}

TEST_CASE("import execute: an effect pack or entry that cannot be read plans nothing and says why") {
	const Setup setup("pack refused");
	copy_test_map(setup);
	const PackedEffect effect;
	const fs::path pack = effect.write(setup, effect.items());
	const auto before = snapshot(setup.map);
	const auto fails_with = [&](const fs::path& path, const std::string& mentions, const model_import::ImportLimits& limits = {}) {
		ImportRequest request;
		request.limits = limits;
		request.model_bytes = bytes_of("left over");
		request.model_folder = "kept";
		request.actions["a.blp"] = RowAction::skip;
		const auto read = model_import::read_pack_model(path, request);
		REQUIRE(read.has_value());
		REQUIRE_FALSE(read->has_value());
		CAPTURE(read->error());
		CHECK(read->error().contains(mentions));
		CHECK(request.model_bytes.empty());
		CHECK_FALSE(static_cast<bool>(request.source.find));
		CHECK(request.model_folder == "kept");
		CHECK(request.actions.size() == 1);
		return read->error();
	};

	fails_with(pack / "fx" / "Missing.mdx", "the model is not in the effect pack");
	fails_with(pack / "a.blp", "the model is not in the effect pack"); // a texture
	fails_with(pack / "", "bare pack path");
	fails_with(setup.effect / "gone.wmpack" / "Shot.mdx", "the effect pack cannot be read");
	const std::uint64_t inflated = wmpack_inflate_count();
	model_import::ImportLimits small;
	small.model = 4;
	fails_with(pack / "fx" / "Shot.mdx", "the model is larger than 4 bytes", small);
	CHECK(wmpack_inflate_count() == inflated);

	const Bytes whole = wmpack_build::build(effect.items());
	write_file(setup.effect / "halved.wmpack", Bytes(whole.begin(), whole.begin() + whole.size() / 2));
	fails_with(setup.effect / "halved.wmpack" / "fx" / "Shot.mdx", "(size_mismatch)");
	write_file(setup.effect / "short.wmpack", Bytes(whole.begin(), whole.begin() + 10));
	fails_with(setup.effect / "short.wmpack" / "fx" / "Shot.mdx", "(short_file)");
	write_file(setup.effect / "text.wmpack", bytes_of(std::string(100, 't')));
	fails_with(setup.effect / "text.wmpack" / "fx" / "Shot.mdx", "(bad_magic)");

	std::vector<wmpack_build::Item> broken = effect.items();
	broken[0].crc ^= 1;
	write_file(setup.effect / "broken.wmpack", wmpack_build::build(broken));
	const fs::path broken_model = setup.effect / "broken.wmpack" / "fx" / "Shot.mdx";
	const std::string once = fails_with(broken_model, "the model in the effect pack cannot be used (crc_mismatch)");
	CHECK(fails_with(broken_model, "crc_mismatch") == once);

	// A model entry cut short inside the model: it is read, and the planner refuses it.
	for (const std::size_t kept : { std::size_t { 0 }, std::size_t { 3 }, std::size_t { 17 }, effect.root.size() - 5 }) {
		const std::string name = "cut" + std::to_string(kept) + ".wmpack";
		write_file(setup.effect / name,
			wmpack_build::build({ wmpack_build::model_item("Shot.mdx", Bytes(effect.root.begin(), effect.root.begin() + kept)) }));
		const auto plan = plan_pack(setup, setup.effect / name / "Shot.mdx");
		CAPTURE(kept);
		REQUIRE_FALSE(plan.has_value());
		CAPTURE(plan.error());
		CHECK(plan.error().contains("the model cannot be read"));
	}
	CHECK(snapshot(setup.map) == before);

	// A folder named like a pack holds loose files, and a loose path is no pack path: the request is not touched.
	write_file(setup.effect / "folder.wmpack" / "Shot.mdx", effect.root);
	for (const fs::path& loose : { setup.effect / "folder.wmpack" / "Shot.mdx", setup.effect / "Shot.mdx" }) {
		ImportRequest request;
		request.model_name = "kept.mdx";
		request.model_bytes = bytes_of("kept");
		CHECK_FALSE(model_import::read_pack_model(loose, request).has_value());
		CHECK(request.model_name == "kept.mdx");
		CHECK(request.model_bytes == bytes_of("kept"));
	}
}

TEST_CASE("import execute: an effect pack that changes or goes away after the plan leaves the map as it was") {
	const Setup setup("pack changed");
	copy_test_map(setup);
	PackedEffect effect;
	const fs::path pack = effect.write(setup, effect.items());
	const auto before = snapshot(setup.map);
	const auto plan = plan_pack(setup, pack / "fx" / "Shot.mdx");
	REQUIRE(plan.has_value());

	// A failed rename at any point undoes the import.
	for (int nth = 1; nth <= 5; nth++) {
		CAPTURE(nth);
		const auto failed = model_import::execute_import(*plan, setup.map, failing_move(nth));
		REQUIRE_FALSE(failed.has_value());
		CHECK(failed.error().not_undone.empty());
		CHECK(snapshot(setup.map) == before);
	}

	// A repack with other content of the same size.
	effect.a = blp("PACKED A");
	rewrite_pack(pack, wmpack_build::build(effect.items()));
	const auto result = model_import::execute_import(*plan, setup.map);
	REQUIRE_FALSE(result.has_value());
	CHECK(result.error().message.contains("pack_changed"));
	CHECK(snapshot(setup.map) == before);
	const auto fresh = plan_pack(setup, pack / "fx" / "Shot.mdx");
	REQUIRE(fresh.has_value());
	CHECK_FALSE(model_import::same_plan(plan, fresh));

	// Cut short, then gone.
	const Bytes whole = wmpack_build::build(effect.items());
	rewrite_pack(pack, Bytes(whole.begin(), whole.begin() + whole.size() / 2));
	CHECK_FALSE(model_import::execute_import(*fresh, setup.map).has_value());
	fs::remove(pack);
	CHECK_FALSE(model_import::execute_import(*fresh, setup.map).has_value());
	CHECK_FALSE(plan_pack(setup, pack / "fx" / "Shot.mdx").has_value());
	CHECK(snapshot(setup.map) == before);
}

TEST_CASE("import execute: no name inside an effect pack leads a write out of the map folder") {
	const Setup setup("pack hostile");
	copy_test_map(setup);
	const auto outside = snapshot(setup.outside);
	std::size_t number = 0;

	// Names the pack format itself refuses: the pack is not opened.
	for (const std::string name :
		{ "..\\evil.mdx", "fx/../../evil.mdx", "C:\\evil.mdx", "\\\\server\\share\\evil.mdx", "\\evil.mdx", "a.mdx:stream" }) {
		CAPTURE(name);
		const fs::path file = setup.effect / ("refused" + std::to_string(number++) + ".wmpack");
		write_file(file, wmpack_build::build({ wmpack_build::model_item(name, model_naming({})) }));
		ImportRequest request;
		const auto read = model_import::read_pack_model(file / "Shot.mdx", request);
		REQUIRE(read.has_value());
		REQUIRE_FALSE(read->has_value());
		CHECK(read->error().contains("(bad_name)"));
	}

	// Names the format allows but a map must not take as they are.
	const std::vector<std::string> names { "war3map.mdx", "war3mapUnits.mdx", "CON.mdx", "aux.v2.mdx", "a<b>|c?d*e\"f.mdx",
		"scripts\\war3map.mdx", " lead.mdx", "...mdx", "x.hivewe-tmp.mdx", std::string(200, 'n') + ".mdx", "\xC3\xBC.mdx" };
	// Textures the pack holds under names the map keeps for itself, and paths out of the map folder that no entry can have.
	const std::vector<std::string> textures { "war3mapMap.blp", "CON.blp", "..\\outside\\sentinel.blp", "C:\\evil.blp" };
	for (const std::string& name : names) {
		CAPTURE(name);
		const fs::path file = setup.effect / ("allowed" + std::to_string(number++) + ".wmpack");
		write_file(file,
			wmpack_build::build({ wmpack_build::model_item(name, model_naming(textures)),
				wmpack_build::blp_item("war3mapMap.blp", blp("hostile")), wmpack_build::blp_item("CON.blp", blp("hostile")) }));
		const auto before = snapshot(setup.map);
		const std::u8string entry(name.begin(), name.end());
		const auto plan = plan_pack(setup, fs::path(file.native() + L"\\" + fs::path(entry).native()));
		REQUIRE_MESSAGE(plan.has_value(), (plan ? std::string() : plan.error()));
		const auto result = model_import::execute_import(*plan, setup.map);
		REQUIRE_MESSAGE(result.has_value(), (result ? std::string() : result.error().message));
		const std::set<std::wstring> changed = changed_files(before, snapshot(setup.map));
		CHECK(changed.size() <= 1);
		for (const std::wstring& written : changed) {
			CHECK(written.starts_with(L"war3mapImported\\"));
			CHECK(written.ends_with(L".mdx"));
		}
		CHECK(snapshot(setup.outside) == outside);
	}
	CHECK_FALSE(fs::exists(setup.root / "evil.mdx"));
	CHECK_FALSE(fs::exists(setup.root / "evil.blp"));
}
