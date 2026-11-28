#define DOCTEST_CONFIG_USE_STD_HEADERS
#include <doctest/doctest.h>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <winioctl.h>
#include <sddl.h>

import std;
import VscodeProject;

namespace fs = std::filesystem;
using vscode_project::Problem;

// Asana 1220983037699003: which map folder belongs to a VS Code (warcraft.json) project. Nothing is ever started here.

namespace {
	/// A temporary folder whose path holds spaces and characters outside every single code page.
	struct ScratchFolder {
		fs::path root = fs::temp_directory_path() / (L"hivewe vscode project Übung 地图 " + std::to_wstring(std::random_device {}()));

		ScratchFolder() {
			fs::create_directories(root);
			root.make_preferred();
		}
		~ScratchFolder() {
			std::error_code ec;
			fs::remove_all(root, ec);
		}
		ScratchFolder(const ScratchFolder&) = delete;
		ScratchFolder& operator=(const ScratchFolder&) = delete;

		fs::path file(const fs::path& relative, const std::string_view content) const {
			const fs::path path = root / relative;
			fs::create_directories(path.parent_path());
			std::ofstream(path, std::ios::binary) << content;
			return path;
		}
		fs::path folder(const fs::path& relative) const {
			const fs::path path = root / relative;
			fs::create_directories(path);
			return path;
		}
	};

	std::string utf8(const std::wstring_view text) {
		const std::u8string bytes = fs::path(text).u8string();
		return std::string(bytes.begin(), bytes.end());
	}

	/// The text of a project file with this "mapdir", escaped as JSON.
	std::string with_mapdir(const std::wstring_view mapdir) {
		std::string escaped;
		for (const char c : utf8(mapdir)) {
			if (c == '\\' || c == '"') {
				escaped += '\\';
			}
			if (c == '\0') {
				escaped += "\\u0000";
			} else {
				escaped += c;
			}
		}
		return "{\"mapdir\": \"" + escaped + "\"}";
	}

	bool is_project(const vscode_project::Detection& detection) {
		return std::holds_alternative<vscode_project::Project>(detection);
	}

	bool is_none(const vscode_project::Detection& detection) {
		return std::holds_alternative<vscode_project::NoProject>(detection);
	}

	/// The problem of a broken project. Fails the test for any other result.
	vscode_project::BrokenProject broken(const vscode_project::Detection& detection) {
		const auto* result = std::get_if<vscode_project::BrokenProject>(&detection);
		REQUIRE(result != nullptr);
		return *result;
	}

	/// A directory junction (no privilege needed, unlike a symbolic link).
	bool make_junction(const fs::path& link, const fs::path& target) {
		struct Header {
			DWORD tag;
			WORD data_length;
			WORD reserved;
			WORD substitute_offset;
			WORD substitute_length;
			WORD print_offset;
			WORD print_length;
		};
		fs::create_directory(link);
		// The path inside a junction takes backslashes only.
		const std::wstring substitute = L"\\??\\" + fs::path(target).make_preferred().wstring();
		const std::size_t name_bytes = substitute.size() * sizeof(wchar_t);
		// Both names end with a NUL, the print name is empty.
		std::vector<std::byte> buffer(sizeof(Header) + name_bytes + 2 * sizeof(wchar_t), std::byte { 0 });
		const Header header { IO_REPARSE_TAG_MOUNT_POINT, static_cast<WORD>(buffer.size() - 8), 0, 0, static_cast<WORD>(name_bytes),
			static_cast<WORD>(name_bytes + sizeof(wchar_t)), 0 };
		std::memcpy(buffer.data(), &header, sizeof(header));
		std::memcpy(buffer.data() + sizeof(Header), substitute.data(), name_bytes);

		const HANDLE folder = CreateFileW(
			link.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr
		);
		if (folder == INVALID_HANDLE_VALUE) {
			return false;
		}
		DWORD returned = 0;
		const BOOL made = DeviceIoControl(
			folder, FSCTL_SET_REPARSE_POINT, buffer.data(), static_cast<DWORD>(buffer.size()), nullptr, 0, &returned, nullptr
		);
		CloseHandle(folder);
		std::error_code ec;
		return made && fs::equivalent(link, target, ec);
	}

