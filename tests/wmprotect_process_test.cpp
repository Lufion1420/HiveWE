// The wmprotect runner (.claude/plans/protected_build_plan.md step 3). Every packer here is the fake `wmprotect_stub` (tests/
// wmprotect_stub.cpp), copied as wmprotect.exe into a temporary folder: it opens no window and makes no sound. Nothing is written outside
// the temporary folder.
#define DOCTEST_CONFIG_USE_STD_HEADERS
#include <doctest/doctest.h>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <psapi.h>

import std;
import TestLaunch;
import WmProtectClient;
import WmProtectProcess;

namespace fs = std::filesystem;
using namespace wmprotect;
using namespace std::chrono_literals;

namespace {
	/// A password that must never show up anywhere but on the packer's stdin.
	constexpr std::wstring_view sentinel = L"SENTINEL-7f3a-пароль";
	constexpr std::string_view sentinel_utf8 = "SENTINEL-7f3a-\xD0\xBF\xD0\xB0\xD1\x80\xD0\xBE\xD0\xBB\xD1\x8C";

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

	/// Shell metacharacters, spaces, quotes Windows allows, Cyrillic and an emoji, in one folder name.
	// No ';': a packer in such a folder is refused (the real one cannot run there).
	const std::wstring hostile_name = L"Тест 🧪 & ^%!,'() x";

	struct Scratch {
		fs::path root = fs::temp_directory_path() / (L"hivewe wmprotect process " + std::to_wstring(std::random_device {}()));

		Scratch() {
			fs::create_directories(root);
			root.make_preferred();
		}
		~Scratch() {
			std::error_code ec;
			fs::remove_all(root, ec);
		}
		Scratch(const Scratch&) = delete;
		Scratch& operator=(const Scratch&) = delete;
	};

	/// A copy of the fake packer named wmprotect.exe, with its script.
	struct Stub {
		fs::path exe;

		Stub(const fs::path& folder, const std::vector<std::string>& script) {
			fs::create_directories(folder);
			exe = folder / L"wmprotect.exe";
			fs::copy_file(fs::path(WMPROTECT_STUB_EXE), exe);
			std::string text;
			for (const std::string& line : script) {
				text += line + "\n";
			}
			write_file(side(L".script"), text);
		}

		fs::path side(const std::wstring_view suffix) const {
			return fs::path(exe.native() + std::wstring(suffix));
		}
		std::string report() const {
			return read_file(side(L".report"));
		}
		bool ran() const {
			return fs::exists(side(L".report"));
		}
		std::string received() const {
			return read_file(side(L".stdin"));
		}
		DWORD pid() const {
			const std::string text = report();
			const std::size_t at = text.find("pid=");
			return at == std::string::npos ? 0 : static_cast<DWORD>(std::stoul(text.substr(at + 4)));
		}
	};

	std::string line_of(const fs::path& path) {
		return utf8(path.native());
	}

	bool wait_until(const std::function<bool()>& condition, const std::chrono::milliseconds time = 30s) {
		const auto deadline = std::chrono::steady_clock::now() + time;
		while (!condition()) {
			if (std::chrono::steady_clock::now() > deadline) {
				return false;
			}
			std::this_thread::sleep_for(5ms);
		}
		return true;
	}

	/// Collects the events of a run.
	struct Events {
		std::mutex mutex;
		std::condition_variable condition;
		std::optional<RunResult> result;
		std::vector<Progress> progress;
		std::set<std::thread::id> threads;

		RunEvents events() {
			return {
				.progress =
					[this](const Progress& value) {
						const std::lock_guard lock(mutex);
						progress.push_back(value);
						threads.insert(std::this_thread::get_id());
					},
				.ended =
					[this](const RunResult& end) {
						{
							const std::lock_guard lock(mutex);
							result = end;
							threads.insert(std::this_thread::get_id());
						}
						condition.notify_all();
					},
			};
		}

		bool wait(const std::chrono::milliseconds time = 30s) {
			std::unique_lock lock(mutex);
			return condition.wait_for(lock, time, [this]() { return result.has_value(); });
		}
	};

	/// Sets an environment variable of this process for the scope.
	struct EnvironmentVariable {
		std::wstring name;
		EnvironmentVariable(std::wstring name, const std::wstring& value) : name(std::move(name)) {
			SetEnvironmentVariableW(this->name.c_str(), value.c_str());
		}
		~EnvironmentVariable() {
			SetEnvironmentVariableW(name.c_str(), nullptr);
		}
	};

	bool process_gone(const DWORD pid) {
		const HANDLE process = OpenProcess(SYNCHRONIZE, FALSE, pid);
		if (!process) {
			return true;
		}
		const bool gone = WaitForSingleObject(process, 5000) == WAIT_OBJECT_0;
		CloseHandle(process);
		return gone;
	}

	/// An inheritable pipe that somebody is blocked reading, as a CI runner hands down to the test: a PeekNamedPipe on it from any process
	/// that inherited it does not return until the read ends.
	struct BusyInheritedPipe {
		HANDLE read_end = nullptr;
		HANDLE write_end = nullptr;
		std::thread reader;

