// What comes before a protected build (.claude/plans/protected_build_plan.md step 7): packer version, project file, developer key. Every
// packer here is the fake `wmprotect_stub`, copied as wmprotect.exe into a temporary folder. Nothing is written outside that folder.
#define DOCTEST_CONFIG_USE_STD_HEADERS
#include <doctest/doctest.h>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

import std;
import TestLaunch;
import WmProtectClient;
import WmProtectProcess;
import WmProtectSetup;

namespace fs = std::filesystem;
using namespace wmprotect;
using namespace std::chrono_literals;

namespace {
	constexpr std::wstring_view sentinel = L"SENTINEL-9c1d-пароль";
	/// Shell metacharacters, spaces, Cyrillic and an emoji, in one folder name.
	const std::wstring hostile_name = L"Тест 🧪 & ^%!;,'() x";
	constexpr std::string_view version_one = R"(out={"packerVersion":"0.0.0","interface":1})";
	constexpr std::string_view print = "ABCD-EFGH-IJKL-MNOP-QRST-UVWX-YZ23-4567";

	std::string utf8(const fs::path& path) {
		const std::u8string text = path.u8string();
		return std::string(text.begin(), text.end());
	}

	std::string read_file(const fs::path& path) {
		std::ifstream file(path, std::ios::binary);
		return std::string(std::istreambuf_iterator<char>(file), {});
	}

	void write_file(const fs::path& path, const std::string_view content) {
		fs::create_directories(path.parent_path());
		std::ofstream(path, std::ios::binary) << content;
	}

	struct Scratch {
		fs::path root = fs::temp_directory_path() / (L"hivewe wmprotect setup " + std::to_wstring(std::random_device {}()));

		Scratch() {
			fs::create_directories(root);
			root.make_preferred();
		}
		~Scratch() {
			std::error_code ec;
			for (int attempt = 0; attempt < 100; ++attempt) {
				fs::remove_all(root, ec);
				if (!ec) {
					break;
				}
				std::this_thread::sleep_for(20ms);
			}
		}
		Scratch(const Scratch&) = delete;
		Scratch& operator=(const Scratch&) = delete;
	};

	/// A copy of the fake packer named wmprotect.exe that runs one script per command.
	struct Stub {
		fs::path exe;

		explicit Stub(const fs::path& folder) {
			fs::create_directories(folder);
			exe = folder / L"wmprotect.exe";
			fs::copy_file(fs::path(WMPROTECT_STUB_EXE), exe);
			write_file(side(L".commands"), "");
		}
		void script(const std::wstring_view command, const std::vector<std::string>& lines) const {
			std::string text;
			for (const std::string& line : lines) {
				text += line + "\n";
			}
			write_file(side(L".script." + std::wstring(command)), text);
		}
		void version(const std::string_view out = version_one) const {
			script(L"--version", { std::string(out), "exit=0" });
		}
		fs::path side(const std::wstring& suffix) const {
			return fs::path(exe.native() + suffix);
		}
		/// How often a command was started.
		std::size_t starts(const std::wstring& command) const {
			const std::string lines = read_file(side(L".started." + command));
			return static_cast<std::size_t>(std::ranges::count(lines, '\n'));
		}
	};

	const std::atomic<bool> never { false };

	PackerCheck version_of(const fs::path& packer) {
		return check_packer_version(packer, never).value();
	}

	/// The next write of the program's file gets another time, whatever the file system's resolution is.
	void touch(const fs::path& path) {
		fs::last_write_time(path, fs::last_write_time(path) + 2s);
	}

	struct Keygen {
		std::mutex mutex;
		std::condition_variable condition;
		std::optional<KeygenResult> result;

		std::function<void(const KeygenResult&)> ended() {
			return [this](const KeygenResult& value) {
				const std::lock_guard lock(mutex);
				result = value;
				condition.notify_all();
			};
		}
		bool wait() {
			std::unique_lock lock(mutex);
			return condition.wait_for(lock, 30s, [this]() { return result.has_value(); });
		}
	};
}