	bool set_access(const fs::path& file, const wchar_t* descriptor) {
		PSECURITY_DESCRIPTOR security = nullptr;
		if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(descriptor, SDDL_REVISION_1, &security, nullptr)) {
			return false;
		}
		const BOOL set = SetFileSecurityW(file.c_str(), DACL_SECURITY_INFORMATION, security);
		LocalFree(security);
		return set;
	}
}

TEST_CASE("vscode project: mapdir is read from the project text") {
	const auto mapdir = [](const std::string_view text) {
		const auto result = vscode_project::parse_mapdir(text);
		REQUIRE(result.has_value());
		return *result;
	};
	CHECK(mapdir(R"({"mapdir": "Arena.w3x"})") == L"Arena.w3x");
	CHECK(mapdir("{\"mapdir\": \"" + utf8(L"Über 地图.w3x") + "\"}") == L"Über 地图.w3x");
	CHECK(mapdir("\xEF\xBB\xBF{\r\n\t\"mapdir\": \"a\"\r\n}\r\n") == L"a");
	CHECK(mapdir(R"({"files": [], "lua": {"mapdir": 5, "x": [{"mapdir": "no"}]}, "mapdir": "yes", "n": 1.5})") == L"yes");
	// Of repeated entries the last counts.
	CHECK(mapdir(R"({"mapdir": "first", "mapdir": "last"})") == L"last");
	CHECK(mapdir(R"({"mapdir": 5, "mapdir": "last"})") == L"last");
	CHECK(mapdir(R"({"mapdir": {"a": 1}, "mapdir": "last"})") == L"last");
}

TEST_CASE("vscode project: a project text without a usable mapdir says why") {
	const auto problem = [](const std::string_view text) {
		const auto result = vscode_project::parse_mapdir(text);
		REQUIRE(!result.has_value());
		return result.error().problem;
	};
	for (const char* text : { "{}", R"({"MapDir": "a"})", R"({"mapdir": ""})", R"({"mapdir": 5})", R"({"mapdir": null})",
			 R"({"mapdir": true})", R"({"mapdir": ["a"]})", R"({"mapdir": {"mapdir": "a"}})", R"({"other": {"mapdir": "a"}})",
			 R"({"mapdir": "a", "mapdir": 1})", R"({"mapdir": "a", "mapdir": []})" }) {
		CHECK_MESSAGE(problem(text) == Problem::no_mapdir, text);
	}
	for (const char* text : { "[]", R"([{"mapdir": "a"}])", R"("mapdir")", "5", "null", "true" }) {
		CHECK_MESSAGE(problem(text) == Problem::not_an_object, text);
	}
}

