// The Qt-free client logic for `wmprotect` (.claude/plans/protected_build_plan.md step 2). No process is ever started here, except
// `cmd /c mklink` to make a junction in the temporary folder.
#define DOCTEST_CONFIG_USE_STD_HEADERS
#include <doctest/doctest.h>

#include <nlohmann/json.hpp>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <process.h>

import std;
import WmProtectClient;

namespace fs = std::filesystem;
using namespace wmprotect;

namespace {
	struct Scratch {
		fs::path root = fs::temp_directory_path() / ("hivewe_wmprotect_client_" + std::to_string(std::random_device {}()));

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

		fs::path folder(const fs::path& relative) const {
			const fs::path path = root / relative;
			fs::create_directories(path);
			return path;
		}
		fs::path file(const fs::path& relative) const {
			const fs::path path = root / relative;
			fs::create_directories(path.parent_path());
			std::ofstream(path, std::ios::binary) << "x";
			return path;
		}
	};

	std::wstring wide(const std::string& utf8) {
		return from_utf8(utf8);
	}

	StderrReader read_stderr(const std::string_view text) {
		StderrReader reader;
		reader.feed(text);
		reader.finish();
		return reader;
	}

	std::optional<Progress> read_progress(const std::string_view text) {
		ProgressReader reader;
		reader.feed(text);
		return reader.latest();
	}
}

TEST_CASE("wmprotect client: argument arrays of every command") {
	using Arguments = std::vector<std::wstring>;
	CHECK(version_arguments() == Arguments { L"--version", L"--json" });
	PackRequest request {
		.staging_folder = L"C:\\t\\stage",
		.target = L"D:\\m\\a.wmmap",
		.key_file = L"D:\\k\\me.wmdevkey",
		.project_file = L"D:\\m\\a.w3x.wmproject.json",
		.backup = std::nullopt,
	};
	Arguments expected { L"pack", L"C:\\t\\stage", L"D:\\m\\a.wmmap", L"--key", L"D:\\k\\me.wmdevkey", L"--project",
		L"D:\\m\\a.w3x.wmproject.json", L"--kind", L"map", L"--engine-key", L"release" };
	CHECK(pack_arguments(request) == expected);
	request.engine_key = EngineKey::test;
	request.backup = L"D:\\m\\a.wmbak";
	expected.back() = L"test";
	expected.insert(expected.end(), { L"--backup", L"D:\\m\\a.wmbak" });
	CHECK(pack_arguments(request) == expected);

	CHECK(inspect_arguments(L"D:\\a.wmmap") == Arguments { L"inspect", L"D:\\a.wmmap", L"--json" });
	CHECK(restore_arguments(L"D:\\a.wmbak", L"D:\\out") == Arguments { L"restore", L"D:\\a.wmbak", L"D:\\out" });
	CHECK(keygen_arguments(L"D:\\k.wmdevkey", L"Me") == Arguments { L"keygen", L"--out", L"D:\\k.wmdevkey", L"--name", L"Me" });
	CHECK(keygen_arguments(L"D:\\k.wmdevkey", L"") == Arguments { L"keygen", L"--out", L"D:\\k.wmdevkey" });
	CHECK(fingerprint_arguments(L"D:\\k.wmdevkey") == Arguments { L"fingerprint", L"D:\\k.wmdevkey" });
	CHECK(project_init_arguments(L"D:\\p.json") == Arguments { L"project-init", L"D:\\p.json", L"--kind", L"map" });
	CHECK(verify_arguments(L"D:\\a.wmmap") == Arguments { L"verify", L"D:\\a.wmmap" });
}

TEST_CASE("wmprotect client: the argument line round-trips hostile and non-ANSI strings") {
	const std::vector<std::wstring> arguments {
		L"Тест", L"日本語", L"🧪 emoji", L"quote \" inside", L"back\\slash", L"trailing\\", L"&|<>^%! ; and spaces  ",
		L"line\r\nbreak\ttab\x01\x1F", L"", L"--stdin-args", L"\x7F\x2028",
	};
	const auto line = argument_line(arguments);
	REQUIRE(line.has_value());
	CHECK(line->find('\n') == std::string::npos);
	CHECK(line->find('\r') == std::string::npos);
	CHECK_FALSE(line->starts_with("\xEF\xBB\xBF"));
	const nlohmann::json parsed = nlohmann::json::parse(*line);
	REQUIRE(parsed.is_array());
	REQUIRE(parsed.size() == arguments.size());
	for (std::size_t i = 0; i < arguments.size(); ++i) {
		CHECK(wide(parsed[i].get<std::string>()) == arguments[i]);
	}
	CHECK(argument_line(std::vector<std::wstring> {}) == std::string("[]"));
}

