// The flow of a protected build (.claude/plans/protected_build_plan.md step 6). The packer is the fake `wmprotect_stub` and the map's save
// is a stand-in; a queue run by the test stands in for the GUI thread. Nothing opens a window or makes a sound, and everything is written
// below a temporary folder.
#define DOCTEST_CONFIG_USE_STD_HEADERS
#include <doctest/doctest.h>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

import std;
import WmProtectClient;
import WmProtectProcess;
import WmProtectBuild;

namespace fs = std::filesystem;
using namespace wmprotect;
using namespace std::chrono_literals;

namespace {
	constexpr std::wstring_view key_password = L"SENTINEL-key-пароль";
	constexpr std::wstring_view backup_password = L"SENTINEL-backup 🗝";

	std::string utf8(const std::wstring_view text) {
		if (text.empty()) {
			return {};
		}
		std::string out(WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr), '\0');
		WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), static_cast<int>(out.size()), nullptr, nullptr);
		return out;
	}

	std::string read_file(const fs::path& path) {
		std::ifstream file(path, std::ios::binary);
		return std::string(std::istreambuf_iterator<char>(file), {});
	}

	void write_file(const fs::path& path, const std::string_view content) {
		fs::create_directories(path.parent_path());
		std::ofstream(path, std::ios::binary) << content;
	}

	/// Every file and folder below `folder` with its content.
	std::map<std::wstring, std::string> snapshot(const fs::path& folder) {
		std::map<std::wstring, std::string> result;
		for (const auto& entry : fs::recursive_directory_iterator(folder)) {
			result[entry.path().lexically_relative(folder).generic_wstring()] =
				entry.is_directory() ? "<folder>" : read_file(entry.path());
		}
		return result;
	}

	/// The GUI thread of the tests.
	struct Loop {
		std::mutex mutex;
		std::condition_variable condition;
		std::deque<std::function<void()>> tasks;

		Post post() {
			return [this](std::function<void()> task) {
				{
					const std::lock_guard lock(mutex);
					tasks.push_back(std::move(task));
				}
				condition.notify_all();
			};
		}
		bool run_one(const std::chrono::milliseconds wait) {
			std::function<void()> task;
			{
				std::unique_lock lock(mutex);
				if (!condition.wait_for(lock, wait, [this]() { return !tasks.empty(); })) {
					return false;
				}
				task = std::move(tasks.front());
				tasks.pop_front();
			}
			task();
			return true;
		}
		bool run_until(const std::function<bool()>& done, const std::chrono::milliseconds time = 30s) {
			const auto deadline = std::chrono::steady_clock::now() + time;
			while (!done()) {
				if (std::chrono::steady_clock::now() > deadline) {
					return false;
				}
				run_one(5ms);
			}
			return true;
		}
		void drain() {
			while (run_one(300ms)) {}
		}
	};

	struct Fixture {
		// Shell metacharacters, Cyrillic, Chinese and an emoji in every path.
		fs::path root = fs::temp_directory_path() / (L"hivewe build " + std::to_wstring(std::random_device {}()) + L" Ж & ^%!;'()");
		// The stub packer's own folder has no ';': a packer in such a folder is refused (the real one cannot run there).
		fs::path packers = fs::temp_directory_path() / (L"hivewe build packers " + std::to_wstring(std::random_device {}()) + L" Ж & ^%!'()");
		fs::path map = root / L"maps" / L"Карта 地图 🧪 & x.w3x";
		fs::path startup = root / L"data" / L"test map";
		fs::path temp = root / L"temp";
		fs::path target = root / L"out & (1)" / L"Map 🗺.wmmap";
		fs::path backup = root / L"out & (1)" / L"Map 🗺.wmbak";
		fs::path key = root / L"keys" / L"dev Ключ.wmdevkey";
		fs::path stub = packers / L"packer 🧪" / L"wmprotect.exe";
		std::wstring long_name = std::wstring(80, L'n') + L".blp";

		Loop loop;
		std::vector<BuildStage> stages;
		std::vector<Progress> progress;
		std::vector<BuildResult> results;
		std::function<void(BuildStage)> on_stage;
		int saves = 0;
		fs::path saved_into;
		std::map<std::wstring, std::string> map_before;

		Fixture() {
			root.make_preferred();
			packers.make_preferred();
			fs::create_directories(temp);
			fs::create_directories(startup);
			fs::create_directories(target.parent_path());
			write_file(map / L"war3map.w3i", "info");
			write_file(map / L"war3map.lua", "script");
			write_file(map / L"Импорт" / L"Файл 🗺.blp", "texture");
			write_file(map / L"sub" / L".keep", "kept");
			write_file(map / L"sub" / long_name, "long");
			write_file(map / L".git" / L"objects" / L"ab", "object");
			SetFileAttributesW((map / L".git" / L"objects" / L"ab").c_str(), FILE_ATTRIBUTE_READONLY);
			write_file(map / L".vscode" / L"settings.json", "{}");
			write_file(map / L".hidden", "x");
			write_file(map / L"war3map.w3e.hivewe-tmp", "x");
			write_file(map / L"sub" / L"x.HIVEWE-TMP", "x");
			write_file(key, "key");
			write_file(*project_file_path(map), "{}");
			map_before = snapshot(map);
		}
		~Fixture() {
			std::error_code ec;
			SetFileAttributesW((map / L".git" / L"objects" / L"ab").c_str(), FILE_ATTRIBUTE_NORMAL);
			fs::remove_all(root, ec);
			fs::remove_all(packers, ec);
		}
		Fixture(const Fixture&) = delete;
		Fixture& operator=(const Fixture&) = delete;

		void script(const std::vector<std::string>& lines) {
			fs::create_directories(stub.parent_path());
			if (!fs::exists(stub)) {
				fs::copy_file(fs::path(WMPROTECT_STUB_EXE), stub);
			}
			std::string text;
			for (const std::string& line : lines) {
				text += line + "\n";
			}
			write_file(side(L".script"), text);
		}
		fs::path side(const std::wstring_view suffix) const {
			return fs::path(stub.native() + std::wstring(suffix));
		}
		bool packer_ran() const {
			return fs::exists(side(L".report")) || fs::exists(side(L".stdin"));
		}

		BuildRequest request(const bool with_backup = true) {
			if (!fs::exists(stub)) {
				script({ "oninspect=", "exit=0" });
			}
			return {
				.packer = stub,
				.map_folder = map / L"",
				.startup_map = startup,
				.target = target,
				.backup = with_backup ? std::optional(backup) : std::nullopt,
				.key_file = key,
				.engine_key = EngineKey::test,
				.temp_root = temp,
			};
		}

		/// Stands in for run_sync_save_and_restore: like Map::save it copies the whole map folder and then writes into the copy.
		SaveStep save() {
			return [this](const fs::path& folder) -> std::expected<void, std::string> {
				++saves;
				saved_into = folder;
				fs::copy(map, folder, fs::copy_options::recursive);
				write_file(folder / L"war3map.w3e", "as it is open now");
				return {};
			};
		}

		BuildEvents events() {
			return {
				.stage =
					[this](const BuildStage stage) {
						stages.push_back(stage);
						if (on_stage) {
							on_stage(stage);
						}
					},
				.progress = [this](const Progress& value) { progress.push_back(value); },
				.finished = [this](const BuildResult& result) { results.push_back(result); },
			};
		}

		std::unique_ptr<Build> build(const BuildRequest& asked, SaveStep step = {}) {
			const BuildPasswords passwords { .key = key_password, .backup = backup_password, .backup_repeat = backup_password };
			return std::make_unique<Build>(asked, passwords, step ? std::move(step) : save(), events(), loop.post());
		}

		/// Runs a build to its end.
		BuildResult run(const BuildRequest& asked, SaveStep step = {}) {
			results.clear();
			stages.clear();
			const auto running = build(asked, std::move(step));
			REQUIRE(loop.run_until([&]() { return !results.empty(); }));
			CHECK_FALSE(running->running());
			CHECK(results.size() == 1);
			check_clean(results.front());
			return results.front();
		}

		/// What holds after every build.
		void check_clean(const BuildResult& result) const {
			CHECK(fs::is_empty(temp));
			CHECK(snapshot(map) == map_before);
			for (const std::wstring& text : { result.text, result.details }) {
				CHECK_FALSE(text.contains(L"SENTINEL"));
			}
		}
	};

	std::string path_line(const fs::path& path) {
		return utf8(path.native());
	}

	constexpr std::string_view inspection = "{\"interface\":1,\"packerVersion\":\"0.0.0\",\"protected\":true,\"signatureValid\":true,"
											"\"fingerprint\":\"ABCD-EFGH\",\"signerName\":\"Lufion\"}";
}