TEST_CASE("vscode project: damaged text is not valid JSON, with its line") {
	const auto line = [](const std::string_view text) {
		const auto result = vscode_project::parse_mapdir(text);
		REQUIRE(!result.has_value());
		CHECK(result.error().problem == Problem::invalid_json);
		return result.error().line.value_or(0);
	};
	CHECK(line("{\n\"mapdir\": \"a\",\n\"x\": 1\n,}") == 4);
	CHECK(line("{\r\n\"mapdir\" \"a\"\r\n}") == 2);
	CHECK(line("") == 1);
	CHECK(line("\n\n") == 3);
	CHECK(line("{\"mapdir\": \"a\n\"}") == 1);
	CHECK(line("{\"mapdir\": \"a\"}\n// comment") == 2);
	CHECK(line("{\"mapdir\": \"a\"} {}") == 1);
	CHECK(line("{\"mapdir\": \"a\",}") == 1);
	CHECK(line("{'mapdir': 'a'}") == 1);
	CHECK(line("{\"mapdir\": \"a\", \"n\": NaN}") == 1);
	CHECK(line("{\"mapdir\": \"a\", \"n\": 1e999999}") == 1);
	// A NUL byte, also behind a complete object.
	CHECK(line(std::string("{\"mapdir\": \"a\"}\n\0garbage", 24)) == 2);
	CHECK(line(std::string("{\"mapdir\": \"a\"}\0", 16)) == 1);
	// One byte order mark is allowed, not two.
	CHECK(line("\xEF\xBB\xBF\xEF\xBB\xBF{\"mapdir\": \"a\"}") == 1);
	CHECK(line("\xEF\xBB{\"mapdir\": \"a\"}") == 1);
	// Invalid UTF-8 inside and outside a string, and UTF-16.
	CHECK(line("{\n\"mapdir\": \"\xFF\"}") == 2);
	CHECK(line("{\"mapdir\": \"\xC0\xAF\"}") == 1);
	CHECK(line("{\"mapdir\": \"\xE5\x9C\"}") == 1);
	CHECK(line("{\"mapdir\": \"a\"}\xFF") == 1);
	CHECK(line(std::string("\xFF\xFE{\0}\0", 6)) == 1);
}

TEST_CASE("vscode project: every cut of a project text fails without a mapdir") {
	const std::string full = "\xEF\xBB\xBF{\"files\": [\"a\", {\"b\": 1.5e3}], \"mapdir\": \"\xE5\x9C\xB0.w3x\", \"x\": true}";
	for (std::size_t length = 0; length < full.size(); ++length) {
		CHECK(!vscode_project::parse_mapdir(std::string_view(full).substr(0, length)).has_value());
	}
	CHECK(vscode_project::parse_mapdir(full).has_value());
}