TEST_CASE("wmprotect setup: fingerprint, project id and display name are read strictly") {
	CHECK((parse_fingerprint(std::string(print) + "\r\n") == std::wstring(print.begin(), print.end())));
	for (const std::string bad : { std::string(), std::string(print) + "x", std::string(print.substr(1)), std::string(" ") + std::string(print),
								   std::string("abcd-EFGH-IJKL-MNOP-QRST-UVWX-YZ23-4567"), std::string("ABCD EFGH-IJKL-MNOP-QRST-UVWX-YZ23-4567"),
								   std::string("ABC1-EFGH-IJKL-MNOP-QRST-UVWX-YZ23-4567"), std::string(print) + "\n" + std::string(print) }) {
		CHECK_FALSE(parse_fingerprint(bad).has_value());
	}

	const std::string id = "3F2A9c1e5b7d4a0f8e6c2b1a9d7f5e3c";
	const auto file = [&](const std::string& format, const std::string& version, const std::string& project) {
		return "{\"format\":\"" + format + "\",\"version\":" + version + ",\"projectId\":\"" + project + "\",\"kind\":\"map\",\"x\":[{}]}";
	};
	CHECK((parse_project_id(file("wmproject", "1", id)) == L"3f2a9c1e5b7d4a0f8e6c2b1a9d7f5e3c"));
	CHECK_FALSE(parse_project_id(file("other", "1", id)));
	CHECK_FALSE(parse_project_id(file("wmproject", "1.0", id)));
	CHECK_FALSE(parse_project_id(file("wmproject", "2", id)));
	CHECK_FALSE(parse_project_id(file("wmproject", "1", id.substr(1))));
	CHECK_FALSE(parse_project_id(file("wmproject", "1", "g" + id.substr(1))));
	CHECK_FALSE(parse_project_id("\xEF\xBB\xBF" + file("wmproject", "1", id)));
	CHECK_FALSE(parse_project_id("{}"));
	// Unknown keys may make the file large, up to 1 MiB.
	const std::string large = "{\"pad\":\"" + std::string(200'000, 'x') + "\"," + file("wmproject", "1", id).substr(1);
	CHECK(parse_project_id(large).has_value());

	CHECK_FALSE(check_display_name(L""));
	CHECK_FALSE(check_display_name(std::wstring(64, L'a')));
	CHECK((check_display_name(std::wstring(65, L'a')) == NameProblem::too_long));
	// 32 two-byte letters fit, 33 do not.
	CHECK_FALSE(check_display_name(std::wstring(32, L'ä')));
	CHECK((check_display_name(std::wstring(33, L'ä')) == NameProblem::too_long));
	for (const wchar_t bad : { L'\0', L'\n', L'\t', L'\x1F', L'\x7F', L'\x9F', L'\x202A', L'\x202E', L'\x2066', L'\x2069' }) {
		CHECK((check_display_name(std::wstring(L"a") + bad) == NameProblem::bad_character));
	}
	CHECK((check_display_name(std::wstring(1, static_cast<wchar_t>(0xD800))) == NameProblem::bad_character));
	CHECK_FALSE(check_display_name(L"Lufion 🧪 \"x\" & --out"));
}

TEST_CASE("wmprotect setup: the version answer, remembered per path and modification time") {
	Scratch scratch;
	const Stub stub(scratch.root / hostile_name);
	stub.version();
	PackerCheck answer = version_of(stub.exe);
	CHECK(answer.usable);
	CHECK((answer.text == L"wmprotect 0.0.0, interface 1"));

	// Another answer without another time: the program is not asked again.
	stub.version(R"(out={"packerVersion":"0.0.0","interface":2})");
	CHECK(version_of(stub.exe).usable);
	CHECK((stub.starts(L"--version") == 1));
	touch(stub.exe);
	answer = version_of(stub.exe);
	CHECK_FALSE(answer.usable);
	CHECK(answer.too_new);
	CHECK((answer.text == L"This wmprotect is newer than HiveWE supports (interface 2)."));
	CHECK((stub.starts(L"--version") == 2));

	stub.version("out=garbage");
	touch(stub.exe);
	answer = version_of(stub.exe);
	CHECK_FALSE(answer.usable);
	CHECK_FALSE(answer.too_new);
	CHECK((answer.text == L"This file is not wmprotect."));

	// A program that does not answer is ended and asked again next time.
	stub.script(L"--version", { "sleep=60000" });
	touch(stub.exe);
	const auto began = std::chrono::steady_clock::now();
	answer = check_packer_version(stub.exe, never, 1000ms).value();
	CHECK_FALSE(answer.usable);
	CHECK((answer.text == L"wmprotect did not answer within 1 seconds."));
	CHECK((std::chrono::steady_clock::now() - began < 20s));
	stub.version();
	CHECK(version_of(stub.exe).usable);

	// Cancel ends the run and gives no answer.
	stub.script(L"--version", { "sleep=60000" });
	touch(stub.exe);
	std::atomic<bool> cancel { false };
	std::thread stopper([&]() {
		std::this_thread::sleep_for(200ms);
		cancel = true;
	});
	CHECK_FALSE(check_packer_version(stub.exe, cancel).has_value());
	stopper.join();
}

TEST_CASE("wmprotect setup: a program that may not be a packer is never started") {
	Scratch scratch;
	const fs::path marker = scratch.root / L"ran";
	for (const std::wstring name : { L"wmprotect.bat", L"wmprotect.cmd", L"other.exe" }) {
		const fs::path script = scratch.root / hostile_name / name;
		write_file(script, "@echo off\r\necho x > \"" + utf8(marker) + "\"\r\n");
		const PackerCheck answer = version_of(script);
		CHECK_FALSE(answer.usable);
		CHECK((answer.text == L"Only a file named wmprotect.exe on a drive letter can be used as wmprotect."));
	}
	CHECK((version_of(L"\\\\server\\share\\wmprotect.exe").text.starts_with(L"Only a file named")));
	const fs::path long_path = L"C:\\" + std::wstring(33'000, L'a') + L"\\wmprotect.exe";
	CHECK((version_of(long_path).text == L"The path of wmprotect.exe is too long to start it."));
	CHECK((version_of({}).text == L"wmprotect not found. Choose wmprotect.exe or set up WarMash first."));
	CHECK_FALSE(fs::exists(marker));

	const std::atomic<bool> stop { false };
	CHECK_FALSE(create_project_file(scratch.root / hostile_name / L"wmprotect.bat", scratch.root / L"m.w3x.wmproject.json"));
	CHECK_FALSE(prepare_keygen(scratch.root / hostile_name / L"wmprotect.cmd", scratch.root / L"k.wmdevkey", {}, stop).empty());
	CHECK_FALSE(fs::exists(marker));
}

TEST_CASE("wmprotect setup: nothing but the version is asked of a packer that is not interface 1") {
	Scratch scratch;
	const Stub stub(scratch.root / L"packer");
	stub.version(R"(out={"packerVersion":"9","interface":2})");
	write_file(scratch.root / L"dev.wmdevkey", "key");
	CHECK_FALSE(create_project_file(stub.exe, scratch.root / L"m.w3x.wmproject.json"));
	CHECK((ask_fingerprint(stub.exe, scratch.root / L"dev.wmdevkey", never)->fingerprint.empty()));
	CHECK_FALSE(prepare_keygen(stub.exe, scratch.root / L"new.wmdevkey", {}, never).empty());
	CHECK((stub.starts(L"project-init") == 0));
	CHECK((stub.starts(L"fingerprint") == 0));
}

TEST_CASE("wmprotect setup: the fingerprint of a key file with a hostile path") {
	Scratch scratch;
	const Stub stub(scratch.root / L"packer");
	stub.version();
	const fs::path key = scratch.root / hostile_name / L"--help & Ключ.wmdevkey";
	write_file(key, "key");
	stub.script(L"fingerprint", { "stdin", "out=" + std::string(print), "exit=0" });
	const auto answer = ask_fingerprint(stub.exe, key, never);
	REQUIRE(answer.has_value());
	CHECK((answer->fingerprint == std::wstring(print.begin(), print.end())));
	// The path travels in the JSON line, never on the command line.
	const std::vector<std::wstring> arguments { L"fingerprint", key.wstring() };
	CHECK((read_file(stub.side(L".stdin")) == argument_line(arguments).value() + "\n"));

	stub.script(L"fingerprint", { "err=error bad_key_file: x", "exit=3" });
	// Asked again only for a changed file.
	touch(key);
	const auto bad = ask_fingerprint(stub.exe, key, never);
	CHECK(bad->bad_key);
	CHECK((bad->error == L"The developer key file is missing, damaged or not a developer key."));

	// A name that is no full path is refused without a start.
	const std::size_t before = stub.starts(L"fingerprint");
	CHECK((ask_fingerprint(stub.exe, L"--name", never)->error == L"The key file was not found."));
	CHECK((ask_fingerprint(stub.exe, scratch.root / L"missing.wmdevkey", never)->error == L"The key file was not found."));
	CHECK((stub.starts(L"fingerprint") == before));
}

TEST_CASE("wmprotect setup: the project file is created by the packer, and an existing one is only read") {
	Scratch scratch;
	const Stub stub(scratch.root / L"packer");
	stub.version();
	const fs::path source = scratch.root / L"source.json";
	write_file(source, R"({"format":"wmproject","version":1,"projectId":"3f2a9c1e5b7d4a0f8e6c2b1a9d7f5e3c","kind":"map"})");
	const fs::path project = scratch.root / hostile_name / L"Map.w3x.wmproject.json";
	fs::create_directories(project.parent_path());

	stub.script(L"project-init", { "copy=" + utf8(source) + "|" + utf8(project), "exit=0" });
	CHECK(create_project_file(stub.exe, project).has_value());
	CHECK((read_project_id(project) == L"3f2a9c1e5b7d4a0f8e6c2b1a9d7f5e3c"));
	// There already: the packer is not run.
	CHECK(create_project_file(stub.exe, project).has_value());
	CHECK((stub.starts(L"project-init") == 1));

	// Made by someone else between HiveWE's look and the packer's.
	fs::remove(project);
	stub.script(L"project-init", { "copy=" + utf8(source) + "|" + utf8(project), "err=error output_exists: x", "exit=4" });
	CHECK(create_project_file(stub.exe, project).has_value());

	fs::remove(project);
	stub.script(L"project-init", { "err=error output_failed: x", "exit=4" });
	const auto failed = create_project_file(stub.exe, project);
	REQUIRE_FALSE(failed.has_value());
	CHECK((failed.error() == L"wmprotect could not write the output."));
	stub.script(L"project-init", { "exit=0" });
	CHECK((create_project_file(stub.exe, project).error() == L"wmprotect did not create the project file."));
	CHECK_FALSE(create_project_file(stub.exe, L"relative.w3x.wmproject.json"));
	CHECK_FALSE(create_project_file(stub.exe, scratch.root / L"other.json"));
}

TEST_CASE("wmprotect setup: what keeps keygen from starting") {
	Scratch scratch;
	const Stub stub(scratch.root / L"packer");
	stub.version();
	const fs::path map = scratch.root / L"map.w3x";
	fs::create_directories(map);
	for (const fs::path bad : { fs::path(L"dev.wmdevkey"), fs::path(L"--out"), scratch.root / L"dev.txt", scratch.root / L".wmdevkey",
								scratch.root / L"a:b.wmdevkey", scratch.root / L"dev.wmdevkey.", fs::path(L"\\\\?\\C:\\dev.wmdevkey") }) {
		CHECK_FALSE(key_file_problem(bad).empty());
		CHECK_FALSE(prepare_keygen(stub.exe, bad, map, never).empty());
	}
	CHECK((prepare_keygen(stub.exe, map / L"sub" / L"dev.wmdevkey", map, never) == L"The key file cannot be inside the map folder."));
	CHECK_FALSE(fs::exists(map / L"sub"));
	write_file(scratch.root / L"there.wmdevkey", "x");
	CHECK((prepare_keygen(stub.exe, scratch.root / L"there.wmdevkey", map, never) == L"The file already exists. Choose another name."));

	const fs::path good = scratch.root / hostile_name / L"WarMash Keys" / L"dev.wmdevkey";
	CHECK(prepare_keygen(stub.exe, good, map, never).empty());
	CHECK(fs::is_directory(good.parent_path()));

	Keygen keygen;
	const std::wstring long_name(65, L'a');
	CHECK((start_keygen(stub.exe, good, long_name, L"a", L"a", keygen.ended()).error() == L"The name is longer than 64 bytes."));
	CHECK_FALSE(start_keygen(stub.exe, good, L"a\x202E", L"a", L"a", keygen.ended()));
	CHECK((start_keygen(stub.exe, good, L"", L"a", L"b", keygen.ended()).error() == L"The passwords are not the same."));
	CHECK_FALSE(start_keygen(stub.exe, good, L"", L"", L"", keygen.ended()));
	CHECK_FALSE(start_keygen(stub.exe, good, L"", L"a\nb", L"a\nb", keygen.ended()));
	CHECK((stub.starts(L"keygen") == 0));
	CHECK_FALSE(keygen.result.has_value());
}

TEST_CASE("wmprotect setup: keygen, and what a failed one left behind") {
	Scratch scratch;
	const Stub stub(scratch.root / hostile_name);
	const fs::path key = scratch.root / L"keys 🗝" / L"dev.wmdevkey";
	const fs::path source = scratch.root / L"source";
	write_file(source, "key");
	fs::create_directories(key.parent_path());
	const std::string copy = "copy=" + utf8(source) + "|" + utf8(key);
	const auto run = [&](const std::vector<std::string>& lines) {
		stub.script(L"keygen", lines);
		Keygen keygen;
		const auto started = start_keygen(stub.exe, key, L"Lufion \"x\" & y", sentinel, sentinel, keygen.ended());
		REQUIRE(started.has_value());
		REQUIRE(keygen.wait());
		CHECK_FALSE(keygen.result->text.contains(L"SENTINEL"));
		return *keygen.result;
	};

	KeygenResult result = run({ "stdin", copy, "out=" + std::string(print), "exit=0" });
	CHECK(result.created);
	CHECK((result.fingerprint == std::wstring(print.begin(), print.end())));
	CHECK(read_file(stub.side(L".stdin")).starts_with("[\"keygen\",\"--out\","));
	fs::remove(key);

	result = run({ "stdin", "err=error internal: x", "exit=6" });
	CHECK_FALSE(result.created);
	CHECK((result.text == L"wmprotect ran into an internal error."));

	result = run({ "stdin", copy, "exit=6" });
	CHECK(result.text.contains(L"A file now exists at that path."));

	// The file that was there before is not this run's: the runner starts nothing.
	stub.script(L"keygen", { "exit=0" });
	Keygen existing;
	REQUIRE(start_keygen(stub.exe, key, L"", sentinel, sentinel, existing.ended()).has_value());
	REQUIRE(existing.wait());
	CHECK_FALSE(existing.result->created);
	CHECK_FALSE(existing.result->text.contains(L"A file now exists"));
}

TEST_CASE("wmprotect setup: destroying a keygen run does not end the packer") {
	Scratch scratch;
	const Stub stub(scratch.root / L"packer");
	const fs::path started = scratch.root / L"started";
	const fs::path go = scratch.root / L"go";
	const fs::path finished = scratch.root / L"finished";
	stub.script(L"keygen", { "mark=" + utf8(started), "waitfile=" + utf8(go), "stdin", "mark=" + utf8(finished), "exit=0" });
	const std::array<std::wstring_view, 2> passwords { sentinel, sentinel };
	const RunRequest request = keygen_request(stub.exe, scratch.root / L"new.wmdevkey", L"");
	CHECK(request.outlives_hivewe);
	auto run = wmprotect::start(request, passwords, {});
	REQUIRE(run.has_value());
	for (int i = 0; i < 3000 && !fs::exists(started); ++i) {
		std::this_thread::sleep_for(10ms);
	}
	REQUIRE(fs::exists(started));
	// The destructor waits for the packer instead of ending it.
	std::thread destroyer([&]() { run->reset(); });
	std::this_thread::sleep_for(500ms);
	CHECK_FALSE(fs::exists(finished));
	write_file(go, "x");
	destroyer.join();
	CHECK(fs::exists(finished));
}

TEST_CASE("wmprotect setup: creating the project file does not wait for ever for a busy packer") {
	Scratch scratch;
	const Stub stub(scratch.root / L"packer");
	stub.version();
	const fs::path source = scratch.root / L"source.json";
	write_file(source, "{}");
	const fs::path project = scratch.root / L"Map.w3x.wmproject.json";
	stub.script(L"project-init", { "copy=" + utf8(source) + "|" + utf8(project), "exit=0" });

	// Another run that does not end by itself, as a hung keygen is one.
	const Stub other(scratch.root / L"other");
	other.script(L"--version", { "sleep=60000" });
	for (const bool version_known : { false, true }) {
		CAPTURE(version_known);
		if (version_known) {
			CHECK(version_of(stub.exe).usable);
		}
		auto held = start(version_request(other.exe, 20000ms), {}, {});
		REQUIRE(held.has_value());
		const auto created = create_project_file(stub.exe, project, 200ms);
		REQUIRE_FALSE(created.has_value());
		CHECK((created.error() == L"wmprotect is busy with another task. Try again once it has finished."));
		CHECK((stub.starts(L"project-init") == 0));
		CHECK_FALSE(fs::exists(project));
	}
	CHECK(create_project_file(stub.exe, project, 200ms).has_value());
}

TEST_CASE("wmprotect setup: the fingerprint is asked again only when the key file or the packer changed") {
	Scratch scratch;
	const Stub stub(scratch.root / hostile_name);
	stub.version();
	stub.script(L"fingerprint", { "out=" + std::string(print), "exit=0" });
	const fs::path key = scratch.root / L"dev Ключ.wmdevkey";
	write_file(key, "key");
	const auto ask = [&]() { return ask_fingerprint(stub.exe, key, never).value(); };
	const std::wstring expected(print.begin(), print.end());

	CHECK((ask().fingerprint == expected));
	CHECK((ask().fingerprint == expected));
	CHECK((stub.starts(L"fingerprint") == 1));
	touch(key);
	CHECK((ask().fingerprint == expected));
	CHECK((stub.starts(L"fingerprint") == 2));
	touch(stub.exe);
	CHECK((ask().fingerprint == expected));
	CHECK((stub.starts(L"fingerprint") == 3));

	// "No developer key" is an answer about the file too.
	stub.script(L"fingerprint", { "err=error bad_key_file: x", "exit=3" });
	touch(key);
	CHECK(ask().bad_key);
	CHECK(ask().bad_key);
	CHECK((stub.starts(L"fingerprint") == 4));

	// Any other failure is asked again.
	stub.script(L"fingerprint", { "err=error internal: x", "exit=6" });
	touch(key);
	CHECK(ask().fingerprint.empty());
	CHECK(ask().fingerprint.empty());
	CHECK((stub.starts(L"fingerprint") == 6));
}