TEST_CASE("wmprotect client: the argument line refuses lone surrogates, NUL and more than 1 MiB") {
	const auto problem = [](const std::wstring& argument) {
		const auto line = argument_line(std::vector<std::wstring> { argument });
		REQUIRE_FALSE(line.has_value());
		return line.error();
	};
	CHECK((problem(std::wstring(1, static_cast<wchar_t>(0xD800))) == ArgumentProblem::lone_surrogate));
	CHECK((problem(std::wstring(1, static_cast<wchar_t>(0xDC00)) + L"a") == ArgumentProblem::lone_surrogate));
	CHECK((problem(std::wstring(1, static_cast<wchar_t>(0xD800)) + L"a") == ArgumentProblem::lone_surrogate));
	CHECK((problem(std::wstring(L"a\0b", 3)) == ArgumentProblem::nul_character));

	// ["..."] is four bytes around the text.
	const auto fits = argument_line(std::vector<std::wstring> { std::wstring(max_argument_line_bytes - 4, L'a') });
	REQUIRE(fits.has_value());
	CHECK(fits->size() == max_argument_line_bytes);
	CHECK((problem(std::wstring(max_argument_line_bytes - 3, L'a')) == ArgumentProblem::too_long));
	// Counted in bytes, not characters.
	CHECK((problem(std::wstring(max_argument_line_bytes / 2, L'я')) == ArgumentProblem::too_long));
}

TEST_CASE("wmprotect client: passwords") {
	CHECK_FALSE(check_password(L"correct horse \"battery\" Пароль 🧪").has_value());
	CHECK_FALSE(check_password(L" ").has_value());
	CHECK((check_password(L"") == PasswordProblem::empty));
	CHECK((check_password(L"a\nb") == PasswordProblem::line_break_or_nul));
	CHECK((check_password(L"a\rb") == PasswordProblem::line_break_or_nul));
	CHECK((check_password(L"a\r") == PasswordProblem::line_break_or_nul));
	CHECK((check_password(std::wstring(L"a\0", 2)) == PasswordProblem::line_break_or_nul));
	CHECK((check_password(std::wstring(1, static_cast<wchar_t>(0xDBFF))) == PasswordProblem::lone_surrogate));
	CHECK_FALSE(check_password(std::wstring(1024, L'a')).has_value());
	CHECK((check_password(std::wstring(1025, L'a')) == PasswordProblem::too_long));
	CHECK_FALSE(check_password(std::wstring(512, L'я')).has_value());
	CHECK((check_password(std::wstring(512, L'я') + L"a") == PasswordProblem::too_long));
	CHECK((check_password(std::wstring(342, L'日')) == PasswordProblem::too_long));
	std::wstring emoji;
	for (int i = 0; i < 256; ++i) {
		emoji += L"🧪";
	}
	CHECK_FALSE(check_password(emoji).has_value());
	CHECK((check_password(emoji + L"a") == PasswordProblem::too_long));
}

TEST_CASE("wmprotect client: progress lines") {
	REQUIRE(read_progress("progress 5 10\n").has_value());
	CHECK(read_progress("progress 5 10\n")->done == 5);
	CHECK(read_progress("progress 5 10\n")->total == 10);
	CHECK(read_progress("progress 5 10\r\n")->done == 5);
	CHECK(read_progress("progress 18446744073709551615 18446744073709551615\n")->done == 18446744073709551615ull);

	CHECK_FALSE(read_progress("progress 11 10\n").has_value());
	CHECK_FALSE(read_progress("progress -1 10\n").has_value());
	CHECK_FALSE(read_progress("progress 1 -10\n").has_value());
	CHECK_FALSE(read_progress("progress 5 99999999999999999999\n").has_value());
	CHECK_FALSE(read_progress("progress 99999999999999999999 99999999999999999999\n").has_value());
	CHECK_FALSE(read_progress("progress 5\nprogress  5 10\nprogress 5 10 x\nprogress5 10\n Progress 5 10\njunk\n\n").has_value());
	// A line that has not ended may be cut in the middle of a number.
	CHECK_FALSE(read_progress("progress 5 10").has_value());

	ProgressReader reader;
	for (const char c : std::string("junk\r\nprogress 4 10\nprogress 3 10\n")) {
		reader.feed(std::string_view(&c, 1));
	}
	CHECK(reader.latest()->done == 4);
	// A huge line without an end is dropped and does not stop later lines.
	reader.feed(std::string(1'000'000, 'x'));
	reader.feed(" progress 9 10\nprogress 6 10\n");
	CHECK(reader.latest()->done == 6);
}