		BusyInheritedPipe() {
			SECURITY_ATTRIBUTES inheritable { .nLength = sizeof(SECURITY_ATTRIBUTES), .bInheritHandle = TRUE };
			REQUIRE(CreatePipe(&read_end, &write_end, &inheritable, 0));
			SetHandleInformation(write_end, HANDLE_FLAG_INHERIT, 0);
			reader = std::thread([handle = read_end]() {
				char byte = 0;
				DWORD read = 0;
				ReadFile(handle, &byte, 1, &read, nullptr);
			});
			// Time for the read to start.
			std::this_thread::sleep_for(100ms);
		}
		~BusyInheritedPipe() {
			// Ends the read.
			CloseHandle(write_end);
			reader.join();
			CloseHandle(read_end);
		}
		BusyInheritedPipe(const BusyInheritedPipe&) = delete;
		BusyInheritedPipe& operator=(const BusyInheritedPipe&) = delete;
	};

	void check_no_sentinel(const RunResult& result) {
		CHECK_FALSE(utf8(result.end.text).contains(sentinel_utf8));
		CHECK_FALSE(utf8(result.details).contains(sentinel_utf8));
		CHECK_FALSE(result.output.contains(sentinel_utf8));
		if (result.error) {
			CHECK_FALSE(utf8(result.error->text).contains(sentinel_utf8));
		}
	}

	std::vector<std::wstring_view> no_passwords;

	PackRequest pack_in(const fs::path& root, const bool backup) {
		return {
			.staging_folder = root / L"staging Карта 地图 🧪 & x",
			.target = root / L"out & ^%!" / L"Map 🗺 Тест.wmmap",
			.key_file = root / L"keys" / L"dev Ключ.wmdevkey",
			.project_file = root / L"Map.w3x.wmproject.json",
			.backup = backup ? std::optional(root / L"bak 'b'" / L"Map 🗺 Тест.wmbak") : std::nullopt,
			.engine_key = EngineKey::test,
		};
	}
}

TEST_CASE("wmprotect process: the argument line and the passwords arrive byte for byte, only --stdin-args is on the command line") {
	Scratch scratch;
	const EnvironmentVariable tool(L"JAVA_TOOL_OPTIONS", L"-XX:+HeapDumpOnOutOfMemoryError");
	const EnvironmentVariable java(L"_JAVA_OPTIONS", L"-Xmx1m");
	const EnvironmentVariable jdk(L"JDK_JAVA_OPTIONS", L"-Dx=y");
	const EnvironmentVariable marker(L"HIVEWE_STUB_MARKER", L"kept Ü");
	const Stub stub(
		scratch.root / hostile_name,
		{ "cmdline", "env=JAVA_TOOL_OPTIONS", "env=_JAVA_OPTIONS", "env=JDK_JAVA_OPTIONS", "env=HIVEWE_STUB_MARKER", "peek", "stdin",
		  "exit=0" }
	);

	const PackRequest pack = pack_in(scratch.root, true);
	const std::wstring key_password = std::wstring(sentinel) + L" with spaces \"quotes\" \\ \t tab Ä 🗝";
	const std::wstring backup_password = L"backup ✓ 2 'x' & | < > ^ % !";
	const std::array<std::wstring_view, 3> passwords { key_password, backup_password, backup_password };
	Events events;
	auto run = start(pack_request(stub.exe, pack), passwords, events.events());
	REQUIRE(run.has_value());
	REQUIRE(events.wait());
	const RunResult& result = *events.result;
	CHECK((result.start_failure == StartFailure::none));
	CHECK((result.end.outcome == Outcome::success));
	CHECK(result.exit_code == 0);
	CHECK_FALSE(result.stdin_incomplete);

	const std::string expected = *argument_line(pack_arguments(pack)) + "\n" + utf8(key_password) + "\n" + utf8(backup_password) + "\n"
		+ utf8(backup_password) + "\n";
	CHECK(stub.received() == expected);

	const std::string report = stub.report();
	CHECK(report.contains("cmdline=\"" + line_of(stub.exe) + "\" --stdin-args\n"));
	CHECK(report.contains("env JAVA_TOOL_OPTIONS absent\n"));
	CHECK(report.contains("env _JAVA_OPTIONS absent\n"));
	CHECK(report.contains("env JDK_JAVA_OPTIONS absent\n"));
	CHECK(report.contains("env HIVEWE_STUB_MARKER=kept \xC3\x9C\n"));
	// Its stdin, stdout and stderr, and no other pipe of HiveWE (the handle list).
	CHECK(report.contains("pipes=3\n"));
	// stdin was closed after the last line, or the stub would still wait.
	CHECK(report.contains("stdin_eof\n"));
	CHECK_FALSE(report.contains(sentinel_utf8));
	check_no_sentinel(result);
}

TEST_CASE("wmprotect process: line breaks and control characters in values stay inside the JSON line") {
	Scratch scratch;
	const Stub stub(scratch.root / L"packer", { "stdin", "exit=0" });
	const fs::path odd = scratch.root / L"a\nb\rc\td\x01" L"e\x1b" L"f\x7f";
	const RunRequest request = inspect_request(stub.exe, odd);
	Events events;
	auto run = start(request, no_passwords, events.events());
	REQUIRE(run.has_value());
	REQUIRE(events.wait());
	const std::string received = stub.received();
	CHECK(received == *argument_line(inspect_arguments(odd)) + "\n");
	CHECK(std::ranges::count(received, '\n') == 1);
	CHECK(std::ranges::count(received, '\r') == 0);
	CHECK(std::ranges::none_of(received.substr(0, received.size() - 1), [](const char c) { return c >= 0 && c < 0x20; }));
}