TEST_CASE("wmprotect build: a build saves, stages, packs and asks for the signer") {
	Fixture f;
	const std::string left = path_line(f.root / L"out & (1)" / L"Остаток 🧪.tmp");
	f.script({ "oninspect=" + std::string(inspection), "liststage", "err=warning test_engine_key: built with the test key",
			   "err=warning temp_file_left: " + left, "progress=3", "mark=" + path_line(f.target), "exit=0" });
	const BuildResult result = f.run(f.request());

	CHECK((result.status == BuildStatus::success));
	CHECK(result.text.empty());
	CHECK(result.target == f.target);
	CHECK(result.backup == std::optional(f.backup));
	CHECK(result.file_size == std::optional<std::uint64_t>(1));
	CHECK(result.test_key);
	REQUIRE(result.signer.has_value());
	CHECK(result.signer->name == L"Lufion");
	CHECK(result.signer->fingerprint == L"ABCD-EFGH");
	CHECK(result.warnings.size() == 2);
	REQUIRE(result.left_behind.size() == 1);
	CHECK(utf8(result.left_behind[0]) == left);
	CHECK((f.stages
		   == std::vector { BuildStage::saving, BuildStage::staging, BuildStage::packing, BuildStage::inspecting }));
	REQUIRE_FALSE(f.progress.empty());
	CHECK(f.progress.back().total == 3);
	CHECK(f.saves == 1);
	CHECK(f.saved_into.native().starts_with(f.temp.native()));

	// What was packed: the saved map without hidden top level items and temporary files.
	std::set<std::string> staged;
	std::ifstream list(f.side(L".stage"), std::ios::binary);
	for (std::string line; std::getline(list, line);) {
		staged.insert(line);
	}
	const std::set<std::string> expected {
		"war3map.w3i", "war3map.lua", "war3map.w3e", utf8(L"Импорт/Файл 🗺.blp"), "sub/.keep", "sub/" + utf8(f.long_name),
	};
	CHECK(staged == expected);

	// The passwords reached the packer's stdin in prompt order.
	const std::string received = read_file(f.side(L".stdin"));
	const std::string passwords = "\n" + utf8(key_password) + "\n" + utf8(backup_password) + "\n" + utf8(backup_password) + "\n";
	CHECK(received.ends_with(passwords));
	CHECK(received.starts_with("[\"pack\","));
	CHECK(received.contains("\"--kind\",\"map\",\"--engine-key\",\"test\",\"--backup\","));
	CHECK(read_file(f.side(L".inspected")).starts_with("[\"inspect\","));
}