TEST_CASE("wmprotect client: stderr lines") {
	const auto reader = read_stderr(
		"Picked up something from the Java runtime\r\n"
		"warning test_engine_key: the test key is used\n"
		"warning temp_file_left: C:\\x.tmp\n"
		"error bad_key_file: the key file is damaged\r\n"
		"\tat some.java.Frame\n"
		"error: not a code line\n"
		"error Bad: not a code\n"
		"error x:no space"
	);
	REQUIRE(reader.error().has_value());
	CHECK(reader.error()->code == "bad_key_file");
	CHECK(reader.error()->text == L"the key file is damaged");
	REQUIRE(reader.warnings().size() == 2);
	CHECK(reader.warnings()[0].code == "test_engine_key");
	CHECK(reader.warnings()[1].code == "temp_file_left");
	CHECK(reader.warnings()[1].text == L"C:\\x.tmp");
	CHECK(reader.details() == L"Picked up something from the Java runtime\n\tat some.java.Frame\nerror: not a code line\n"
							  L"error Bad: not a code\nerror x:no space");

	const auto twice = read_stderr("error limit: first\nerror internal: second");
	CHECK(twice.error()->code == "internal");

	// UTF-8 whatever the code page is, damaged bytes replaced.
	const auto unicode = read_stderr("warning temp_file_left: C:\\\xD0\xA2\\\xFF.tmp\n");
	CHECK(unicode.warnings().at(0).text == L"C:\\Т\\�.tmp");

	CHECK_FALSE(read_stderr("").error().has_value());
	CHECK(read_stderr("").details().empty());
}

TEST_CASE("wmprotect client: stderr stays bounded") {
	StderrReader reader;
	const std::string chunk(1024 * 1024, 'a');
	reader.feed("error internal: ");
	for (int i = 0; i < 8; ++i) {
		reader.feed(chunk);
	}
	reader.feed("\n");
	for (int i = 0; i < 1000; ++i) {
		reader.feed("warning temp_file_left: x\n");
	}
	reader.finish();
	CHECK_FALSE(reader.error().has_value());
	CHECK(reader.warnings().size() == max_warnings);
	CHECK(reader.details().size() <= 8 * 1024);
}

TEST_CASE("wmprotect client: every exit and error code has a text") {
	const std::vector<std::pair<int, std::vector<std::string_view>>> codes {
		{ 1, { "usage", "unsafe_argument", "bad_stdin_args", "stdin_bom", "kind_mismatch", "unsupported_kind" } },
		{ 2, { "input_missing", "input_link", "input_unreadable", "input_changed", "bad_name", "duplicate_name", "limit", "key_in_input",
				 "output_in_input", "bad_display_name" } },
		{ 3, { "bad_key_file", "wrong_password", "no_release_key", "password_eof", "password_empty", "password_mismatch",
				 "password_encoding" } },
		{ 4, { "output_exists", "output_not_empty", "output_failed", "target_not_replaced" } },
		{ 5, { "short_file", "bad_magic", "bad_major", "not_protected", "encrypted", "unknown_flag", "unknown_scheme", "bad_scheme_major",
				 "bad_header_size", "size_mismatch", "bad_segment_size", "bad_layout", "unknown_kind", "wrong_kind", "unknown_key_source",
				 "wrong_key_source", "needs_server_key", "unknown_engine_key", "test_key", "bad_kdf", "bad_signature_block",
				 "unknown_signature_alg", "bad_signature", "key_unwrap_failed", "index_auth_failed", "too_many_entries", "bad_record_size",
				 "tables_out_of_file", "raw_too_large", "data_out_of_range", "misaligned_offset", "stored_raw_mismatch", "bad_name",
				 "duplicate_name", "required_unusable", "unknown_version", "unknown_format", "unknown_compression", "format_extension",
				 "name_form", "bad_zlib", "raw_size_mismatch", "auth_failed", "hash_mismatch", "skipped", "io_error" } },
		{ 6, { "internal" } },
	};
	const std::array<std::string_view, 6> same_as_unknown {
		"usage", "unsafe_argument", "bad_stdin_args", "stdin_bom", "output_failed", "internal" };
	for (const auto& [exit_code, names] : codes) {
		const std::wstring unknown = describe_end(Command::verify, exit_code, "zzz_new_code").text;
		for (const std::string_view name : names) {
			const RunEnd end = describe_end(Command::verify, exit_code, name);
			CHECK((end.outcome == Outcome::failed));
			CHECK_MESSAGE(!end.text.empty(), name);
			// Its own text, not the one for an unknown code. For a few the two say the same.
			if (!std::ranges::contains(same_as_unknown, name)) {
				CHECK_MESSAGE(end.text != unknown, name);
			}
			// No codes in the text.
			CHECK(end.text.find(L'_') == std::wstring::npos);
		}
	}

	CHECK((describe_end(Command::pack, 0, "").outcome == Outcome::success));
	CHECK((describe_end(Command::pack, 1, "").outcome == Outcome::did_not_start));
	CHECK((describe_end(Command::pack, -1, "").outcome == Outcome::stopped));
	CHECK((describe_end(Command::pack, -1, "internal").outcome == Outcome::stopped));
	CHECK((describe_end(Command::pack, 7, "").outcome == Outcome::stopped));
	CHECK((describe_end(Command::pack, 0xF291, "").outcome == Outcome::stopped));
	CHECK((describe_end(Command::pack, static_cast<int>(0xC0000005), "").outcome == Outcome::stopped));
	for (int exit_code = 1; exit_code <= 6; ++exit_code) {
		const RunEnd end = describe_end(Command::pack, exit_code, "zzz_new_code");
		CHECK((end.outcome == Outcome::failed));
		CHECK_FALSE(end.text.empty());
		CHECK(end.text.find(L"zzz") == std::wstring::npos);
	}
	CHECK_FALSE(describe_end(Command::pack, 6, "").text.empty());

	CHECK(describe_end(Command::pack, 3, "wrong_password").text == L"The key password is wrong.");
	CHECK(describe_end(Command::restore, 3, "wrong_password").text == L"The backup password is wrong.");
	CHECK(describe_end(Command::restore, 5, "wrong_kind").text == L"Only a source backup can be restored.");
	CHECK(describe_end(Command::pack, 3, "no_release_key").text
		== L"This wmprotect has no release engine key yet. Build with the test key.");
	CHECK(describe_end(Command::pack, 4, "target_not_replaced").text
		== L"The backup was written, but the map file was not replaced because it is in use.");
	CHECK(describe_end(Command::pack, 4, "output_failed").text.find(L"Nothing was replaced.") != std::wstring::npos);
	CHECK(describe_end(Command::keygen, 4, "output_failed").text.find(L"map file") == std::wstring::npos);
	CHECK(describe_end(Command::verify, 5, "bad_name").text != describe_end(Command::pack, 2, "bad_name").text);
}