TEST_CASE("vscode project: nesting is limited to 64, also 100000 deep") {
	const auto nested = [](const int lists) {
		return "{\"mapdir\": \"a\", \"x\": " + std::string(lists, '[') + std::string(lists, ']') + "}";
	};
	CHECK(vscode_project::parse_mapdir(nested(vscode_project::max_depth - 1)).has_value());
	for (const int lists : { vscode_project::max_depth, 1000, 100'000 }) {
		const auto result = vscode_project::parse_mapdir(nested(lists));
		REQUIRE(!result.has_value());
		CHECK(result.error().problem == Problem::too_deep);
	}
	std::string objects;
	for (int i = 0; i < 100'000; ++i) {
		objects += "{\"a\":";
	}
	CHECK(vscode_project::parse_mapdir(objects).error().problem == Problem::too_deep);
	CHECK(vscode_project::parse_mapdir(std::string(100'000, '[')).error().problem == Problem::too_deep);
}

TEST_CASE("vscode project: large and wide texts are read up to 1 MiB") {
	// Many objects side by side: a reader that goes through them again for each one would not finish.
	std::string wide = "{\"x\": [";
	while (wide.size() < vscode_project::max_file_bytes - 100) {
		wide += "{},";
	}
	wide += "{}], \"mapdir\": \"a\"}";
	REQUIRE(wide.size() <= vscode_project::max_file_bytes);
	CHECK(vscode_project::parse_mapdir(wide) == std::wstring(L"a"));

	std::string exact = "{\"mapdir\": \"a\"}";
	exact.resize(vscode_project::max_file_bytes, ' ');
	CHECK(vscode_project::parse_mapdir(exact).has_value());
	exact.push_back(' ');
	CHECK(vscode_project::parse_mapdir(exact).error().problem == Problem::too_large);
}

TEST_CASE("vscode project: mapdir is resolved by name as node does it") {
	const auto resolved = [](const std::wstring_view root, const std::wstring_view mapdir) {
		const auto result = vscode_project::resolve_mapdir(root, mapdir);
		return result ? result->wstring() : std::wstring(L"refused");
	};
	const wchar_t* root = L"D:\\Maps\\Arena";
	CHECK(resolved(root, L"X.w3x") == L"D:\\Maps\\Arena\\X.w3x");
	CHECK(resolved(root, L".\\X.w3x\\") == L"D:\\Maps\\Arena\\X.w3x");
	CHECK(resolved(root, L"sub//..///X.w3x/") == L"D:\\Maps\\Arena\\X.w3x");
	CHECK(resolved(root, L".") == L"D:\\Maps\\Arena");
	CHECK(resolved(root, L"..\\..\\..\\..\\a") == L"D:\\a");
	CHECK(resolved(root, L"\\other\\a") == L"D:\\other\\a");
	CHECK(resolved(root, L"/") == L"D:\\");
	CHECK(resolved(root, L"E:/a/./b/") == L"E:\\a\\b");
	CHECK(resolved(root, L"\\\\server\\share\\a\\..\\b") == L"\\\\server\\share\\b");
	CHECK(resolved(root, L"-a b&|^%!()=;,'") == L"D:\\Maps\\Arena\\-a b&|^%!()=;,'");
	CHECK(resolved(L"\\\\server\\share\\p", L"\\a") == L"\\\\server\\share\\a");
	CHECK(resolved(L"D:\\", L"a") == L"D:\\a");
	for (const std::wstring_view refused : { std::wstring_view(L""), std::wstring_view(L"D:X.w3x"), std::wstring_view(L"D:"),
			 std::wstring_view(L"\\\\?\\D:\\Maps\\Arena\\X.w3x"), std::wstring_view(L"\\\\.\\D:\\Maps\\Arena\\X.w3x"),
			 std::wstring_view(L"//?/D:/X.w3x"), std::wstring_view(L"X.w3x\0", 6), std::wstring_view(L"\0", 1) }) {
		CHECK(!vscode_project::resolve_mapdir(root, refused));
	}
	CHECK(!vscode_project::resolve_mapdir(L"relative", L"a"));
	CHECK(!vscode_project::resolve_mapdir({}, L"a"));
	CHECK(vscode_project::resolve_mapdir(root, std::wstring(100'000, L'\\')).has_value());
}

TEST_CASE("vscode project: strictly below means inside, never the folder itself") {
	using vscode_project::is_strictly_below;
	CHECK(is_strictly_below(L"D:\\Maps\\Arena", L"d:\\maps\\ARENA\\X.w3x"));
	CHECK(is_strictly_below(L"D:\\", L"D:\\a"));
	CHECK(!is_strictly_below(L"D:\\Maps\\Arena", L"D:\\Maps\\Arena"));
	CHECK(!is_strictly_below(L"D:\\Maps\\Arena", L"D:\\Maps\\Arena\\"));
	CHECK(!is_strictly_below(L"D:\\Maps\\Arena", L"D:\\Maps\\Arena2\\X.w3x"));
	CHECK(!is_strictly_below(L"D:\\Maps\\Arena", L"D:\\Maps\\Arena\\..\\X.w3x"));
	CHECK(!is_strictly_below(L"D:\\Maps\\Arena", L"E:\\Maps\\Arena\\X.w3x"));
	CHECK(!is_strictly_below(L"D:\\", L"D:\\"));
}

TEST_CASE("vscode project: a mapdir that names the open map makes it a project") {
	const ScratchFolder scratch;
	const fs::path root = scratch.folder(L"-Arena Über 地图 &^%!()=;,'");
	const fs::path map = root / "X.w3x";
	fs::create_directories(map);
	fs::create_directories(root / "sub");

	const std::vector<std::wstring> matching { L"X.w3x", L".\\X.w3x", L"x.W3X", L"X.w3x\\", L"X.w3x/", L"sub\\..\\X.w3x",
		L"sub/../X.w3x", map.wstring(), map.wstring() + L"\\" };
	for (const std::wstring& mapdir : matching) {
		scratch.file(root / "warcraft.json", with_mapdir(mapdir));
		const auto detection = vscode_project::find_project(map);
		REQUIRE(is_project(detection));
		CHECK(std::get<vscode_project::Project>(detection).root == root);
		// The open map's path with a separator at the end, as the editor may hold it.
		CHECK(is_project(vscode_project::find_project(map.wstring() + L"\\")));
	}
}

TEST_CASE("vscode project: a project file that points elsewhere leaves the map alone") {
	const ScratchFolder scratch;
	const fs::path root = scratch.folder("Arena");
	const fs::path map = scratch.folder("Arena/X.w3x");
	scratch.folder("Arena/Y.w3x");
	// A map of the same name outside the project.
	const fs::path outside = scratch.folder("X.w3x");

	const std::vector<std::wstring> others { L"..\\X.w3x", L"D:X.w3x", L"\\\\?\\" + map.wstring(), L"\\\\.\\" + map.wstring(),
		std::wstring(L"X.w3x\0", 6), L".", L"..", L"\\", outside.wstring(), L"Y.w3x", L"X.w3x\\inside", L"missing", L"X",
		L"\\\\no-such-server\\share\\X.w3x", std::wstring(40'000, L'a'), L"a<b>|?" };
	for (const std::wstring& mapdir : others) {
		scratch.file("Arena/warcraft.json", with_mapdir(mapdir));
		CHECK(is_none(vscode_project::find_project(map)));
	}
}

TEST_CASE("vscode project: only the parent folder is looked at, and a folder of that name is no project file") {
	const ScratchFolder scratch;
	const fs::path map = scratch.folder("outer/Arena/X.w3x");
	CHECK(is_none(vscode_project::find_project(map)));
	// Two levels up.
	scratch.file("outer/warcraft.json", with_mapdir(L"Arena\\X.w3x"));
	CHECK(is_none(vscode_project::find_project(map)));
	scratch.file("outer/warcraft.json", "garbage");
	CHECK(is_none(vscode_project::find_project(map)));
	// Inside the map folder itself.
	scratch.file("outer/Arena/X.w3x/warcraft.json", "garbage");
	CHECK(is_none(vscode_project::find_project(map)));

	scratch.folder("outer/Arena/warcraft.json");
	CHECK(is_none(vscode_project::find_project(map)));

	CHECK(is_none(vscode_project::find_project({})));
	CHECK(is_none(vscode_project::find_project(L"C:\\")));
	CHECK(is_none(vscode_project::find_project(scratch.root / "missing" / "X.w3x")));
	CHECK(is_none(vscode_project::find_project(scratch.root / "a<b>|?" / "X.w3x")));
	CHECK(is_none(vscode_project::find_project(scratch.root / std::wstring(40'000, L'a') / "X.w3x")));
}

TEST_CASE("vscode project: a damaged project file is reported with its folder") {
	const ScratchFolder scratch;
	const fs::path root = scratch.folder("Arena");
	const fs::path map = scratch.folder("Arena/X.w3x");
	const auto problem_of = [&](const std::string& content) {
		scratch.file("Arena/warcraft.json", content);
		const auto result = broken(vscode_project::find_project(map));
		CHECK(result.root == root);
		CHECK(result.system_error.empty());
		return result;
	};

	CHECK(problem_of("{\n\n\n x}").problem == Problem::invalid_json);
	CHECK(problem_of("{\n\n\n x}").line == std::optional<std::size_t>(4));
	CHECK(problem_of("").problem == Problem::invalid_json);
	CHECK(problem_of("[]").problem == Problem::not_an_object);
	CHECK(problem_of("\"X.w3x\"").problem == Problem::not_an_object);
	CHECK(problem_of("{}").problem == Problem::no_mapdir);
	CHECK(problem_of(R"({"mapdir": ""})").problem == Problem::no_mapdir);
	CHECK(problem_of(R"({"mapdir": 1})").problem == Problem::no_mapdir);
	CHECK(problem_of("{\"mapdir\": \"\xFF\"}").problem == Problem::invalid_json);
	CHECK(problem_of(std::string(100'000, '[')).problem == Problem::too_deep);

	std::string large = with_mapdir(L"X.w3x");
	large.resize(vscode_project::max_file_bytes, ' ');
	scratch.file("Arena/warcraft.json", large);
	CHECK(is_project(vscode_project::find_project(map)));
	large.push_back(' ');
	CHECK(problem_of(large).problem == Problem::too_large);
	large.resize(8 * vscode_project::max_file_bytes, ' ');
	CHECK(problem_of(large).problem == Problem::too_large);
	CHECK(is_project(vscode_project::find_project(map)) == false);
}

TEST_CASE("vscode project: a locked or denied project file is reported with the Windows error text") {
	const ScratchFolder scratch;
	const fs::path map = scratch.folder("Arena/X.w3x");
	const fs::path file = scratch.file("Arena/warcraft.json", with_mapdir(L"X.w3x"));

	{
		// Another program holds the file without sharing it.
		const HANDLE lock = CreateFileW(file.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
		REQUIRE(lock != INVALID_HANDLE_VALUE);
		const auto detection = vscode_project::find_project(map);
		CloseHandle(lock);
		const auto result = broken(detection);
		CHECK(result.problem == Problem::cannot_read);
		CHECK(!result.system_error.empty());
		CHECK(!result.system_error.contains(L'\n'));
		CHECK(!result.system_error.ends_with(L' '));
	}
	{
		// A locked range: the file opens, the read fails.
		const HANDLE lock = CreateFileW(
			file.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr
		);
		REQUIRE(lock != INVALID_HANDLE_VALUE);
		OVERLAPPED range {};
		REQUIRE(LockFileEx(lock, LOCKFILE_EXCLUSIVE_LOCK, 0, MAXDWORD, 0, &range));
		const auto detection = vscode_project::find_project(map);
		CloseHandle(lock);
		const auto result = broken(detection);
		CHECK(result.problem == Problem::cannot_read);
		CHECK(!result.system_error.empty());
	}

	// Everyone is denied reading the data.
	REQUIRE(set_access(file, L"D:P(D;;0x1;;;WD)(A;;FA;;;WD)"));
	const auto detection = vscode_project::find_project(map);
	REQUIRE(set_access(file, L"D:P(A;;FA;;;WD)"));
	const auto result = broken(detection);
	CHECK(result.problem == Problem::cannot_read);
	CHECK(!result.system_error.empty());

	CHECK(is_project(vscode_project::find_project(map)));
}

TEST_CASE("vscode project: junctions are followed") {
	const ScratchFolder scratch;
	const fs::path root = scratch.folder("Arena");
	const fs::path elsewhere = scratch.folder("elsewhere/real map");
	scratch.file("Arena/warcraft.json", with_mapdir(L"X.w3x"));

	// The map folder is a junction that points outside the project: it still matches, the extension reports what it dislikes.
	const fs::path map = root / "X.w3x";
	REQUIRE(make_junction(map, elsewhere));
	CHECK(is_project(vscode_project::find_project(map)));
	// Opened by its real place, there is no project file next to it.
	CHECK(is_none(vscode_project::find_project(elsewhere)));

	// "mapdir" names the open map by another name inside the project.
	const fs::path real = scratch.folder("Arena/Y.w3x");
	const fs::path alias = root / "alias";
	REQUIRE(make_junction(alias, real));
	scratch.file("Arena/warcraft.json", with_mapdir(L"alias"));
	CHECK(is_project(vscode_project::find_project(real)));
	CHECK(is_none(vscode_project::find_project(map)));

	fs::remove(map);
	fs::remove(alias);
}