TEST_CASE("wmprotect build: without a backup or a usable inspect answer the build still succeeds") {
	Fixture f;
	f.script({ "oninspect=not json", "exit=0" });
	// Also with the system's temporary folder, as the editor builds.
	BuildRequest asked = f.request(false);
	asked.temp_root.clear();
	const BuildResult result = f.run(asked);
	CHECK(fs::equivalent(f.saved_into.parent_path().parent_path(), fs::temp_directory_path()));
	CHECK_FALSE(fs::exists(f.saved_into.parent_path()));
	CHECK((result.status == BuildStatus::success));
	CHECK_FALSE(result.signer.has_value());
	CHECK_FALSE(result.file_size.has_value());
	CHECK_FALSE(result.backup.has_value());
	const std::string received = read_file(f.side(L".stdin"));
	CHECK(received.ends_with("]\n" + utf8(key_password) + "\n"));
	CHECK_FALSE(received.contains("--backup"));
}

TEST_CASE("wmprotect build: every way the packer fails has its outcome") {
	Fixture f;
	struct Case {
		int exit_code;
		std::string code;
		BuildStatus status;
	};
	const std::vector<Case> cases {
		{ 3, "wrong_password", BuildStatus::wrong_password },
		{ 4, "output_failed", BuildStatus::target_in_use },
		{ 4, "target_not_replaced", BuildStatus::target_not_replaced },
		{ 3, "no_release_key", BuildStatus::no_release_key },
		{ 6, "internal", BuildStatus::packer_broken },
		{ 1, "", BuildStatus::packer_broken },
		{ 99, "", BuildStatus::packer_broken },
		{ 1, "usage", BuildStatus::failed },
		{ 2, "input_link", BuildStatus::failed },
		{ 3, "bad_key_file", BuildStatus::failed },
		{ 4, "output_exists", BuildStatus::failed },
		{ 5, "auth_failed", BuildStatus::failed },
		{ 4, "something_new", BuildStatus::failed },
	};
	const std::string left = path_line(f.root / L"Остаток.tmp");
	for (const Case& c : cases) {
		CAPTURE(c.exit_code);
		CAPTURE(c.code);
		std::vector<std::string> script { "stdin", "err=a line of the runtime", "err=warning temp_file_left: " + left };
		if (!c.code.empty()) {
			script.push_back("err=error " + c.code + ": message");
		}
		script.push_back("exit=" + std::to_string(c.exit_code));
		f.script(script);
		const BuildResult result = f.run(f.request());
		CHECK((result.status == c.status));
		if (c.status == BuildStatus::target_in_use) {
			// With a backup the packer's code does not say which of the two files it could not write.
			CHECK(result.text.contains(L"map file or the backup file"));
			CHECK(result.text.contains(L"Nothing was replaced."));
		} else {
			CHECK(result.text == describe_end(Command::pack, c.exit_code, c.code).text);
		}
		CHECK(result.details.contains(L"a line of the runtime"));
		if (!c.code.empty()) {
			CHECK(result.details.contains(L"error " + std::wstring(c.code.begin(), c.code.end()) + L": message"));
		}
		REQUIRE(result.left_behind.size() == 1);
		CHECK(utf8(result.left_behind[0]) == left);
		CHECK_FALSE(result.signer.has_value());
		CHECK_FALSE(fs::exists(f.side(L".inspected")));
	}
	CHECK(describe_end(Command::pack, 4, "target_not_replaced").text
		  == L"The backup was written, but the map file was not replaced because it is in use.");

	// Without a backup only the map file can be the one.
	f.script({ "stdin", "err=error output_failed: message", "exit=4" });
	const BuildResult without_backup = f.run(f.request(false));
	CHECK((without_backup.status == BuildStatus::target_in_use));
	CHECK(without_backup.text == describe_end(Command::pack, 4, "output_failed").text);
}