TEST_CASE("wmprotect process: packer paths that are not wmprotect.exe on a drive are refused before anything starts") {
	Scratch scratch;
	const fs::path folder = scratch.root / hostile_name;
	const fs::path marker = scratch.root / L"ran.txt";
	const std::string batch = "@echo x > \"" + line_of(marker) + "\"\r\n";
	std::vector<fs::path> refused;
	for (const wchar_t* name : { L"wmprotect.bat", L"wmprotect.cmd", L"wmprotect.exe.bat", L"wmprotect.exe.cmd", L"other.exe" }) {
		write_file(folder / name, batch);
		refused.push_back(folder / name);
	}
	refused.emplace_back(L"wmprotect.exe");
	refused.emplace_back(L"\\\\server\\share\\wmprotect.exe");
	refused.push_back(fs::path(folder.native() + L"\\wmprotect.exe:stream"));
	refused.push_back(fs::path(folder.native() + L"\\wmprotect.exe."));
	refused.push_back(fs::path(folder.native() + L"\\wmprotect.exe "));

	for (const fs::path& packer : refused) {
		CAPTURE(utf8(packer.native()));
		auto run = start(version_request(packer, 10s), no_passwords, {});
		REQUIRE_FALSE(run.has_value());
		CHECK((run.error().reason == Refusal::packer));
		CHECK((run.error().packer == PackerProblem::not_allowed));
	}

	const auto empty = start(version_request({}, 10s), no_passwords, {});
	REQUIRE_FALSE(empty.has_value());
	CHECK((empty.error().packer == PackerProblem::not_set));

	// A command line of 32767 characters or more cannot be passed to Windows.
	const fs::path long_packer = fs::path(L"C:\\" + std::wstring(32'760, L'a') + L"\\wmprotect.exe");
	const auto too_long = start(version_request(long_packer, 10s), no_passwords, {});
	REQUIRE_FALSE(too_long.has_value());
	CHECK((too_long.error().packer == PackerProblem::command_too_long));

	// A folder with ';' is refused with its own reason, even with the program there.
	const fs::path semicolon = scratch.root / L"a ; b" / L"wmprotect.exe";
	write_file(semicolon, "never started");
	CHECK((check_packer(semicolon) == PackerProblem::folder_semicolon));
	const auto refused_folder = start(version_request(semicolon, 10s), no_passwords, {});
	REQUIRE_FALSE(refused_folder.has_value());
	CHECK((refused_folder.error().reason == Refusal::packer));
	CHECK((refused_folder.error().packer == PackerProblem::folder_semicolon));
	CHECK(refusal_text(refused_folder.error())
		  == L"wmprotect cannot run from a folder with a semicolon (;) in its path. Move or rename that folder.");

	std::this_thread::sleep_for(200ms);
	CHECK_FALSE(fs::exists(marker));
}

TEST_CASE("wmprotect process: passwords and arguments that cannot be sent are refused before a start") {
	Scratch scratch;
	const Stub stub(scratch.root / L"packer", { "mark=" + line_of(scratch.root / L"ran.txt"), "stdin", "exit=0" });
	const RunRequest request = restore_request(stub.exe, scratch.root / L"a.wmbak", scratch.root / L"out");
	const std::wstring prefix(sentinel);
	const std::array<std::wstring, 6> bad {
		prefix + L"\nsecond", prefix + L"\r", prefix + std::wstring(1, L'\0') + L"x", std::wstring(), prefix + std::wstring(1025, L'a'),
		prefix + std::wstring(1, static_cast<wchar_t>(0xD800)),
	};
	const std::array<PasswordProblem, 6> problems {
		PasswordProblem::line_break_or_nul, PasswordProblem::line_break_or_nul, PasswordProblem::line_break_or_nul,
		PasswordProblem::empty,				PasswordProblem::too_long,			PasswordProblem::lone_surrogate,
	};
	for (std::size_t i = 0; i < bad.size(); ++i) {
		CAPTURE(i);
		const std::array<std::wstring_view, 1> passwords { bad[i] };
		auto run = start(request, passwords, {});
		REQUIRE_FALSE(run.has_value());
		CHECK((run.error().reason == Refusal::password));
		CHECK((run.error().password == problems[i]));
		CHECK_FALSE(utf8(refusal_text(run.error())).contains("SENTINEL"));
	}

	// The byte limit itself is covered by the client tests. A wrong number of passwords is refused.
	const std::array<std::wstring_view, 2> two { sentinel, sentinel };
	const auto counted = start(request, two, {});
	REQUIRE_FALSE(counted.has_value());
	CHECK((counted.error().reason == Refusal::password_count));

	RunRequest nul = request;
	nul.arguments.push_back(std::wstring(L"a\0b", 3));
	const std::array<std::wstring_view, 1> one { sentinel };
	const auto with_nul = start(nul, one, {});
	REQUIRE_FALSE(with_nul.has_value());
	CHECK((with_nul.error().argument == ArgumentProblem::nul_character));

	RunRequest huge = request;
	huge.arguments.push_back(std::wstring(max_argument_line_bytes, L'a'));
	const auto too_long = start(huge, one, {});
	REQUIRE_FALSE(too_long.has_value());
	CHECK((too_long.error().argument == ArgumentProblem::too_long));

	std::this_thread::sleep_for(200ms);
	CHECK_FALSE(stub.ran());
	CHECK_FALSE(fs::exists(scratch.root / L"ran.txt"));
}

TEST_CASE("wmprotect process: an ordinary file at an output is never replaced, and nothing is started") {
	Scratch scratch;
	const Stub stub(scratch.root / L"packer", { "stdin", "exit=0" });
	const std::array<std::wstring_view, 3> passwords { sentinel, L"b", L"b" };

	for (const bool on_backup : { false, true }) {
		CAPTURE(on_backup);
		const PackRequest pack = pack_in(scratch.root / (on_backup ? L"backup" : L"target"), true);
		const fs::path occupied = on_backup ? *pack.backup : pack.target;
		write_file(occupied, "the user's own file");
		Events events;
		auto run = start(pack_request(stub.exe, pack), passwords, events.events());
		REQUIRE(run.has_value());
		REQUIRE(events.wait());
		CHECK((events.result->start_failure == StartFailure::output_exists));
		CHECK((events.result->end.outcome == Outcome::did_not_start));
		CHECK(events.result->refused_output == occupied);
		CHECK(read_file(occupied) == "the user's own file");
		check_no_sentinel(*events.result);
	}
	CHECK_FALSE(stub.ran());

	// A key file or project file that exists is not written over either.
	const fs::path key = scratch.root / L"keys" / L"old.wmdevkey";
	write_file(key, "old key");
	const std::array<std::wstring_view, 2> twice { sentinel, sentinel };
	Events keygen;
	auto run = start(keygen_request(stub.exe, key, L"name"), twice, keygen.events());
	REQUIRE(run.has_value());
	REQUIRE(keygen.wait());
	CHECK((keygen.result->start_failure == StartFailure::output_exists));
	CHECK(read_file(key) == "old key");
	CHECK_FALSE(stub.ran());

	// An earlier protected file may be replaced: the packer is started.
	const PackRequest again = pack_in(scratch.root / L"again", false);
	write_file(again.target, std::string("WMPK\x01\0\0\0\0\0\0\0\x01\0\0\0", 16));
	const std::array<std::wstring_view, 1> one { sentinel };
	Events replaced;
	auto second = start(pack_request(stub.exe, again), one, replaced.events());
	REQUIRE(second.has_value());
	REQUIRE(replaced.wait());
	CHECK((replaced.result->end.outcome == Outcome::success));
	CHECK(stub.ran());
}

TEST_CASE("wmprotect process: a locked file at an output is reported as unreadable, and nothing is started") {
	Scratch scratch;
	const Stub stub(scratch.root / L"packer", { "stdin", "exit=0" });
	const PackRequest pack = pack_in(scratch.root / L"locked", false);
	write_file(pack.target, std::string("WMPK\x01\0\0\0\0\0\0\0\x01\0\0\0", 16));
	const HANDLE held = CreateFileW(pack.target.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	REQUIRE((held != INVALID_HANDLE_VALUE));
	const std::array<std::wstring_view, 1> one { sentinel };
	Events events;
	auto run = start(pack_request(stub.exe, pack), one, events.events());
	REQUIRE(run.has_value());
	REQUIRE(events.wait());
	CloseHandle(held);
	CHECK((events.result->start_failure == StartFailure::output_exists));
	CHECK(events.result->refused_output == pack.target);
	CHECK(events.result->end.text.contains(L"cannot be read. It may be in use"));
	CHECK_FALSE(events.result->end.text.contains(L"is not a protected"));
	CHECK_FALSE(stub.ran());
}

TEST_CASE("wmprotect process: a missing packer and a file that is no program are reported through the end") {
	Scratch scratch;
	Events missing;
	auto run = start(version_request(scratch.root / L"none" / L"wmprotect.exe", 10s), no_passwords, missing.events());
	REQUIRE(run.has_value());
	REQUIRE(missing.wait());
	CHECK((missing.result->start_failure == StartFailure::packer_not_found));

	const fs::path text = scratch.root / L"text" / L"wmprotect.exe";
	write_file(text, "not a program");
	Events invalid;
	auto second = start(version_request(text, 10s), no_passwords, invalid.events());
	REQUIRE(second.has_value());
	REQUIRE(invalid.wait());
	CHECK((invalid.result->start_failure == StartFailure::cannot_start));
	CHECK((invalid.result->end.outcome == Outcome::did_not_start));
	CHECK_FALSE(invalid.result->end.text.empty());
}

TEST_CASE("wmprotect process: one run at a time") {
	Scratch scratch;
	const fs::path go = scratch.root / L"go";
	const Stub stub(scratch.root / L"packer", { "waitfile=" + line_of(go), "exit=0" });
	Events first;
	auto run = start(version_request(stub.exe, 30s), no_passwords, first.events());
	REQUIRE(run.has_value());

	auto busy = start(version_request(stub.exe, 30s), no_passwords, {});
	REQUIRE_FALSE(busy.has_value());
	CHECK((busy.error().reason == Refusal::busy));

	write_file(go, "x");
	REQUIRE(first.wait());
	Events next;
	auto again = start(version_request(stub.exe, 30s), no_passwords, next.events());
	REQUIRE(again.has_value());
	REQUIRE(next.wait());
	CHECK((next.result->end.outcome == Outcome::success));
}

TEST_CASE("wmprotect process: the end of a run") {
	Scratch scratch;
	SUBCASE("a JSON answer on stdout") {
		const Stub stub(scratch.root / L"json", { "out={\"packerVersion\":\"0.0.0\",\"interface\":1}", "exit=0" });
		Events events;
		auto run = start(version_request(stub.exe, 30s), no_passwords, events.events());
		REQUIRE(run.has_value());
		REQUIRE(events.wait());
		const auto version = parse_version(events.result->output);
		REQUIRE(version.has_value());
		CHECK(version->packer_version == L"0.0.0");
	}
	SUBCASE("exit 1 without an error line: the packer did not start") {
		const Stub stub(scratch.root / L"jvm", { "err=Error: could not create the Java Virtual Machine.", "exit=1" });
		Events events;
		auto run = start(version_request(stub.exe, 30s), no_passwords, events.events());
		REQUIRE(run.has_value());
		REQUIRE(events.wait());
		CHECK(events.result->exit_code == 1);
		CHECK((events.result->end.outcome == Outcome::did_not_start));
		CHECK(events.result->details.contains(L"Java Virtual Machine"));
	}
	SUBCASE("warnings and an error line") {
		const Stub stub(
			scratch.root / L"error",
			{ "stdin", "err=warning test_engine_key: built with the test key", "err=error bad_key_file: not a key", "exit=3" }
		);
		const std::array<std::wstring_view, 1> one { sentinel };
		Events events;
		auto run = start(pack_request(stub.exe, pack_in(scratch.root, false)), one, events.events());
		REQUIRE(run.has_value());
		REQUIRE(events.wait());
		CHECK(events.result->exit_code == 3);
		REQUIRE(events.result->error.has_value());
		CHECK(events.result->error->code == "bad_key_file");
		REQUIRE(events.result->warnings.size() == 1);
		CHECK(events.result->warnings[0].code == "test_engine_key");
		CHECK((events.result->end.outcome == Outcome::failed));
		CHECK(events.result->end.text == describe_end(Command::pack, 3, "bad_key_file").text);
		check_no_sentinel(*events.result);
	}
}

TEST_CASE("wmprotect process: an early exit while HiveWE still writes stdin ends cleanly") {
	Scratch scratch;
	// About 900 KB of arguments: far more than the pipe holds, and the stub never reads them.
	const Stub stub(scratch.root / L"packer", { "err=error wrong_password: The key password is wrong.", "exit=3" });
	RunRequest request = inspect_request(stub.exe, scratch.root / std::wstring(900'000, L'a'));
	Events events;
	auto run = start(request, no_passwords, events.events());
	REQUIRE(run.has_value());
	REQUIRE(events.wait());
	CHECK(events.result->exit_code == 3);
	CHECK(events.result->stdin_incomplete);
	REQUIRE(events.result->error.has_value());
	CHECK(events.result->error->code == "wrong_password");
	CHECK_FALSE(events.result->cancelled);
}

TEST_CASE("wmprotect process: output without pause stays capped and is read off the caller's thread") {
	Scratch scratch;
	const auto private_bytes = []() {
		PROCESS_MEMORY_COUNTERS_EX counters {};
		GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters), sizeof(counters));
		return counters.PrivateUsage;
	};

	SUBCASE("50 MiB on stdout and on stderr without a line end") {
		const Stub stub(scratch.root / L"flood", { "flood_out=50", "flood_err=50", "exit=0" });
		const SIZE_T before = private_bytes();
		SIZE_T peak = before;
		Events events;
		const auto started = std::chrono::steady_clock::now();
		auto run = start(version_request(stub.exe, 60s), no_passwords, events.events());
		CHECK(std::chrono::steady_clock::now() - started < 1s);
		REQUIRE(run.has_value());
		while (!events.wait(5ms)) {
			peak = std::max(peak, private_bytes());
		}
		CHECK(peak - before < 32 * 1024 * 1024);
		CHECK(events.result->exit_code == 0);
		CHECK(events.result->output.size() == max_output_bytes);
		CHECK(events.result->output_cut);
		CHECK(events.result->details.size() <= 8 * 1024 + 2);
	}
	SUBCASE("300000 progress lines") {
		const Stub stub(scratch.root / L"progress", { "progress=300000", "exit=0" });
		Events events;
		const auto started = std::chrono::steady_clock::now();
		auto run = start(version_request(stub.exe, 60s), no_passwords, events.events());
		REQUIRE(run.has_value());
		REQUIRE(events.wait());
		const auto elapsed = std::chrono::steady_clock::now() - started;
		REQUIRE(events.result->progress.has_value());
		CHECK(events.result->progress->done == 300000);
		CHECK(events.result->progress->total == 300000);
		const std::lock_guard lock(events.mutex);
		CHECK(events.progress.size() <= static_cast<std::size_t>(elapsed / progress_interval) + 2);
		CHECK(std::ranges::is_sorted(events.progress, {}, &Progress::done));
		CHECK_FALSE(events.threads.contains(std::this_thread::get_id()));
	}
}

TEST_CASE("wmprotect process: cancel ends the packer within 2 s and removes only its temporary files") {
	Scratch scratch;
	const fs::path started = scratch.root / L"started";
	const Stub stub(scratch.root / L"packer", { "pid", "stdin", "mark=" + line_of(started), "sleep=60000", "exit=0" });
	const PackRequest pack = pack_in(scratch.root, true);
	const fs::path target_folder = pack.target.parent_path();
	const fs::path backup_folder = pack.backup->parent_path();
	const std::wstring target = pack.target.filename().native();
	const std::wstring backup = pack.backup->filename().native();

	const std::vector<fs::path> removed {
		target_folder / (target + L".wmprotect-0123456789abcdef.tmp"),
		target_folder / (target + L".WMPROTECT-ABCDEF0123456789.TMP"),
		backup_folder / (backup + L".wmprotect-fedcba9876543210.tmp"),
	};
	const std::vector<fs::path> kept {
		target_folder / (target + L".wmprotect-0123.tmp"),
		target_folder / (target + L".wmprotect-0123456789abcdeg.tmp"),
		target_folder / (target + L".wmprotect-0123456789abcdef.tmp.txt"),
		target_folder / (L"other.wmmap.wmprotect-0123456789abcdef.tmp"),
		target_folder / L"notes.txt",
		target_folder / L"sub" / (target + L".wmprotect-2222222222222222.tmp"),
		target_folder / (target + L".wmprotect-1111111111111111.tmp") / L"inside.txt",
		backup_folder / (target + L".wmprotect-3333333333333333.tmp"),
	};
	for (const fs::path& path : removed) {
		write_file(path, "temp");
	}
	for (const fs::path& path : kept) {
		write_file(path, "keep");
	}

	const std::array<std::wstring_view, 3> passwords { sentinel, L"b", L"b" };
	Events events;
	auto run = start(pack_request(stub.exe, pack), passwords, events.events());
	REQUIRE(run.has_value());
	REQUIRE(wait_until([&]() { return fs::exists(started); }));
	const DWORD pid = stub.pid();
	REQUIRE(pid != 0);

	const auto cancelled_at = std::chrono::steady_clock::now();
	(*run)->cancel();
	REQUIRE(events.wait(5s));
	CHECK(std::chrono::steady_clock::now() - cancelled_at < 2s);
	CHECK(process_gone(pid));
	CHECK(events.result->cancelled);
	CHECK((events.result->end.outcome == Outcome::stopped));
	CHECK(events.result->temp_files_removed.size() == removed.size());
	CHECK(events.result->temp_files_left.empty());
	for (const fs::path& path : removed) {
		CAPTURE(utf8(path.native()));
		CHECK_FALSE(fs::exists(path));
	}
	for (const fs::path& path : kept) {
		CAPTURE(utf8(path.native()));
		CHECK(read_file(path) == "keep");
	}
	check_no_sentinel(*events.result);

	// Cancel after the end does nothing.
	(*run)->cancel();
	CHECK((*run)->wait_for(1s));
}

TEST_CASE("wmprotect process: cancel waits until a child of the packer lets go of a temporary file") {
	Scratch scratch;
	const fs::path started = scratch.root / L"started";
	const PackRequest pack = pack_in(scratch.root, false);
	const fs::path temp = fs::path(pack.target.native() + L".wmprotect-00112233445566ff.tmp");
	fs::create_directories(temp.parent_path());
	// The child stands in for the Java runtime below the launcher: it holds the temporary file without sharing.
	const Stub stub(scratch.root / L"packer", { "stdin", "holdchild=" + line_of(temp), "mark=" + line_of(started), "sleep=60000" });
	const std::array<std::wstring_view, 1> one { sentinel };
	Events events;
	auto run = start(pack_request(stub.exe, pack), one, events.events());
	REQUIRE(run.has_value());
	REQUIRE(wait_until([&]() { return fs::exists(started); }));
	std::error_code held;
	CHECK_FALSE(fs::remove(temp, held));
	CHECK(held);

	(*run)->cancel();
	REQUIRE(events.wait(10s));
	CHECK(events.result->cancelled);
	CHECK(events.result->temp_files_left.empty());
	REQUIRE(events.result->temp_files_removed.size() == 1);
	CHECK(events.result->temp_files_removed[0].native() == temp.native());
	CHECK_FALSE(fs::exists(temp));
}

TEST_CASE("wmprotect process: queued events are dropped once the run is destroyed") {
	Scratch scratch;
	const Stub stub(scratch.root / L"packer", { "progress=3", "exit=0" });
	std::mutex mutex;
	std::vector<std::function<void()>> posted;
	const auto post = [&](std::function<void()> task) {
		const std::lock_guard lock(mutex);
		posted.push_back(std::move(task));
	};
	const auto run_posted = [&]() {
		std::vector<std::function<void()>> tasks;
		{
			const std::lock_guard lock(mutex);
			tasks.swap(posted);
		}
		for (const auto& task : tasks) {
			task();
		}
	};

	for (const bool destroy_first : { false, true }) {
		CAPTURE(destroy_first);
		int progress_calls = 0;
		int end_calls = 0;
		const RunEvents events = queued(
			{ .progress = [&](const Progress&) { ++progress_calls; }, .ended = [&](const RunResult&) { ++end_calls; } }, post
		);
		auto run = start(version_request(stub.exe, 30s), no_passwords, events);
		REQUIRE(run.has_value());
		REQUIRE((*run)->wait_for(30s));
		// Nothing runs on the run's own threads.
		CHECK(progress_calls == 0);
		CHECK(end_calls == 0);
		if (destroy_first) {
			run->reset();
		}
		run_posted();
		// Progress is passed on at most every 100 ms, so 1 to 3 of the 3 lines arrive.
		CHECK((destroy_first ? progress_calls == 0 : progress_calls >= 1));
		CHECK(end_calls == (destroy_first ? 0 : 1));
	}
}

TEST_CASE("wmprotect process: a packer that never reads stdin can still be cancelled") {
	Scratch scratch;
	const fs::path started = scratch.root / L"started";
	const Stub stub(scratch.root / L"packer", { "mark=" + line_of(started), "sleep=60000", "exit=0" });
	Events events;
	auto run = start(inspect_request(stub.exe, scratch.root / std::wstring(900'000, L'a')), no_passwords, events.events());
	REQUIRE(run.has_value());
	REQUIRE(wait_until([&]() { return fs::exists(started); }));
	const auto cancelled_at = std::chrono::steady_clock::now();
	(*run)->cancel();
	REQUIRE(events.wait(5s));
	CHECK(std::chrono::steady_clock::now() - cancelled_at < 2s);
	CHECK(events.result->cancelled);
	CHECK(events.result->stdin_incomplete);
}

TEST_CASE("wmprotect process: the timeout ends a packer that does not answer") {
	Scratch scratch;
	const Stub stub(scratch.root / L"packer", { "pid", "sleep=60000", "exit=0" });
	Events events;
	const auto started = std::chrono::steady_clock::now();
	auto run = start(version_request(stub.exe, 300ms), no_passwords, events.events());
	REQUIRE(run.has_value());
	REQUIRE(events.wait(10s));
	CHECK(std::chrono::steady_clock::now() - started < 5s);
	CHECK(events.result->timed_out);
	CHECK_FALSE(events.result->cancelled);
	CHECK((events.result->end.outcome == Outcome::stopped));
	CHECK(process_gone(stub.pid()));
}

TEST_CASE("wmprotect process: destroying the run ends the packer, as HiveWE's exit does") {
	Scratch scratch;
	const fs::path started = scratch.root / L"started";
	const Stub stub(scratch.root / L"packer", { "pid", "mark=" + line_of(started), "sleep=60000", "exit=0" });
	Events events;
	{
		auto run = start(version_request(stub.exe, 0ms), no_passwords, events.events());
		REQUIRE(run.has_value());
		REQUIRE(wait_until([&]() { return fs::exists(started); }));
	}
	const DWORD pid = stub.pid();
	REQUIRE(pid != 0);
	CHECK(process_gone(pid));
	// No event after the run is gone.
	CHECK_FALSE(events.wait(200ms));
}

TEST_CASE("wmprotect process: a program started during a run cannot read the password pipe") {
	Scratch scratch;
	const fs::path started = scratch.root / L"started";
	const fs::path go = scratch.root / L"go";
	const Stub packer(scratch.root / L"packer", { "mark=" + line_of(started), "waitfile=" + line_of(go), "stdin", "exit=0" });
	const std::array<std::wstring_view, 2> passwords { sentinel, sentinel };
	const BusyInheritedPipe stranger;
	// What this process holds already (its own stdout, whatever a runner handed down, the pipe above) is no password pipe, and peeking
	// into it can hang the second program below: it stops being inherited. Everything the run creates from here on is left as it is.
	// GetHandleInformation and SetHandleInformation do not wait for a pending read.
	for (std::uintptr_t value = 4; value < 0x10000; value += 4) {
		const auto handle = reinterpret_cast<HANDLE>(value);
		DWORD flags = 0;
		if (GetHandleInformation(handle, &flags) && (flags & HANDLE_FLAG_INHERIT)) {
			SetHandleInformation(handle, HANDLE_FLAG_INHERIT, 0);
		}
	}
	Events events;
	auto run = start(keygen_request(packer.exe, scratch.root / L"new.wmdevkey", L""), passwords, events.events());
	REQUIRE(run.has_value());
	REQUIRE(wait_until([&]() { return fs::exists(started); }));
	// The passwords now wait in the pipe: the stub reads them only after "go".
	std::this_thread::sleep_for(300ms);

	// Started the way QProcess starts Test Map's program: every inheritable handle of HiveWE is inherited. This stands in for
	// test_launch::start_program (it needs a QCoreApplication), and holds only as long as start_program keeps process_start_mutex.
	const Stub other(scratch.root / L"other", { "peek", "exit=0" });
	std::wstring command_line = L"\"" + other.exe.native() + L"\"";
	// No standard handles: the values of this process's own would mean nothing, or something else, in the child.
	STARTUPINFOW startup { .cb = sizeof(STARTUPINFOW), .dwFlags = STARTF_USESTDHANDLES };
	PROCESS_INFORMATION info {};
	BOOL created = FALSE;
	{
		const std::lock_guard lock(test_launch::process_start_mutex());
		created = CreateProcessW(
			other.exe.c_str(), command_line.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &startup, &info
		);
	}
	REQUIRE(created);
	const DWORD waited = WaitForSingleObject(info.hProcess, 20'000);
	if (waited != WAIT_OBJECT_0) {
		TerminateProcess(info.hProcess, 1);
	}
	CloseHandle(info.hThread);
	CloseHandle(info.hProcess);
	REQUIRE(waited == WAIT_OBJECT_0);
	CHECK(other.report().contains("pipes="));
	CHECK_FALSE(read_file(other.side(L".peek")).contains(sentinel_utf8));

	write_file(go, "x");
	REQUIRE(events.wait());
	// The passwords were in the pipe all along.
	CHECK(packer.received().contains(sentinel_utf8));
}

TEST_CASE("wmprotect process: the packer is started only while process_start_mutex is free") {
	Scratch scratch;
	const fs::path started = scratch.root / L"started";
	const Stub stub(scratch.root / L"packer", { "mark=" + line_of(started), "exit=0" });
	Events events;
	// Declared before the lock, so a failed check releases the lock before the run's destructor waits for its thread.
	std::optional<std::expected<std::unique_ptr<Run>, StartRefusal>> run;
	std::unique_lock lock(test_launch::process_start_mutex());
	run = start(version_request(stub.exe, 30s), no_passwords, events.events());
	REQUIRE(run->has_value());
	std::this_thread::sleep_for(500ms);
	CHECK_FALSE(fs::exists(started));
	lock.unlock();
	REQUIRE(events.wait());
	CHECK(fs::exists(started));
}

TEST_CASE("wmprotect process: a temporary file that is already gone counts as removed without waiting") {
	Scratch scratch;
	const auto within = [](const std::chrono::milliseconds time) { return std::chrono::steady_clock::now() + time; };

	auto started = std::chrono::steady_clock::now();
	CHECK(remove_when_free(scratch.root / L"gone.tmp", within(2s)));
	CHECK(remove_when_free(scratch.root / L"no folder" / L"gone.tmp", within(2s)));
	CHECK(std::chrono::steady_clock::now() - started < 1s);

	// A folder with content is not a file somebody still holds: no waiting for it.
	write_file(scratch.root / L"folder" / L"inside", "x");
	started = std::chrono::steady_clock::now();
	CHECK_FALSE(remove_when_free(scratch.root / L"folder", within(2s)));
	CHECK(std::chrono::steady_clock::now() - started < 1s);

	// A held file is waited for until the deadline.
	const fs::path held = scratch.root / L"held.tmp";
	const HANDLE file = CreateFileW(held.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
	REQUIRE(file != INVALID_HANDLE_VALUE);
	started = std::chrono::steady_clock::now();
	CHECK_FALSE(remove_when_free(held, within(200ms)));
	CHECK(std::chrono::steady_clock::now() - started >= 200ms);
	CloseHandle(file);
	CHECK(remove_when_free(held, within(2s)));
	CHECK_FALSE(fs::exists(held));
}

TEST_CASE("wmprotect process: names of the packer's temporary files") {
	CHECK(is_output_temp_name(L"Map.wmmap", L"Map.wmmap.wmprotect-0123456789abcdef.tmp"));
	CHECK(is_output_temp_name(L"Map.wmmap", L"MAP.WMMAP.WMPROTECT-0123456789ABCDEF.TMP"));
	CHECK(is_output_temp_name(L"Карта 🗺.wmbak", L"Карта 🗺.wmbak.wmprotect-ffffffffffffffff.tmp"));
	CHECK_FALSE(is_output_temp_name(L"Map.wmmap", L"Map.wmmap.wmprotect-0123456789abcde.tmp"));
	CHECK_FALSE(is_output_temp_name(L"Map.wmmap", L"Map.wmmap.wmprotect-0123456789abcdef0.tmp"));
	CHECK_FALSE(is_output_temp_name(L"Map.wmmap", L"Map.wmmap.wmprotect-0123456789abcdeg.tmp"));
	CHECK_FALSE(is_output_temp_name(L"Map.wmmap", L"Map.wmmap.wmprotect-0123456789abcdef.tmp.txt"));
	CHECK_FALSE(is_output_temp_name(L"Map.wmmap", L"Other.wmmap.wmprotect-0123456789abcdef.tmp"));
	CHECK_FALSE(is_output_temp_name(L"Map.wmmap", L"Map.wmmap"));
	CHECK_FALSE(is_output_temp_name(L"Map.wmmap", L"wmprotect-0123456789abcdef.tmp"));
	CHECK_FALSE(is_output_temp_name(L"", L".wmprotect-0123456789abcdef.tmp"));
}