TEST_CASE("wmprotect client: the version answer") {
	const auto ok = parse_version("{\"packerVersion\": \"0.0.0\", \"interface\": 1}\n");
	REQUIRE(ok.has_value());
	CHECK(ok->packer_version == L"0.0.0");
	CHECK(parse_version("{\"interface\":1,\"packerVersion\":\"2\",\"later\":{\"a\":[1]}}").has_value());

	const auto error = [](const std::string_view text) {
		const auto result = parse_version(text);
		REQUIRE_FALSE(result.has_value());
		return result.error();
	};
	CHECK((error("{\"packerVersion\":\"1\",\"interface\":0}").problem == VersionProblem::too_old));
	CHECK((error("{\"packerVersion\":\"1\",\"interface\":2}").problem == VersionProblem::too_new));
	CHECK(version_error_text(error("{\"packerVersion\":\"1\",\"interface\":2}"))
		== L"This wmprotect is newer than HiveWE supports (interface 2).");

	const std::vector<std::string> refused {
		"",
		"wmprotect 0.0.0 interface 1",
		"{\"packerVersion\":\"1\",\"interface\":\"1\"}",
		"{\"packerVersion\":\"1\",\"interface\":1.0}",
		"{\"packerVersion\":\"1\",\"interface\":-1}",
		"{\"packerVersion\":\"1\",\"interface\":true}",
		"{\"packerVersion\":1,\"interface\":1}",
		"{\"packerVersion\":\"1\"}",
		"{\"interface\":1}",
		"{\"packerVersion\":\"1\",\"interface\":2,\"interface\":1}",
		"{\"packerVersion\":\"1\",\"interface\":1}x",
		"{\"packerVersion\":\"1\",\"interface\":1}{}",
		"\xEF\xBB\xBF{\"packerVersion\":\"1\",\"interface\":1}",
		std::string("{\"packerVersion\":\"1\",\"interface\":1}\0junk", 40),
		"{\"packerVersion\":\"1\",\"interface\":1",
		"{\"packerVersion\":\"\xFF\",\"interface\":1}",
		"[{\"packerVersion\":\"1\",\"interface\":1}]",
		"{\"packerVersion\":\"1\",\"interface\":1,\"deep\":" + std::string(1000, '[') + std::string(1000, ']') + "}",
		std::string(1'000'000, '['),
		"{\"packerVersion\":\"" + std::string(100'000, 'a') + "\",\"interface\":1}",
	};
	for (const std::string& text : refused) {
		CHECK_MESSAGE((error(text).problem == VersionProblem::not_wmprotect), text.substr(0, 80));
	}
	CHECK(version_error_text(error("")) == L"This file is not wmprotect.");
}

TEST_CASE("wmprotect client: the inspect answer") {
	const std::string full =
		"{\"interface\":1,\"packerVersion\":\"0.0.0\",\"protected\":true,\"refusal\":null,\"schemeMajor\":1,\"schemeMinor\":0,"
		"\"kind\":\"source\",\"keySource\":\"password\",\"engineKeyId\":null,\"testKey\":false,\"fileId\":\"00\",\"projectId\":\"3f\","
		"\"signatureValid\":true,\"publicKey\":\"ab\",\"fingerprint\":\"ABCD-EFGH\",\"signerName\":\"Лу\",\"mapIdentity\":\"cd\","
		"\"fileSize\":18446744073709551615}\n";
	const auto info = parse_inspect(full);
	REQUIRE(info.has_value());
	CHECK(info->is_protected);
	CHECK(info->signature_valid);
	CHECK(info->kind == "source");
	CHECK(info->test_key == false);
	CHECK_FALSE(info->refusal.has_value());
	CHECK_FALSE(info->engine_key_id.has_value());
	CHECK(info->project_id == "3f");
	CHECK(from_utf8(*info->signer_name) == L"Лу");
	CHECK(info->file_size == 18446744073709551615ull);

	const auto plain =
		parse_inspect("{\"interface\":1,\"packerVersion\":\"0\",\"protected\":false,\"signatureValid\":false,\"kind\":null}");
	REQUIRE(plain.has_value());
	CHECK_FALSE(plain->is_protected);
	CHECK_FALSE(plain->kind.has_value());

	// Cut off anywhere.
	for (std::size_t length = 0; length + 1 < full.size() - 1; ++length) {
		CHECK_FALSE(parse_inspect(std::string_view(full).substr(0, length)).has_value());
	}
	const std::string head = "{\"interface\":1,\"packerVersion\":\"0\",\"protected\":true";
	CHECK(parse_inspect(head + "}").has_value());
	CHECK_FALSE(parse_inspect(head + ",\"kind\":1}").has_value());
	CHECK_FALSE(parse_inspect(head + ",\"kind\":[\"map\"]}").has_value());
	CHECK_FALSE(parse_inspect(head + ",\"fileSize\":-1}").has_value());
	CHECK_FALSE(parse_inspect(head + ",\"fileSize\":18446744073709551616}").has_value());
	CHECK_FALSE(parse_inspect(head + ",\"testKey\":\"false\"}").has_value());
	CHECK_FALSE(parse_inspect(head + ",\"protected\":false}").has_value());
	CHECK_FALSE(parse_inspect(head + ",\"x\":" + std::string(1000, '[') + std::string(1000, ']') + "}").has_value());
	CHECK_FALSE(parse_inspect("{\"interface\":2,\"packerVersion\":\"0\",\"protected\":true}").has_value());
	CHECK_FALSE(parse_inspect("{\"interface\":1,\"packerVersion\":\"0\"}").has_value());
}

TEST_CASE("wmprotect client: which file may be started as the packer") {
	for (const wchar_t* path : { L"D:\\a\\wmprotect.bat", L"D:\\a\\wmprotect.cmd", L"D:\\a\\wmprotect.exe.", L"D:\\a\\wmprotect.exe ",
			 L"D:\\a\\wmprotect.exe:stream", L"D:\\a:stream\\wmprotect.exe", L"D:\\a\\other.exe", L"D:\\a\\xwmprotect.exe",
			 L"wmprotect.exe", L"a\\wmprotect.exe", L"D:wmprotect.exe", L"\\wmprotect.exe", L"\\\\server\\share\\wmprotect.exe",
			 L"//server/share/wmprotect.exe", L"\\\\?\\D:\\a\\wmprotect.exe", L"\\\\.\\D:\\a\\wmprotect.exe",
			 L"\"D:\\a\\wmprotect.exe\"", L"D:\\a\\wmprotect.exe\\", L"D:\\a\\wmprotect.exe & calc.bat" }) {
		CHECK_FALSE(is_packer_path_allowed(path));
		CHECK((check_packer(path) == PackerProblem::not_allowed));
	}
	CHECK(is_packer_path_allowed(L"D:\\Тест\\🧪\\wmprotect.exe"));
	CHECK(is_packer_path_allowed(L"d:/a & b %PATH% ^!/WmProtect.EXE"));

	CHECK((check_packer(L"") == PackerProblem::not_set));
	// The command line (program, --stdin-args and what command_line_length adds, 14 characters) must stay under 32767.
	const std::wstring tail = L"\\wmprotect.exe";
	const std::wstring longest = L"D:\\" + std::wstring(32766 - 14 - 3 - tail.size(), L'a') + tail;
	CHECK((check_packer(L"D:\\a" + longest.substr(3)) == PackerProblem::command_too_long));

	CHECK((check_packer(longest) == PackerProblem::not_found));

	// A missing file stays "not found" at any length.
	CHECK((check_packer(L"D:\\" + std::wstring(300, L'a') + tail) == PackerProblem::not_found));
	CHECK((check_packer(L"D:\\no such folder" + tail) == PackerProblem::not_found));

	// The real packer's launcher starts itself without end from a folder with ';' in its path.
	for (const wchar_t* path : { L"D:\\a;b\\wmprotect.exe", L"D:\\a ; b\\sub\\wmprotect.exe" }) {
		CHECK_FALSE(is_packer_path_allowed(path));
		CHECK((check_packer(path) == PackerProblem::folder_semicolon));
	}
}

TEST_CASE("wmprotect client: a packer that is there but cannot be run from its folder is still found, with the reason") {
	const Scratch scratch;
	const fs::path inside = L"wmprotect\\build\\jpackage\\wmprotect\\wmprotect.exe";

	const fs::path semicolon = scratch.folder(L"a ; b");
	CHECK_FALSE(find_packer_in(semicolon).has_value());
	const fs::path packer = scratch.file(L"a ; b" / inside);
	REQUIRE(find_packer_in(semicolon).has_value());
	CHECK(*find_packer_in(semicolon) == packer);
	CHECK((check_packer(packer) == PackerProblem::folder_semicolon));

	// 260 characters or more: Windows needs the \\?\ form to make or see anything there.
	const fs::path deep = scratch.root / std::wstring(100, L'a') / std::wstring(100, L'b') / std::wstring(60, L'c');
	const auto extended = [](const fs::path& path) { return fs::path(L"\\\\?\\" + path.native()); };
	fs::create_directories(extended((deep / inside).parent_path()));
	CHECK_FALSE(find_packer_in(deep).has_value());
	std::ofstream(extended(deep / inside), std::ios::binary) << "x";
	const auto found = find_packer_in(deep);
	const auto problem = check_packer(deep / inside);
	fs::remove_all(extended(scratch.root / std::wstring(100, L'a')));
	REQUIRE(found.has_value());
	CHECK(*found == deep / inside);
	CHECK((problem == PackerProblem::command_too_long));
}

TEST_CASE("wmprotect client: the packer is found in a WarMash folder with a non-ANSI path") {
	const Scratch scratch;
	const fs::path warmash = scratch.folder(L"Тест 🧪 & 日本");
	CHECK_FALSE(find_packer_in(warmash).has_value());
	CHECK_FALSE(find_packer_in({}).has_value());
	// A folder of that name is not the program.
	scratch.folder(L"other\\wmprotect\\build\\jpackage\\wmprotect\\wmprotect.exe");
	CHECK_FALSE(find_packer_in(scratch.root / "other").has_value());

	const fs::path packer = scratch.file(L"Тест 🧪 & 日本\\wmprotect\\build\\jpackage\\wmprotect\\wmprotect.exe");
	REQUIRE(find_packer_in(warmash).has_value());
	CHECK(*find_packer_in(warmash) == packer);
	CHECK_FALSE(check_packer(packer).has_value());
}

TEST_CASE("wmprotect client: project file and output names") {
	CHECK(project_file_path(L"D:\\a\\NCOW.w3x\\") == fs::path(L"D:\\a\\NCOW.w3x.wmproject.json"));
	CHECK(project_file_path(L"D:/a/NCOW.w3x") == fs::path(L"D:\\a\\NCOW.w3x.wmproject.json"));
	CHECK_FALSE(project_file_path(L"D:\\").has_value());
	CHECK_FALSE(project_file_path(L"").has_value());

	const auto outputs = default_outputs(L"D:\\a\\NCOW.W3X\\");
	REQUIRE(outputs.has_value());
	CHECK(outputs->target == fs::path(L"D:\\a\\NCOW.wmmap"));
	CHECK(outputs->backup == fs::path(L"D:\\a\\NCOW.wmbak"));
	CHECK(default_outputs(L"D:\\a\\Fire.v2.w3m")->target == fs::path(L"D:\\a\\Fire.v2.wmmap"));
	CHECK(default_outputs(L"D:\\a\\Fire.v2")->target == fs::path(L"D:\\a\\Fire.v2.wmmap"));
	CHECK(default_outputs(L"D:\\a\\.w3x")->target == fs::path(L"D:\\a\\.w3x.wmmap"));
	CHECK_FALSE(default_outputs(L"D:\\").has_value());
}

TEST_CASE("wmprotect client: build paths") {
	const Scratch scratch;
	const fs::path map = scratch.folder(L"Карта.w3x");
	scratch.folder(L"Карта.w3x\\sub");
	const fs::path key = scratch.file(L"keys\\me.wmdevkey");
	const BuildPaths good {
		.map_folder = map,
		.target = scratch.root / L"Карта.wmmap",
		.backup = scratch.root / L"Карта.wmbak",
		.key_file = key,
		.project_file = scratch.root / L"Карта.w3x.wmproject.json",
	};
	CHECK_FALSE(check_build_paths(good).has_value());
	// A name that merely starts like the map folder is outside.
	CHECK((containment(map, scratch.root / L"Карта.w3x2\\a.wmmap") == Containment::outside));

	const std::wstring root = scratch.root.wstring();
	for (const std::wstring& inside : {
			 root + L"\\Карта.w3x\\a.wmmap",
			 root + L"\\КАРТА.W3X\\a.wmmap",
			 root + L"\\keys\\..\\Карта.w3x\\a.wmmap",
			 root + L"\\Карта.w3x\\sub\\new\\a.wmmap",
			 root + L"/Карта.w3x/a.wmmap",
			 root + L"\\Карта.w3x.\\a.wmmap",
			 root + L"\\Карта.w3x",
		 }) {
		CHECK((containment(map, inside) == Containment::inside));
		BuildPaths paths = good;
		paths.target = inside;
		const auto error = check_build_paths(paths);
		REQUIRE(error.has_value());
		CHECK((error->path == PathRole::target));
		// A name ending in a dot is refused as such.
		CHECK((error->problem == (inside.contains(L".\\a") && !inside.contains(L"..") ? PathProblem::not_usable
																					  : PathProblem::inside_map_folder)));
	}

	BuildPaths paths = good;
	paths.key_file = scratch.file(L"Карта.w3x\\sub\\me.wmdevkey");
	CHECK((check_build_paths(paths)->path == PathRole::key_file));
	CHECK((check_build_paths(paths)->problem == PathProblem::inside_map_folder));
	paths = good;
	paths.backup = map / L"a.wmbak";
	CHECK((check_build_paths(paths)->path == PathRole::backup));

	const auto same = [&](const BuildPaths& checked, const PathRole first, const PathRole second) {
		const auto error = check_build_paths(checked);
		REQUIRE(error.has_value());
		CHECK((error->problem == PathProblem::same_file));
		CHECK((error->path == first));
		CHECK((error->other == second));
	};
	paths = good;
	paths.backup = root + L"\\КАРТА.WMMAP";
	same(paths, PathRole::target, PathRole::backup);
	paths = good;
	paths.target = key;
	same(paths, PathRole::target, PathRole::key_file);
	paths.target = root + L"\\Keys\\x\\..\\ME.wmdevkey";
	same(paths, PathRole::target, PathRole::key_file);
	paths = good;
	paths.backup = good.project_file;
	same(paths, PathRole::backup, PathRole::project_file);
	paths = good;
	paths.backup = std::nullopt;
	paths.target = good.project_file;
	same(paths, PathRole::target, PathRole::project_file);
	// A hard link is the same file under another name.
	const fs::path linked = scratch.root / "linked.wmmap";
	fs::create_hard_link(key, linked);
	paths = good;
	paths.target = linked;
	same(paths, PathRole::target, PathRole::key_file);

	for (const std::wstring& unusable : { std::wstring(L"a.wmmap"), std::wstring(L"\\a.wmmap"), std::wstring(L""), root + L"\\a.wmmap ",
			 root + L"\\a.wmmap.", root + L"\\a.wmmap:stream", L"\\\\?\\" + root + L"\\a.wmmap", std::wstring(L"\\\\.\\NUL") }) {
		paths = good;
		paths.target = unusable;
		const auto error = check_build_paths(paths);
		REQUIRE(error.has_value());
		CHECK((error->problem == PathProblem::not_usable));
	}
	CHECK(is_usable_path(root + L"\\ & | < > ^ % ! ; spaces\\..\\a.wmmap"));
}

TEST_CASE("wmprotect client: an existing output is only replaced when it is a protected file") {
	const Scratch scratch;
	const BuildPaths good {
		.map_folder = scratch.folder("map.w3x"),
		.target = scratch.root / L"Карта.wmmap",
		.backup = scratch.root / L"Карта.wmbak",
		.key_file = scratch.file("keys\\me.wmdevkey"),
		.project_file = scratch.root / "map.w3x.wmproject.json",
	};
	const auto refused = [](const BuildPaths& paths, const PathRole role) {
		const auto error = check_build_paths(paths);
		REQUIRE(error.has_value());
		CHECK((error->path == role));
		CHECK((error->problem == PathProblem::would_overwrite));
	};
	// WMPK, major 1, flags bit 0.
	const auto write_protected = [](const fs::path& path) {
		std::ofstream(path, std::ios::binary) << std::string("WMPK\x01\0\0\0\0\0\0\0\x01\0\0\0", 16);
	};

	for (const PathRole role : { PathRole::target, PathRole::backup }) {
		const fs::path output = role == PathRole::target ? good.target : *good.backup;
		std::ofstream(output, std::ios::binary) << "someone's own file, longer than a header";
		refused(good, role);
		std::ofstream(output, std::ios::binary | std::ios::trunc).flush();
		refused(good, role);

		write_protected(output);
		CHECK_FALSE(check_build_paths(good).has_value());
		// Locked by another program: it cannot be told what it is.
		const HANDLE lock = CreateFileW(output.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
		REQUIRE(lock != INVALID_HANDLE_VALUE);
		const auto locked = check_build_paths(good);
		CloseHandle(lock);
		REQUIRE(locked.has_value());
		CHECK((locked->path == role));
		CHECK((locked->problem == PathProblem::cannot_read));

		fs::remove(output);
		fs::create_directory(output);
		refused(good, role);
		fs::remove(output);
		CHECK_FALSE(check_build_paths(good).has_value());
	}
}

TEST_CASE("wmprotect client: junctions into and onto the map folder count as inside") {
	const Scratch scratch;
	// A name outside every single code page, as a user's TEMP folder may have.
	const fs::path map = scratch.folder(L"Карта 地图.w3x");
	const fs::path sub = scratch.folder(L"Карта 地图.w3x\\sub");
	const auto junction = [&](const fs::path& link, const fs::path& target) {
		const std::wstring command = L"mklink /J \"" + link.wstring() + L"\" \"" + target.wstring() + L"\" >nul 2>nul";
		return _wsystem(command.c_str()) == 0;
	};
	REQUIRE(junction(scratch.root / "to_map", map));
	REQUIRE(junction(scratch.root / "to_sub", sub));
	CHECK((containment(map, scratch.root / "to_map\\new.wmmap") == Containment::inside));
	CHECK((containment(map, scratch.root / "to_sub\\new\\new.wmmap") == Containment::inside));
	// The map folder itself reached through a junction.
	CHECK((containment(scratch.root / "to_map", map / "new.wmmap") == Containment::inside));
	CHECK(may_be_same_file(scratch.root / "to_map\\x.wmmap", map / "x.wmmap"));
	CHECK_FALSE(may_be_same_file(scratch.root / "x.wmmap", scratch.root / "x.wmbak"));
	// Take the junctions away before the folders are deleted.
	fs::remove(scratch.root / "to_map");
	fs::remove(scratch.root / "to_sub");
}

TEST_CASE("wmprotect client: what is staged and what blocks a build") {
	const std::vector<fs::path> listing {
		L".git\\config",
		L".git/objects/ab",
		L".vscode\\settings.json",
		L".hidden",
		L"war3map.w3i",
		L"war3map.w3i.hivewe-tmp",
		L"x.hivewe-tmp",
		L"sub\\y.hivewe-tmp",
		L"sub\\Z.HiveWE-TMP",
		L"sub\\.keep",
		L"sub\\.git\\config",
		L"Модели\\🧪.mdx",
	};
	const StagingPlan plan = plan_staging(listing);
	CHECK(plan.blocking.empty());
	CHECK(plan.files == std::vector<fs::path> { L"war3map.w3i", L"sub\\.keep", L"sub\\.git\\config", L"Модели\\🧪.mdx" });

	for (const wchar_t* name : { L"me.wmdevkey", L"sub\\deep\\ME.WMDEVKEY", L".wmdevkey", L"old.wmbak", L"sub\\old.WmMap",
			 L".git\\kept.wmdevkey", L"out.wmmap" }) {
		const StagingPlan refused = plan_staging(std::vector<fs::path> { L"war3map.w3i", name });
		CHECK(refused.blocking == std::vector<fs::path> { name });
		CHECK(refused.files == std::vector<fs::path> { L"war3map.w3i" });
	}
	CHECK(plan_staging(std::vector<fs::path> { L"a.wmmap.txt", L"wmdevkey" }).blocking.empty());
}

TEST_CASE("wmprotect client: maps that cannot be built") {
	const Scratch scratch;
	const fs::path startup = scratch.folder("data\\test map");
	const fs::path map = scratch.folder(L"maps\\Карта.w3x");
	CHECK_FALSE(find_map_problem(map, startup).has_value());
	CHECK((find_map_problem({}, startup) == MapProblem::not_saved));
	CHECK((find_map_problem(scratch.root / "missing.w3x", startup) == MapProblem::not_saved));
	CHECK((find_map_problem(scratch.file("file.w3x"), startup) == MapProblem::not_saved));
	CHECK((find_map_problem(startup, startup) == MapProblem::startup_map));
	CHECK((find_map_problem(scratch.root / "DATA\\.\\Test Map\\", startup) == MapProblem::startup_map));

	// A VS Code project next to the map, usable or broken.
	std::ofstream(scratch.root / "maps\\warcraft.json", std::ios::binary) << "{\"mapdir\": \"Карта.w3x\"}";
	CHECK((find_map_problem(map, startup) == MapProblem::vscode_project));
	std::ofstream(scratch.root / "maps\\warcraft.json", std::ios::binary) << "{";
	CHECK((find_map_problem(map, startup) == MapProblem::vscode_project));
	std::ofstream(scratch.root / "maps\\warcraft.json", std::ios::binary) << "{\"mapdir\": \"other.w3x\"}";
	CHECK_FALSE(find_map_problem(map, startup).has_value());
}