TEST_CASE("wmprotect build: a packer that cannot be run is a broken packer") {
	Fixture f;
	const BuildRequest asked = f.request();
	write_file(f.stub, "not a program");
	const BuildResult result = f.run(asked);
	CHECK((result.status == BuildStatus::packer_broken));
	CHECK_FALSE(result.text.empty());
}

TEST_CASE("wmprotect build: every refusal comes before the map is saved") {
	Fixture f;
	const auto refused = [&](const BuildRequest& asked, const RefusalReason reason) {
		const BuildResult result = f.run(asked);
		CHECK((result.status == BuildStatus::refused));
		REQUIRE(result.refusal.has_value());
		CHECK((result.refusal->reason == reason));
		CHECK(result.text == build_refusal_text(*result.refusal));
		CHECK(f.saves == 0);
		CHECK(f.stages.empty());
		CHECK_FALSE(f.packer_ran());
		return result;
	};
	const BuildRequest good = f.request();

	BuildRequest asked = good;
	asked.map_folder.clear();
	CHECK(refused(asked, RefusalReason::map).text == L"Save the map to its own folder first.");
	asked.map_folder = f.root / L"never saved";
	refused(asked, RefusalReason::map);
	asked.map_folder = f.startup / L"";
	CHECK((refused(asked, RefusalReason::map).refusal->map == MapProblem::startup_map));

	write_file(f.map.parent_path() / L"warcraft.json", "{\"mapdir\": \"" + utf8(f.map.filename().native()) + "\"}");
	CHECK(refused(good, RefusalReason::map).text == L"This map belongs to a VS Code project. Build the protected map from VS Code.");
	fs::remove(f.map.parent_path() / L"warcraft.json");

	asked = good;
	asked.packer = f.packers / L"wmprotect.bat";
	refused(asked, RefusalReason::packer);
	asked.packer = f.packers / L"none" / L"wmprotect.exe";
	refused(asked, RefusalReason::packer);

	asked = good;
	asked.key_file.clear();
	refused(asked, RefusalReason::key_file_missing);
	asked.key_file = f.root / L"keys" / L"none.wmdevkey";
	refused(asked, RefusalReason::key_file_missing);

	asked = good;
	asked.target = f.map / L"new.wmmap";
	CHECK(refused(asked, RefusalReason::path).text == L"The output file cannot be inside the map folder.");
	write_file(f.target, "the user's own file");
	CHECK((refused(good, RefusalReason::path).refusal->path->problem == PathProblem::would_overwrite));
	CHECK(read_file(f.target) == "the user's own file");
	// Held open without sharing: HiveWE cannot tell what it is.
	{
		const HANDLE held = CreateFileW(f.target.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
		REQUIRE((held != INVALID_HANDLE_VALUE));
		const std::wstring text = refused(good, RefusalReason::path).text;
		CloseHandle(held);
		CHECK(text == L"The output file cannot be read. It may be in use, for example by WarMash. Close it and try again.");
	}
	fs::remove(f.target);
	asked = good;
	asked.temp_root.clear();
	asked.backup = f.target;
	refused(asked, RefusalReason::path);

	const fs::path project = *project_file_path(f.map);
	fs::remove(project);
	refused(good, RefusalReason::project_file_missing);
	write_file(project, "{}");

	// Files that must never be packed, anywhere in the map folder, also behind a junction.
	for (const wchar_t* name : { L"dev.wmdevkey", L".git\\old.WMDEVKEY", L"Импорт\\old.wmbak", L"old.wmmap" }) {
		CAPTURE(utf8(name));
		write_file(f.map / name, "secret");
		f.map_before = snapshot(f.map);
		const BuildResult result = refused(good, RefusalReason::blocking_files);
		REQUIRE(result.refusal->files.size() == 1);
		CHECK(result.refusal->files[0] == fs::path(name));
		CHECK(result.text.contains(name));
		fs::remove(f.map / name);
	}
	const fs::path outside = f.root / L"elsewhere";
	write_file(outside / L"k.wmdevkey", "secret");
	const std::wstring mklink = L"mklink /J \"" + (f.map / L"link").native() + L"\" \"" + outside.native() + L"\" >nul 2>nul";
	REQUIRE(_wsystem(mklink.c_str()) == 0);
	f.map_before = snapshot(f.map);
	CHECK(refused(good, RefusalReason::blocking_files).refusal->files[0] == fs::path(L"link\\k.wmdevkey"));
	fs::remove(f.map / L"link");
	CHECK(fs::exists(outside / L"k.wmdevkey"));
	f.map_before = snapshot(f.map);

	// The key file itself inside the map folder.
	asked = good;
	asked.key_file = f.map / L"mine.wmdevkey";
	write_file(asked.key_file, "key");
	f.map_before = snapshot(f.map);
	CHECK(refused(asked, RefusalReason::path).text == L"The key file is inside the map folder. Move it somewhere else.");
	fs::remove(asked.key_file);
	f.map_before = snapshot(f.map);

	asked = good;
	asked.temp_root = f.map / L"sub";
	const BuildResult inside = f.run(asked);
	CHECK((inside.refusal->reason == RefusalReason::temp_in_map_folder));
	CHECK(f.saves == 0);
}

TEST_CASE("wmprotect build: passwords that cannot be used are refused before the map is saved") {
	Fixture f;
	const BuildRequest asked = f.request();
	const std::wstring too_long(1025, L'a');
	const std::vector<std::pair<BuildPasswords, RefusalReason>> cases {
		{ { .key = L"", .backup = L"b", .backup_repeat = L"b" }, RefusalReason::key_password },
		{ { .key = too_long, .backup = L"b", .backup_repeat = L"b" }, RefusalReason::key_password },
		{ { .key = L"k\n", .backup = L"b", .backup_repeat = L"b" }, RefusalReason::key_password },
		{ { .key = L"k", .backup = L"", .backup_repeat = L"" }, RefusalReason::backup_password },
		{ { .key = L"k", .backup = L"b", .backup_repeat = L"c" }, RefusalReason::backup_repeat },
	};
	for (const auto& [passwords, reason] : cases) {
		f.results.clear();
		const Build build(asked, passwords, f.save(), f.events(), f.loop.post());
		// Never inside the constructor.
		CHECK(f.results.empty());
		REQUIRE(f.loop.run_until([&]() { return !f.results.empty(); }));
		CHECK((f.results[0].status == BuildStatus::refused));
		CHECK((f.results[0].refusal->reason == reason));
		f.check_clean(f.results[0]);
	}
	CHECK(f.saves == 0);
	CHECK_FALSE(f.packer_ran());
}

TEST_CASE("wmprotect build: a save that fails or throws ends the build, also with a dialog's event loop inside it") {
	Fixture f;
	const BuildRequest asked = f.request();
	const std::string reason = "The map script could not be generated, so no protected map was written.";
	for (const bool throws : { false, true }) {
		CAPTURE(throws);
		const BuildResult result = f.run(asked, [&](const fs::path& folder) -> std::expected<void, std::string> {
			write_file(folder / L"war3map.w3i", "half");
			// A modal box of Map::save runs the event loop while the save is on the stack.
			f.loop.drain();
			CHECK(f.results.empty());
			if (throws) {
				throw std::runtime_error(reason);
			}
			return std::unexpected(reason);
		});
		CHECK((result.status == BuildStatus::save_failed));
		CHECK(result.text == L"The map could not be saved, so nothing was built.");
		CHECK(result.details == from_utf8(reason));
		CHECK((f.stages == std::vector { BuildStage::saving }));
		CHECK_FALSE(f.packer_ran());
	}
}

TEST_CASE("wmprotect build: a file that must not be packed in the saved copy refuses the build") {
	Fixture f;
	const BuildResult result = f.run(f.request(), [&](const fs::path& folder) -> std::expected<void, std::string> {
		write_file(folder / L"sub" / L"late.wmdevkey", "x");
		return {};
	});
	CHECK((result.status == BuildStatus::refused));
	CHECK((result.refusal->reason == RefusalReason::blocking_files));
	CHECK_FALSE(f.packer_ran());
}

TEST_CASE("wmprotect build: cancel at every stage") {
	Fixture f;
	const fs::path started = f.root / L"started";

	SUBCASE("before the checks are done") {
		const auto build = f.build(f.request());
		build->cancel();
		REQUIRE(f.loop.run_until([&]() { return !f.results.empty(); }));
		CHECK(f.saves == 0);
	}
	SUBCASE("inside the save") {
		std::unique_ptr<Build> build;
		build = f.build(f.request(), [&](const fs::path& folder) -> std::expected<void, std::string> {
			build->cancel();
			write_file(folder / L"war3map.w3i", "saved");
			return {};
		});
		REQUIRE(f.loop.run_until([&]() { return !f.results.empty(); }));
		CHECK((f.stages == std::vector { BuildStage::saving }));
	}
	SUBCASE("while staging") {
		std::unique_ptr<Build> build;
		f.on_stage = [&](const BuildStage stage) {
			if (stage == BuildStage::staging) {
				build->cancel();
			}
		};
		build = f.build(f.request());
		REQUIRE(f.loop.run_until([&]() { return !f.results.empty(); }));
		CHECK((f.stages == std::vector { BuildStage::saving, BuildStage::staging }));
	}
	SUBCASE("while packing: the packer's temporary files go, the target stays") {
		write_file(f.target, std::string("WMPK\x01\0\0\0\0\0\0\0\x01\0\0\0", 16));
		const fs::path temporary = fs::path(f.target.native() + L".wmprotect-0123456789abcdef.tmp");
		write_file(temporary, "half");
		f.script({ "stdin", "mark=" + path_line(started), "sleep=60000" });
		const auto build = f.build(f.request());
		REQUIRE(f.loop.run_until([&]() { return fs::exists(started); }));
		CHECK((build->stage() == BuildStage::packing));
		build->cancel();
		REQUIRE(f.loop.run_until([&]() { return !f.results.empty(); }, 10s));
		CHECK_FALSE(fs::exists(temporary));
		CHECK(fs::file_size(f.target) == 16);
		CHECK(f.results[0].left_behind.empty());
	}

	CHECK((f.results[0].status == BuildStatus::cancelled));
	CHECK(f.results[0].text == L"The build was cancelled.");
	f.check_clean(f.results[0]);
}

namespace {
	std::string imports_of(const std::vector<std::pair<std::uint8_t, std::string>>& entries) {
		const auto number = [](const std::uint32_t value) {
			std::string bytes(4, '\0');
			std::memcpy(bytes.data(), &value, 4);
			return bytes;
		};
		std::string list = number(1) + number(static_cast<std::uint32_t>(entries.size()));
		for (const auto& [flag, path] : entries) {
			list += static_cast<char>(flag);
			list += path;
			list += '\0';
		}
		return list;
	}

	/// Runs a build whose save writes `list` as war3map.imp, and returns what the staged war3map.imp holds when `pack` starts.
	std::pair<BuildResult, std::optional<std::string>> build_with_imports(Fixture& f, const std::string& list) {
		std::optional<std::string> staged;
		f.on_stage = [&](const BuildStage stage) {
			if (stage == BuildStage::packing) {
				for (const auto& folder : fs::directory_iterator(f.temp)) {
					staged = read_file(folder.path() / L"stage" / L"war3map.imp");
				}
			}
		};
		const BuildResult result = f.run(f.request(false), [&](const fs::path& folder) -> std::expected<void, std::string> {
			fs::copy(f.map, folder, fs::copy_options::recursive);
			write_file(folder / L"war3map.imp", list);
			return {};
		});
		f.on_stage = {};
		return { result, staged };
	}
}

TEST_CASE("wmprotect build: the staged import list names nothing that staging left out") {
	Fixture f;
	const std::vector<std::pair<std::uint8_t, std::string>> kept {
		{ 13, utf8(L"Импорт\\Файл 🗺.blp") }, { 5, "war3mapImported\\a.mdx" }, { 8, "sub\\.keep" }, { 29, "Custom\\Path/b.blp" }, { 0, "x.blp" },
	};
	std::vector<std::pair<std::uint8_t, std::string>> all {
		{ 13, ".git\\objects\\ab" }, kept[0], { 13, ".vscode\\settings.json" }, kept[1], { 13, ".hidden" }, kept[2],
		{ 13, "sub\\x.HIVEWE-TMP" }, kept[3], { 13, "war3map.w3e.hivewe-tmp" }, kept[4], { 13, ".git/config" },
	};

	const auto [filtered, staged] = build_with_imports(f, imports_of(all));
	CHECK((filtered.status == BuildStatus::success));
	REQUIRE(staged.has_value());
	CHECK(*staged == imports_of(kept));

	// Nothing to drop: byte for byte.
	const auto [same, unchanged] = build_with_imports(f, imports_of(kept));
	CHECK((same.status == BuildStatus::success));
	CHECK(unchanged == std::optional(imports_of(kept)));
}

TEST_CASE("wmprotect build: a damaged import list refuses the build before the packer starts") {
	Fixture f;
	const std::string good = imports_of({ { 13, "a.blp" }, { 13, ".git\\ab" } });
	std::string version = good;
	version[0] = 2;
	std::string count = good;
	count[4] = 3;
	std::string huge = good;
	huge.replace(4, 4, "\xFF\xFF\xFF\xFF");
	const std::vector<std::string> damaged {
		"", good.substr(0, 3), good.substr(0, 8), good.substr(0, good.size() - 1), good + "x", version, count, huge,
	};
	for (std::size_t i = 0; i < damaged.size(); ++i) {
		CAPTURE(i);
		const auto [result, staged] = build_with_imports(f, damaged[i]);
		CHECK((result.status == BuildStatus::staging_failed));
		CHECK(result.text.contains(L"war3map.imp"));
		CHECK_FALSE(staged.has_value());
		CHECK_FALSE(f.packer_ran());
	}
}

TEST_CASE("wmprotect build: a run ended early says what the packer had already replaced") {
	Fixture f;
	const fs::path started = f.root / L"started";
	const std::string protected_file("WMPK\x01\0\0\0\0\0\0\0\x01\0\0\0", 16);

	for (const auto& [backup_written, target_written] : { std::pair(false, false), std::pair(true, false), std::pair(true, true) }) {
		CAPTURE(backup_written);
		CAPTURE(target_written);
		write_file(f.target, protected_file);
		write_file(f.backup, protected_file);
		fs::remove(started);
		std::vector<std::string> script { "stdin" };
		if (backup_written) {
			script.push_back("mark=" + path_line(f.backup));
		}
		if (target_written) {
			script.push_back("mark=" + path_line(f.target));
		}
		script.push_back("mark=" + path_line(started));
		script.push_back("sleep=60000");
		f.script(script);
		f.results.clear();
		const auto build = f.build(f.request());
		REQUIRE(f.loop.run_until([&]() { return fs::exists(started); }));
		build->cancel();
		REQUIRE(f.loop.run_until([&]() { return !f.results.empty(); }, 10s));
		const BuildResult& result = f.results[0];
		CHECK((result.status == BuildStatus::cancelled));
		CHECK(result.backup_replaced == backup_written);
		CHECK(result.target_replaced == target_written);
		if (target_written) {
			CHECK(result.text == L"The build was cancelled. The new map file and backup had already been written.");
		} else if (backup_written) {
			CHECK(result.text
				  == L"The build was cancelled. The new backup had already been written, but the map file was not replaced: they do not "
					 L"belong together.");
		} else {
			CHECK(result.text == L"The build was cancelled.");
		}
		f.check_clean(result);
	}

	// The same when something else ends the packer, with a map file that did not exist before.
	fs::remove(f.target);
	fs::remove(f.backup);
	f.script({ "stdin", "mark=" + path_line(f.backup), "exit=99" });
	const BuildResult result = f.run(f.request());
	CHECK((result.status == BuildStatus::packer_broken));
	CHECK(result.backup_replaced);
	CHECK_FALSE(result.target_replaced);
	CHECK(result.text.contains(L"they do not belong together"));
}

TEST_CASE("wmprotect build: cancel after the file is built only skips the signer") {
	Fixture f;
	f.script({ "oninspect=" + std::string(inspection), "exit=0" });
	std::unique_ptr<Build> build;
	f.on_stage = [&](const BuildStage stage) {
		if (stage == BuildStage::inspecting) {
			build->cancel();
		}
	};
	build = f.build(f.request());
	REQUIRE(f.loop.run_until([&]() { return !f.results.empty(); }));
	CHECK((f.results[0].status == BuildStatus::success));
	CHECK_FALSE(f.results[0].signer.has_value());
	CHECK_FALSE(fs::exists(f.side(L".inspected")));
	f.check_clean(f.results[0]);
}

TEST_CASE("wmprotect build: destroying it mid-run delivers nothing and removes the temporary files, also one a child still holds") {
	Fixture f;
	const fs::path started = f.root / L"started";
	f.script({ "stdin", "holdstage=war3map.w3i", "mark=" + path_line(started), "sleep=60000" });
	auto build = f.build(f.request());
	REQUIRE(f.loop.run_until([&]() { return fs::exists(started); }));
	// The staging folder is in use.
	CHECK_FALSE(fs::is_empty(f.temp));

	build.reset();
	CHECK(fs::is_empty(f.temp));
	f.loop.drain();
	CHECK(f.results.empty());
	CHECK(snapshot(f.map) == f.map_before);

	// The one run at a time is free again.
	f.script({ "oninspect=", "exit=0" });
	CHECK((f.run(f.request()).status == BuildStatus::success));
}

TEST_CASE("wmprotect build: destroying it at any other moment delivers nothing") {
	Fixture f;
	const BuildRequest asked = f.request();
	std::unique_ptr<Build> build;

	SUBCASE("at once") {
		build = f.build(asked);
		build.reset();
	}
	SUBCASE("from inside the save, which still has its folder until it returns") {
		build = f.build(asked, [&](const fs::path& folder) -> std::expected<void, std::string> {
			build.reset();
			CHECK(fs::is_directory(folder));
			write_file(folder / L"war3map.w3i", "saved after the window was gone");
			return {};
		});
		REQUIRE(f.loop.run_until([&]() { return !build; }));
	}
	SUBCASE("from a stage handler") {
		for (const BuildStage at : { BuildStage::saving, BuildStage::staging, BuildStage::packing, BuildStage::inspecting }) {
			CAPTURE(static_cast<int>(at));
			f.on_stage = [&](const BuildStage stage) {
				if (stage == at) {
					build.reset();
				}
			};
			build = f.build(asked);
			REQUIRE(f.loop.run_until([&]() { return !build; }));
			f.loop.drain();
			CHECK(fs::is_empty(f.temp));
		}
	}
	SUBCASE("with the end already queued") {
		build = f.build(asked);
		REQUIRE(f.loop.run_until([&]() { return !f.stages.empty() && f.stages.back() == BuildStage::inspecting; }));
		// The end of the inspect run is handled, then the removal of the folder queues the call that would report.
		REQUIRE(f.loop.run_one(10s));
		const auto queued_calls = [&]() {
			const std::lock_guard lock(f.loop.mutex);
			return f.loop.tasks.size();
		};
		const auto deadline = std::chrono::steady_clock::now() + 10s;
		while (queued_calls() == 0 && std::chrono::steady_clock::now() < deadline) {
			std::this_thread::sleep_for(5ms);
		}
		REQUIRE(queued_calls() == 1);
		REQUIRE(f.results.empty());
		build.reset();
	}

	f.results.clear();
	f.loop.drain();
	CHECK(f.results.empty());
	CHECK(fs::is_empty(f.temp));
	CHECK(snapshot(f.map) == f.map_before);
}

TEST_CASE("wmprotect build: a handler may destroy the finished build") {
	Fixture f;
	std::unique_ptr<Build> build;
	bool ended = false;
	BuildEvents events;
	events.finished = [&](const BuildResult& result) {
		build.reset();
		CHECK((result.status == BuildStatus::success));
		ended = true;
	};
	build = std::make_unique<Build>(f.request(false), BuildPasswords { .key = key_password }, f.save(), events, f.loop.post());
	REQUIRE(f.loop.run_until([&]() { return ended; }));
	CHECK(fs::is_empty(f.temp));
}

TEST_CASE("wmprotect build: refusal texts claim no more than is known") {
	CHECK(build_refusal_text({ .reason = RefusalReason::temp_in_map_folder }) == L"The temporary folder of Windows is inside the map folder.");
	CHECK(build_refusal_text({ .reason = RefusalReason::temp_unchecked }) == L"HiveWE cannot check where the temporary folder of Windows is.");
	CHECK(build_refusal_text({ .reason = RefusalReason::key_password, .password = PasswordProblem::line_break_or_nul })
		  == L"The password must not contain a line break or a NUL character.");
}

TEST_CASE("wmprotect build: it waits for another packer run to end before it packs") {
	Fixture f;
	f.script({ "oninspect=", "exit=0" });
	// As a fingerprint check, a version check or a new project file is one.
	const fs::path other = f.packers / L"other" / L"wmprotect.exe";
	const fs::path release = f.root / L"release";
	fs::create_directories(other.parent_path());
	fs::copy_file(fs::path(WMPROTECT_STUB_EXE), other);
	write_file(fs::path(other.native() + L".script"), "waitfile=" + path_line(release) + "\nexit=0\n");
	auto held = start(version_request(other, 30s), {}, {});
	REQUIRE(held.has_value());

	BuildRequest asked = f.request();
	const auto packing = [&]() { return !f.stages.empty() && f.stages.back() == BuildStage::packing; };
	const auto ended = [&]() { return !f.results.empty(); };

	SUBCASE("it ends") {
		const auto build = f.build(asked);
		REQUIRE(f.loop.run_until(packing));
		CHECK_FALSE(f.loop.run_until(ended, 500ms));
		write_file(release, "x");
		REQUIRE(f.loop.run_until(ended));
		CHECK((f.results[0].status == BuildStatus::success));
		CHECK(read_file(f.side(L".stdin")).contains(utf8(key_password)));
		f.check_clean(f.results[0]);
	}
	SUBCASE("cancel while waiting") {
		const auto build = f.build(asked);
		REQUIRE(f.loop.run_until(packing));
		build->cancel();
		REQUIRE(f.loop.run_until(ended, 10s));
		CHECK((f.results[0].status == BuildStatus::cancelled));
		CHECK_FALSE(f.packer_ran());
		f.check_clean(f.results[0]);
	}
	SUBCASE("it takes too long") {
		asked.slot_wait = 200ms;
		const auto build = f.build(asked);
		REQUIRE(f.loop.run_until(ended, 10s));
		CHECK((f.results[0].status == BuildStatus::failed));
		CHECK(f.results[0].text == L"wmprotect is already running. Wait until it has finished.");
		CHECK_FALSE(f.packer_ran());
		f.check_clean(f.results[0]);
	}
}

TEST_CASE("wmprotect build: the first outcome stands") {
	Fixture f;
	f.script({ "stdin", "progress=1", "err=error wrong_password: x", "exit=3" });
	bool threw = false;
	BuildEvents events = f.events();
	// A handler with a nested event loop: the end of the packer's run is handled inside it, then the handler fails.
	events.progress = [&](const Progress&) {
		if (!threw) {
			threw = true;
			REQUIRE(f.loop.run_one(10s));
			throw std::runtime_error("the progress handler failed");
		}
	};
	const auto build = std::make_unique<Build>(f.request(false), BuildPasswords { .key = key_password }, f.save(), events, f.loop.post());
	REQUIRE(f.loop.run_until([&]() { return !f.results.empty(); }));
	CHECK(threw);
	CHECK((f.results[0].status == BuildStatus::wrong_password));
	CHECK(f.results[0].text == describe_end(Command::pack, 3, "wrong_password").text);
	f.check_clean(f.results[0]);
}

TEST_CASE("wmprotect build: a temporary folder that cannot be looked up is refused before the save") {
	Fixture f;
	// A junction onto itself: it cannot be resolved.
	const fs::path loop = f.root / L"loop";
	const std::wstring mklink = L"mklink /J \"" + loop.native() + L"\" \"" + loop.native() + L"\" >nul 2>nul";
	REQUIRE(_wsystem(mklink.c_str()) == 0);
	BuildRequest asked = f.request();
	asked.temp_root = loop;
	f.results.clear();
	const auto build = f.build(asked);
	REQUIRE(f.loop.run_until([&]() { return !f.results.empty(); }));
	CHECK((f.results[0].status == BuildStatus::refused));
	REQUIRE(f.results[0].refusal.has_value());
	CHECK((f.results[0].refusal->reason == RefusalReason::temp_unchecked));
	CHECK(f.saves == 0);
	CHECK_FALSE(f.packer_ran());
	CHECK(RemoveDirectoryW(loop.c_str()));
}
