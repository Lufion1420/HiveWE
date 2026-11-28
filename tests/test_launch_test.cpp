#define DOCTEST_CONFIG_USE_STD_HEADERS
#include <doctest/doctest.h>

#include "test_launch_process.h"

import std;
import TestLaunch;

namespace fs = std::filesystem;
using namespace std::chrono_literals;

// Asana 1220968779948100: Test Map with another program (for example WarMash). No program is ever started here; every "exe" is a text file.

namespace {
	/// A temporary folder whose path holds spaces and characters outside every single code page.
	struct ScratchFolder {
		fs::path root = fs::temp_directory_path() / (L"hivewe test launch Übung 地图 " + std::to_wstring(std::random_device {}()));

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

		fs::path file(const fs::path& relative, const std::string_view content = "x") const {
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
		/// A Java home with bin\javaw.exe and, unless `version` is empty, a release file.
		fs::path java(const fs::path& relative, const std::string_view version) const {
			file(relative / "bin" / "javaw.exe");
			if (!version.empty()) {
				file(relative / "release", std::format("IMPLEMENTOR=\"x\"\nJAVA_VERSION=\"{}\"\n", version));
			}
			return root / relative;
		}
	};

	std::string release(const std::string_view value_line) {
		return std::format("IMPLEMENTOR=\"Eclipse Adoptium\"\n{}\nOS_ARCH=\"x86_64\"\n", value_line);
	}
}

TEST_CASE("test launch: one argument per line, spaces, quotes and non-ASCII text stay inside their argument") {
	const auto arguments = test_launch::argument_lines(
		L"-Xmx6g\r\n-cp\r\n  C:\\Program Files\\Спиcок 地图\\lib\\*  \r\n\r\n   \n\t-window\n\"quoted value\"\n-name=two  spaces\n"
	);
	CHECK(arguments
		== std::vector<std::wstring> { L"-Xmx6g", L"-cp", L"C:\\Program Files\\Спиcок 地图\\lib\\*", L"-window", L"\"quoted value\"",
			L"-name=two  spaces" });
}

TEST_CASE("test launch: empty argument text gives no arguments") {
	CHECK(test_launch::argument_lines(L"").empty());
	CHECK(test_launch::argument_lines(L"\n \r\n\t\n").empty());
	CHECK(test_launch::argument_lines(L"last line without a newline") == std::vector<std::wstring> { L"last line without a newline" });
}

TEST_CASE("test launch: the {map} placeholder is found") {
	CHECK(test_launch::has_map_placeholder(L"-loadfile\n{map}"));
	CHECK(test_launch::has_map_placeholder(L"--map={map}"));
	CHECK(!test_launch::has_map_placeholder(L""));
	CHECK(!test_launch::has_map_placeholder(L"-loadfile\n{MAP}\n{ map }\nmap"));
}

TEST_CASE("test launch: {map} becomes the map path, as one argument") {
	const std::wstring map = L"D:\\My Maps\\Über 地图 (v2).w3x";
	CHECK(test_launch::substitute_map({ L"-loadfile", L"{map}", L"--map={map};again={map}", L"{MAP}" }, map)
		== std::vector<std::wstring> { L"-loadfile", map, L"--map=" + map + L";again=" + map, L"{MAP}" });
}

TEST_CASE("test launch: a map path that holds {map} is not expanded again") {
	CHECK(test_launch::substitute_map({ L"{map}{map}" }, L"C:\\{map}\\a") == std::vector<std::wstring> { L"C:\\{map}\\aC:\\{map}\\a" });
	CHECK(test_launch::substitute_map({ L"a{map}b" }, L"") == std::vector<std::wstring> { L"ab" });
}

TEST_CASE("test launch: an empty working folder means the folder of the program") {
	CHECK(test_launch::working_directory(L"C:\\Tools\\My Game\\game.exe", L"") == fs::path(L"C:\\Tools\\My Game"));
	CHECK(test_launch::working_directory(L"C:\\Tools\\game.exe", L"D:\\assets") == fs::path(L"D:\\assets"));
}

TEST_CASE("test launch: the checks after saving name what is missing, the program first") {
	using test_launch::Problem;
	const ScratchFolder scratch;
	const fs::path program = scratch.file("bin dir/launcher.exe");
	const fs::path folder = scratch.folder("work dir");
	const fs::path missing = scratch.root / "missing";
	const auto problem = [](const fs::path& exe, const fs::path& directory) {
		return test_launch::find_problem({ .program = exe, .arguments = L"", .folder = directory });
	};

	CHECK(!problem(program, folder));
	CHECK(!problem(program, {}));
	CHECK(problem({}, {}) == Problem::no_program);
	CHECK(problem({}, missing) == Problem::no_program);
	CHECK(problem(missing, folder) == Problem::program_not_found);
	CHECK(problem(missing, missing) == Problem::program_not_found);
	// A folder is not a program, and a file is not a folder.
	CHECK(problem(folder, {}) == Problem::program_not_found);
	CHECK(problem(program, missing) == Problem::folder_not_found);
	CHECK(problem(program, program) == Problem::folder_not_found);
	// Characters Windows refuses in a name, and a very long path.
	CHECK(problem(scratch.root / "a<b>|?.exe", {}) == Problem::program_not_found);
	CHECK(problem(scratch.root / std::wstring(40'000, L'a'), {}) == Problem::program_not_found);
	CHECK(problem(program, scratch.root / std::wstring(40'000, L'a')) == Problem::folder_not_found);
}

TEST_CASE("test launch: a relative program or folder is not found, whatever the current folder holds") {
	const ScratchFolder scratch;
	const fs::path program = scratch.file("launcher.exe");
	const fs::path previous = fs::current_path();
	fs::current_path(scratch.root);
	const bool relative_program = test_launch::program_exists(L"launcher.exe");
	const bool relative_folder = test_launch::working_folder_usable(L".");
	fs::current_path(previous);

	CHECK(!relative_program);
	CHECK(!relative_folder);
	CHECK(test_launch::program_exists(program));
}

TEST_CASE("test launch: prepare gives the program, the arguments one by one and the folder") {
	const ScratchFolder scratch;
	// Wide literals: a narrow one would go through the system code page.
	const fs::path program = scratch.file(L"Program Files/Jävá 地图/javaw.exe");
	const fs::path map = scratch.file(L"My Maps/地图 one.w3x");

	const auto command = test_launch::prepare({ .program = program, .arguments = L"-loadfile\n{map}\n\n-title\ntwo words", .folder = {} }, map);
	REQUIRE(command.has_value());
	CHECK(command->program == program);
	CHECK(command->directory == program.parent_path());
	CHECK(command->arguments == std::vector<std::wstring> { L"-loadfile", map.wstring(), L"-title", L"two words" });

	const fs::path folder = scratch.folder("core assets");
	const auto in_folder = test_launch::prepare({ .program = program, .arguments = L"-window", .folder = folder }, map);
	REQUIRE(in_folder.has_value());
	CHECK(in_folder->directory == folder);
	CHECK(in_folder->arguments == std::vector<std::wstring> { L"-window" });

	const auto refused = test_launch::prepare({ .program = program, .arguments = L"", .folder = scratch.root / "gone" }, map);
	REQUIRE(!refused.has_value());
	CHECK(refused.error() == test_launch::Problem::folder_not_found);
}

TEST_CASE("test launch: the WarMash preset is the verified command, with javaw.exe") {
	// Forward slashes, as a folder picker returns them, and a trailing one.
	const test_launch::Program preset
		= test_launch::warmash_preset(L"C:/Program Files/Eclipse Adoptium/jdk-21/bin/javaw.exe", L"D:/My Games/WarMash 地图/");

	CHECK(preset.program.wstring() == L"C:\\Program Files\\Eclipse Adoptium\\jdk-21\\bin\\javaw.exe");
	CHECK(preset.folder.wstring() == L"D:\\My Games\\WarMash 地图\\core\\assets");
	CHECK(test_launch::has_map_placeholder(preset.arguments));
	CHECK(test_launch::substitute_map(test_launch::argument_lines(preset.arguments), L"D:\\Maps\\a map.w3x")
		== std::vector<std::wstring> { L"-Xmx6g", L"-cp", L"D:\\My Games\\WarMash 地图\\desktop\\build\\install\\warsmash\\lib\\*",
			L"com.etheller.warsmash.desktop.DesktopLauncher", L"-window", L"-loadfile", L"D:\\Maps\\a map.w3x" });
}

TEST_CASE("test launch: an installed WarMash build is the newest jar next to desktop-*.jar") {
	const ScratchFolder scratch;
	const fs::path warmash = scratch.folder("War Mash");
	const fs::path lib = "War Mash/desktop/build/install/warsmash/lib";

	CHECK(!test_launch::warmash_installed_jar(warmash));
	scratch.folder(lib);
	CHECK(!test_launch::warmash_installed_jar(warmash));

	const fs::path core = scratch.file(lib / "core-1.0.jar");
	CHECK(!test_launch::warmash_installed_jar(warmash));

	const fs::path desktop = scratch.file(lib / "desktop-1.0.JAR");
	const fs::path other = scratch.file(lib / "newer.txt");
	scratch.folder(lib / "folder.jar");
	const auto now = fs::file_time_type::clock::now();
	fs::last_write_time(core, now - 1h);
	fs::last_write_time(desktop, now - 2h);
	fs::last_write_time(other, now);
	CHECK(test_launch::warmash_installed_jar(warmash) == core);

	fs::last_write_time(desktop, now - 1min);
	CHECK(test_launch::warmash_installed_jar(warmash) == desktop);
}

TEST_CASE("test launch: no installed build for a missing, relative or damaged WarMash folder") {
	const ScratchFolder scratch;
	CHECK(!test_launch::warmash_installed_jar({}));
	CHECK(!test_launch::warmash_installed_jar(L"relative"));
	CHECK(!test_launch::warmash_installed_jar(scratch.root / "missing"));
	CHECK(!test_launch::warmash_installed_jar(scratch.file("a file")));
	CHECK(!test_launch::warmash_installed_jar(scratch.root / std::wstring(40'000, L'a')));
	// "lib" is a file.
	scratch.file("broken/desktop/build/install/warsmash/lib");
	CHECK(!test_launch::warmash_installed_jar(scratch.root / "broken"));
}

TEST_CASE("test launch: Java versions are read from the release text") {
	const auto read = [](const std::string_view text) {
		const auto version = test_launch::parse_java_release(text);
		REQUIRE_MESSAGE(version.has_value(), version.error_or(""));
		return std::pair(version->text, version->major());
	};
	CHECK(read(release("JAVA_VERSION=\"21.0.12.1\"")) == std::pair(std::string("21.0.12.1"), 21));
	CHECK(read(release("JAVA_VERSION=\"17.0.20\"")) == std::pair(std::string("17.0.20"), 17));
	CHECK(read(release("JAVA_VERSION=\"1.8.0_411\"")) == std::pair(std::string("1.8.0_411"), 8));
	CHECK(read(release("JAVA_VERSION=\"25-ea\"")) == std::pair(std::string("25-ea"), 25));
	CHECK(read(release("JAVA_VERSION=\"21+35\"")) == std::pair(std::string("21+35"), 21));
	// Byte order mark, Windows line ends, no newline after the line.
	CHECK(read("\xEF\xBB\xBFJAVA_VERSION=\"21\"\r\nOS_NAME=\"Windows\"\r\n") == std::pair(std::string("21"), 21));
	CHECK(read("JAVA_VERSION=\"22.0.1\"") == std::pair(std::string("22.0.1"), 22));
	// The date line is a different key.
	CHECK(read("JAVA_VERSION_DATE=\"2026-08-18\"\nJAVA_VERSION=\"21.0.1\"\n") == std::pair(std::string("21.0.1"), 21));
	CHECK(test_launch::parse_java_release(release("JAVA_VERSION=\"21.0.12.1\""))->numbers == std::vector<int> { 21, 0, 12, 1 });
}

TEST_CASE("test launch: a damaged or truncated release text gives an error") {
	const std::vector<std::string> damaged {
		"",
		"\n\n\n",
		"IMPLEMENTOR=\"x\"\n",
		"JAVA_VERSION_DATE=\"2026-08-18\"\n",
		"JAVA_VERS",
		"JAVA_VERSION=",
		"JAVA_VERSION=\"",
		"JAVA_VERSION=\"21.0",
		"JAVA_VERSION=21.0.1\n",
		"JAVA_VERSION=\"\"",
		"JAVA_VERSION=\"abc\"",
		"JAVA_VERSION=\".21\"",
		"JAVA_VERSION=\"21.\"",
		"JAVA_VERSION=\"21..1\"",
		"JAVA_VERSION=\"-1\"",
		"JAVA_VERSION=\"21abc\"",
		"JAVA_VERSION=\"21 0\"",
		"JAVA_VERSION=\"99999999999999999999\"",
		"JAVA_VERSION=\"4000000000\"",
		"JAVA_VERSION=\"" + std::string(65, '1') + "\"",
		"JAVA_VERSION=\"" + std::string(60'000, '1') + "\"",
		std::string("JAVA_VERSION=\"2\0001\"", 18),
		std::string("\0\x01\x02\xFF\xFE binary", 12),
		std::string(60'000, '\n'),
	};
	for (const std::string& text : damaged) {
		const auto version = test_launch::parse_java_release(text);
		CHECK_MESSAGE(!version.has_value(), text.substr(0, 60));
		CHECK(!version.error_or("").empty());
	}
}

TEST_CASE("test launch: every cut of a release file reads or fails, never gives a shorter version") {
	const std::string full = release("JAVA_VERSION=\"21.0.12\"");
	for (std::size_t length = 0; length <= full.size(); ++length) {
		const auto version = test_launch::parse_java_release(std::string_view(full).substr(0, length));
		if (version) {
			CHECK(version->text == "21.0.12");
		}
	}
}

TEST_CASE("test launch: the release file is read from the Java home, also below non-ASCII folders") {
	const ScratchFolder scratch;
	const fs::path home = scratch.java(L"Eclipse Adoptium/jdk 21 地图", "21.0.12");
	const auto version = test_launch::read_java_version(home);
	REQUIRE(version.has_value());
	CHECK(version->text == "21.0.12");
}

TEST_CASE("test launch: a missing, odd or huge release file gives an error") {
	const ScratchFolder scratch;
	CHECK(!test_launch::read_java_version({}));
	CHECK(!test_launch::read_java_version(L"relative"));
	CHECK(!test_launch::read_java_version(scratch.root / "missing"));
	CHECK(!test_launch::read_java_version(scratch.java("no release", "")));
	CHECK(!test_launch::read_java_version(scratch.root / std::wstring(40'000, L'a')));

	scratch.folder("folder/release");
	CHECK(!test_launch::read_java_version(scratch.root / "folder"));

	scratch.file("empty/release", "");
	CHECK(!test_launch::read_java_version(scratch.root / "empty"));

	// Exactly the limit is still read; one byte more is refused even though the version line comes first.
	std::string content = "JAVA_VERSION=\"21\"\n";
	content.resize(test_launch::max_release_file_bytes, '#');
	scratch.file("limit/release", content);
	CHECK(test_launch::read_java_version(scratch.root / "limit").has_value());
	content.push_back('#');
	scratch.file("over/release", content);
	CHECK(!test_launch::read_java_version(scratch.root / "over"));
	content.resize(8 * 1024 * 1024, '#');
	scratch.file("huge/release", content);
	CHECK(!test_launch::read_java_version(scratch.root / "huge"));
}

TEST_CASE("test launch: the Java home is the folder above bin") {
	CHECK(test_launch::java_home_of(L"C:\\Java\\jdk 21\\bin\\javaw.exe") == fs::path(L"C:\\Java\\jdk 21"));
	CHECK(test_launch::java_home_of(L"C:\\Java\\jdk 21\\BIN\\java.exe") == fs::path(L"C:\\Java\\jdk 21"));
	CHECK(test_launch::java_home_of(L"C:\\ProgramData\\Oracle\\javapath\\javaw.exe").empty());
	CHECK(test_launch::java_home_of(L"javaw.exe").empty());
	CHECK(test_launch::java_home_of({}).empty());
}

TEST_CASE("test launch: installed Javas are listed newest first, unknown versions last, each once") {
	const ScratchFolder scratch;
	const fs::path java8 = scratch.java("vendor/jre-1.8", "1.8.0_411");
	const fs::path java9 = scratch.java("vendor/jdk-9", "9.0.4");
	const fs::path java17 = scratch.java("vendor/jdk-17", "17.0.20");
	const fs::path java21 = scratch.java(L"second vendor/jdk-21 地图", "21.0.12");
	const fs::path unknown = scratch.java("vendor/jdk-unknown", "");
	const fs::path damaged = scratch.java("vendor/jdk-damaged", "");
	scratch.file("vendor/jdk-damaged/release", "JAVA_VERSION=\"21");
	// Not installs: no javaw.exe, javaw.exe is a folder, a plain file, and one level too deep.
	scratch.file("vendor/only release/release", "JAVA_VERSION=\"30\"");
	scratch.folder("vendor/folder exe/bin/javaw.exe");
	scratch.file("vendor/readme.txt");
	scratch.java("vendor/deeper/jdk-31", "31");

	// JAVA_HOME points at an install that a vendor folder also holds.
	const std::vector<fs::path> folders { java17, scratch.root / "vendor", scratch.root / "second vendor", scratch.root / "missing",
		scratch.root / "vendor" / "readme.txt", fs::path(), fs::path(L"relative") };
	const auto installs = test_launch::find_java_installs(folders);

	std::vector<fs::path> homes;
	for (const auto& install : installs) {
		homes.push_back(install.home);
	}
	REQUIRE(homes.size() == 6);
	CHECK(std::vector<fs::path>(homes.begin(), homes.begin() + 4) == std::vector<fs::path> { java21, java17, java9, java8 });
	CHECK(std::vector<fs::path>(homes.begin() + 4, homes.end()) == std::vector<fs::path> { damaged, unknown });
	REQUIRE(installs[0].version.has_value());
	CHECK(installs[0].version->major() >= test_launch::warmash_java_major);
	CHECK(!installs[4].version.has_value());
	CHECK(!installs[5].version.has_value());
}

TEST_CASE("test launch: Java is looked for in JAVA_HOME and under Program Files") {
	const auto folders = test_launch::java_search_folders(L"D:\\jdk", L"C:\\Program Files");
	REQUIRE(folders.size() > 2);
	CHECK(folders.front() == fs::path(L"D:\\jdk"));
	CHECK(std::ranges::contains(folders, fs::path(L"C:\\Program Files\\Eclipse Adoptium")));
	CHECK(std::ranges::contains(folders, fs::path(L"C:\\Program Files\\Java")));
	CHECK(test_launch::java_search_folders({}, {}).empty());
	CHECK(test_launch::java_search_folders(L"D:\\jdk", {}) == std::vector<fs::path> { L"D:\\jdk" });
}

TEST_CASE("test launch: exit codes 0 and -1 are success, others are reported within 10 seconds") {
	for (const int success : { 0, -1 }) {
		CHECK(!test_launch::is_early_failure(success, 0ms));
		CHECK(!test_launch::is_early_failure(success, 1s));
		CHECK(!test_launch::is_early_failure(success, 1h));
	}
	// 0xC0000005, an access violation, arrives as a negative number.
	for (const int failure : { 1, 2, -2, 255, static_cast<int>(0xC0000005u), std::numeric_limits<int>::min() }) {
		CHECK(test_launch::is_early_failure(failure, 0ms));
		CHECK(test_launch::is_early_failure(failure, 9999ms));
		CHECK(test_launch::is_early_failure(failure, 10s));
		CHECK(!test_launch::is_early_failure(failure, 10001ms));
		CHECK(!test_launch::is_early_failure(failure, 1h));
	}
}

TEST_CASE("test launch: the reported run time is the nearest second, at least one") {
	CHECK(test_launch::reported_seconds(0ms) == 1);
	CHECK(test_launch::reported_seconds(400ms) == 1);
	CHECK(test_launch::reported_seconds(1400ms) == 1);
	CHECK(test_launch::reported_seconds(1600ms) == 2);
	CHECK(test_launch::reported_seconds(10s) == 10);
}

TEST_CASE("test launch: a path that ends in .exe may be started, whatever else it holds") {
	for (const wchar_t* program : { L"C:\\tools\\game.exe", L"C:\\Program Files\\My Game (x86)\\javaw.exe", L"C:\\TOOLS\\GAME.EXE",
									L"C:\\tools\\game.ExE", L"D:\\地图 Übung\\a&b %x% ^,;=\\игра 地图.exe", L"C:\\x.bat\\game.exe",
									L"C:\\tools\\run.bat.exe" }) {
		CHECK(test_launch::is_exe_program(program));
	}
}

TEST_CASE("test launch: anything that does not end in .exe is refused") {
	for (const wchar_t* program : {
			 L"C:\\tools\\run.bat", L"C:\\tools\\RUN.CMD", L"C:\\tools\\run.com", L"C:\\tools\\run", L"C:\\tools\\gameexe",
			 L"C:\\tools\\game.ex", L"C:\\tools\\game.exe2", L"C:\\tools.exe\\run.bat", L"C:\\tools.exe\\run",
			 // Windows ignores dots and spaces at the end of a name, and reads a stream name behind it.
			 L"C:\\tools\\run.bat.", L"C:\\tools\\run.cmd . .", L"C:\\tools\\game.exe.", L"C:\\tools\\game.exe ", L"C:\\tools\\game.exe . .",
			 L"C:\\tools\\game.exe::$DATA", L"C:\\tools\\game.exe:stream", L"C:\\tools\\game.exe\\",
			 // A Greek capital epsilon is not an ASCII "E".
			 L"C:\\tools\\game.\u0395XE", L"exe", L"...", L"" }) {
		CHECK(!test_launch::is_exe_program(program));
	}
}

TEST_CASE("test launch: Fill In takes the javaw.exe next to the chosen Java, otherwise the chosen program") {
	const ScratchFolder scratch;
	const fs::path javaw = scratch.file(L"jdk 地图/bin/javaw.exe");
	const fs::path java = scratch.file(L"jdk 地图/bin/java.exe");
	const fs::path other = scratch.file(L"tools/java.exe");

	CHECK(test_launch::java_window_program(java) == javaw);
	CHECK(test_launch::java_window_program(javaw) == javaw);
	CHECK(test_launch::java_window_program(other) == other);
}

TEST_CASE("test launch: white space and quotes around a path are removed, those inside stay") {
	const auto cleaned = [](const std::wstring_view text) { return test_launch::path_from_text(text).wstring(); };
	CHECK(cleaned(L"\"C:\\Program Files\\Jävá 地图\\bin\\javaw.exe\"") == L"C:\\Program Files\\Jävá 地图\\bin\\javaw.exe");
	CHECK(cleaned(L"  \t\" C:\\a folder \" \r\n") == L"C:\\a folder");
	CHECK(cleaned(L"\"C:\\only one") == L"C:\\only one");
	CHECK(cleaned(L"C:\\it's here (x)") == L"C:\\it's here (x)");
	CHECK(cleaned(L"").empty());
	CHECK(cleaned(L" \"\" ").empty());
	CHECK(cleaned(L"\"").empty());
}

TEST_CASE("test launch: {map} is a full path without a separator at the end") {
	CHECK(test_launch::map_argument(L"D:\\My Maps\\地图 folder\\").wstring() == L"D:\\My Maps\\地图 folder");
	CHECK(test_launch::map_argument(L"D:/My Maps/./one/../two.w3x").wstring() == L"D:\\My Maps\\two.w3x");
	CHECK(test_launch::map_argument(L"D:\\").wstring() == L"D:\\");
	CHECK(test_launch::map_argument(L"relative map").is_absolute());
	CHECK(test_launch::map_argument(L"relative map").filename() == fs::path(L"relative map"));
}

TEST_CASE("test launch: the output tail keeps the last bytes only") {
	test_launch::OutputTail tail;
	CHECK(tail.text().empty());
	tail.append("first\r\n");
	tail.append("");
	tail.append("second\r\n\r\n");
	CHECK(tail.text() == "first\nsecond");

	// Many small pieces without a newline: one very long line.
	const std::string piece(1000, 'a');
	for (int i = 0; i < 5000; ++i) {
		tail.append(piece);
	}
	tail.append("END");
	CHECK(tail.text().size() == test_launch::max_output_tail_bytes);
	CHECK(tail.text().ends_with("aaaEND"));
	CHECK(!tail.text().contains("second"));

	// One piece far larger than the tail.
	std::string huge(4 * 1024 * 1024, 'b');
	huge += "LAST";
	tail.append(huge);
	CHECK(tail.text().size() == test_launch::max_output_tail_bytes);
	CHECK(tail.text().ends_with("bbbLAST"));
}

TEST_CASE("test launch: the output tail at exactly the limit is whole, one byte more drops the first") {
	test_launch::OutputTail tail;
	std::string content(test_launch::max_output_tail_bytes, 'x');
	content.front() = 'F';
	tail.append(content);
	CHECK(tail.text() == content);
	tail.append("y");
	CHECK(tail.text() == content.substr(1) + "y");
}

TEST_CASE("test launch: binary output becomes readable and a cut character is dropped") {
	test_launch::OutputTail binary;
	binary.append(std::string_view("a\0b\x01\x1B\x7F\tc\n\nd \0\0\0", 16));
	CHECK(binary.text() == "a b   \tc\n\nd");

	test_launch::OutputTail nothing;
	nothing.append(std::string_view("\0\0\r\n \n", 6));
	CHECK(nothing.text().empty());

	// The cut falls inside a three byte character: its remaining bytes are left out.
	const std::string character = "\xE5\x9C\xB0";
	test_launch::OutputTail cut;
	cut.append(character);
	cut.append(std::string(test_launch::max_output_tail_bytes - 2, 'z'));
	CHECK(cut.text() == std::string(test_launch::max_output_tail_bytes - 2, 'z'));

	// Nothing was cut: the text stays as printed.
	test_launch::OutputTail whole;
	whole.append(character);
	CHECK(whole.text() == character);
}

// Asana 1220983037699003: Test Map runs a VS Code project through the WarMash extension. Nothing here starts node, Java or WarMash.

namespace {
	/// A Java 21 home, a WarMash folder with a jar, and the settings "Set Up WarMash..." makes of them.
	struct WarmashInstall {
		fs::path java_home;
		fs::path warmash;
		test_launch::Program settings;

		WarmashInstall(const ScratchFolder& scratch, const std::wstring& warmash_name = L"War Mash 地图") {
			java_home = scratch.java("jdk 21", "21.0.12");
			scratch.file(L"jdk 21/bin/java.exe");
			warmash = scratch.folder(warmash_name);
			scratch.file(warmash / L"desktop/build/install/warsmash/lib/desktop-1.0.jar");
			settings = test_launch::warmash_preset(java_home / "bin" / "javaw.exe", warmash);
		}
	};
}

TEST_CASE("test launch: the WarMash preset is recognised, with its folder and Java home") {
	const ScratchFolder scratch;
	// The ";" separates entries of a class path, the preset still holds one entry.
	const WarmashInstall install(scratch, L"-War Mash 地图 &^%!()=;,'");
	const auto setup = test_launch::recognise_warmash(install.settings);
	REQUIRE(setup.has_value());
	CHECK(setup->warmash_folder.wstring() == install.warmash.wstring());
	CHECK(setup->java_home.wstring() == install.java_home.wstring());

	// java.exe, any case of names, forward slashes.
	test_launch::Program typed = install.settings;
	typed.program = fs::path((install.java_home / "BIN" / "JAVA.EXE").generic_wstring());
	typed.arguments = L"-cp\n" + install.warmash.generic_wstring() + L"/Desktop/Build/Install/WarSmash/Lib/*\nMain";
	const auto again = test_launch::recognise_warmash(typed);
	REQUIRE(again.has_value());
	CHECK(again->warmash_folder.wstring() == install.warmash.wstring());
	CHECK(fs::equivalent(again->java_home, install.java_home));
}

TEST_CASE("test launch: any other program is not a WarMash setup") {
	const ScratchFolder scratch;
	const WarmashInstall install(scratch);
	const std::wstring lib = (install.warmash / L"desktop" / L"build" / L"install" / L"warsmash" / L"lib").wstring();
	const auto with_program = [&](const fs::path& program) {
		test_launch::Program settings = install.settings;
		settings.program = program;
		return test_launch::recognise_warmash(settings).has_value();
	};
	const auto with_arguments = [&](const std::wstring& arguments) {
		test_launch::Program settings = install.settings;
		settings.arguments = arguments;
		return test_launch::recognise_warmash(settings).has_value();
	};
	REQUIRE(with_arguments(L"-cp\n" + lib + L"\\*"));

	CHECK(!with_program({}));
	CHECK(!with_program(L"javaw.exe"));
	CHECK(!with_program(scratch.file("jdk 21/bin/game.exe")));
	CHECK(!with_program(scratch.file("jdk 21/bin/javaw.cmd")));
	CHECK(!with_program(scratch.file("jdk 21/javaw.exe")));
	CHECK(!with_program(install.java_home / "bin" / "javaw.exe."));
	CHECK(!with_program(scratch.root / "missing" / "bin" / "javaw.exe"));
	// A bin folder whose home has no release file, and an old Java.
	CHECK(!with_program(scratch.java("no release", "") / "bin" / "javaw.exe"));
	CHECK(!with_program(scratch.java("jdk 17", "17.0.2") / "bin" / "javaw.exe"));
	CHECK(!with_program(scratch.java("jdk 8", "1.8.0_411") / "bin" / "javaw.exe"));

	CHECK(!with_arguments(L""));
	CHECK(!with_arguments(L"-cp"));
	CHECK(!with_arguments(lib + L"\\*"));
	CHECK(!with_arguments(L"-classpath\n" + lib + L"\\*"));
	CHECK(!with_arguments(L"-cp\n-window\n" + lib + L"\\*"));
	CHECK(!with_arguments(L"-cp " + lib + L"\\*"));
	CHECK(!with_arguments(L"-cp\n" + lib));
	CHECK(!with_arguments(L"-cp\n" + lib + L"\\desktop-1.0.jar"));
	CHECK(!with_arguments(L"-cp\n\"" + lib + L"\\*\""));
	CHECK(!with_arguments(L"-cp\n\\desktop\\build\\install\\warsmash\\lib\\*"));
	CHECK(!with_arguments(L"-cp\nWarMash\\desktop\\build\\install\\warsmash\\lib\\*"));
	CHECK(!with_arguments(L"-cp\n" + (scratch.root / "missing").wstring() + L"\\desktop\\build\\install\\warsmash\\lib\\*"));
	CHECK(!with_arguments(L"-cp\n" + std::wstring(40'000, L'a') + L"\\desktop\\build\\install\\warsmash\\lib\\*"));
	// A lib folder without jar files.
	const fs::path empty = scratch.folder("empty/desktop/build/install/warsmash/lib");
	scratch.folder("empty/desktop/build/install/warsmash/lib/folder.jar");
	scratch.file("empty/desktop/build/install/warsmash/lib/readme.txt");
	CHECK(!with_arguments(L"-cp\n" + empty.wstring() + L"\\*"));
}

TEST_CASE("test launch: node.exe comes from the first drive letter folder of PATH that has it") {
	std::vector<std::wstring> asked;
	std::set<std::wstring> present { L"D:\\second\\node.exe", L"E:\\third\\node.exe", L"C:\\Program Files\\nodejs\\node.exe" };
	const auto exists = [&](const fs::path& path) {
		asked.push_back(path.wstring());
		return present.contains(path.wstring());
	};
	const fs::path program_files = L"C:\\Program Files";
	const auto find = [&](const std::wstring_view path) {
		const auto node = test_launch::find_node(path, program_files, exists);
		return node ? node->wstring() : std::wstring();
	};

	CHECK(find(L"C:\\first;D:/second;E:\\third") == L"D:\\second\\node.exe");
	CHECK(asked == std::vector<std::wstring> { L"C:\\first\\node.exe", L"D:\\second\\node.exe" });
	CHECK(find(L"E:\\third\\;D:\\second") == L"E:\\third\\node.exe");
	CHECK(find(L"\"D:\\second\";") == L"D:\\second\\node.exe");
	CHECK(find(L"") == L"C:\\Program Files\\nodejs\\node.exe");
	CHECK(find(L";;;C:\\first") == L"C:\\Program Files\\nodejs\\node.exe");
	// A ";" between quotes does not split the entry.
	asked.clear();
	find(L"\"C:\\a;D:\\second\"");
	REQUIRE(!asked.empty());
	CHECK(asked.front() == L"C:\\a;D:\\second\\node.exe");

	present.clear();
	CHECK(find(L"C:\\first;D:\\second").empty());
	CHECK(!test_launch::find_node(L"C:\\first", {}, exists));
}

TEST_CASE("test launch: relative, empty and network PATH folders are never asked about") {
	std::vector<std::wstring> asked;
	const auto exists = [&](const fs::path& path) {
		asked.push_back(path.wstring());
		return true;
	};
	const std::wstring path = std::wstring(L";.;..;relative;\\rooted;/rooted;\\\\server\\share;//server/share;\\\\?\\C:\\a;C:;C:relative;")
		+ L" ;%SystemRoot%;1:\\a;\"\";C:\\a" + std::wstring(1, L'\0') + L"b";
	CHECK(!test_launch::find_node(path, L"relative", exists));
	CHECK(asked.empty());
	CHECK(!test_launch::find_node(path, L"\\\\server\\share", exists));
	CHECK(asked.empty());
	// Whatever a folder is called, only node.exe inside it is asked about.
	const auto node = test_launch::find_node(L"C:\\tools\\node.cmd", {}, exists);
	REQUIRE(node.has_value());
	CHECK(node->wstring() == L"C:\\tools\\node.cmd\\node.exe");
}

TEST_CASE("test launch: node.cmd, node.bat and look-alikes on disk are never chosen") {
	const ScratchFolder scratch;
	const fs::path scripts = scratch.folder("scripts");
	for (const char* name : { "node", "node.cmd", "node.bat", "node.com", "node.exe.cmd", "nodejs.exe" }) {
		scratch.file(fs::path("scripts") / name);
	}
	scratch.folder("folder/node.exe");
	const fs::path real = scratch.file(L"real 地图/NODE.EXE");
	const std::wstring path = scripts.wstring() + L";" + (scratch.root / "folder").wstring() + L";" + real.parent_path().wstring();
	const auto node = test_launch::find_node(path, {}, test_launch::program_exists);
	REQUIRE(node.has_value());
	CHECK(fs::equivalent(*node, real));
	CHECK(!test_launch::find_node(scripts.wstring(), {}, test_launch::program_exists));
}

TEST_CASE("test launch: only a Node.js older than 22 is too old") {
	CHECK(test_launch::is_node_too_old(L"Node.js", 20));
	CHECK(test_launch::is_node_too_old(L"Node.js", 21));
	CHECK(!test_launch::is_node_too_old(L"Node.js", 22));
	CHECK(!test_launch::is_node_too_old(L"Node.js", 26));
	CHECK(!test_launch::is_node_too_old(L"", 0));
	CHECK(!test_launch::is_node_too_old(L"Bun", 1));
	CHECK(!test_launch::is_node_too_old(L"node.js", 1));
}

TEST_CASE("test launch: the version resource of a program is read without running it") {
	const auto system = test_launch::read_exe_version(L"C:\\Windows\\System32\\kernel32.dll");
	REQUIRE(system.has_value());
	CHECK(system->product_name.contains(L"Windows"));
	CHECK(system->major >= 6);

	// A copy below a folder outside every code page.
	const ScratchFolder scratch;
	const fs::path copy = scratch.root / L"node 地图.exe";
	fs::copy_file(L"C:\\Windows\\System32\\kernel32.dll", copy);
	const auto copied = test_launch::read_exe_version(copy.wstring());
	REQUIRE(copied.has_value());
	CHECK(copied->major == system->major);
}

TEST_CASE("test launch: a missing, relative or damaged program has no version") {
	const ScratchFolder scratch;
	CHECK(!test_launch::read_exe_version(L""));
	CHECK(!test_launch::read_exe_version(L"kernel32.dll"));
	CHECK(!test_launch::read_exe_version(scratch.root.wstring()));
	CHECK(!test_launch::read_exe_version((scratch.root / "missing.exe").wstring()));
	CHECK(!test_launch::read_exe_version(scratch.file("text.exe", "not a program").wstring()));
	CHECK(!test_launch::read_exe_version(scratch.file("empty.exe", "").wstring()));
	CHECK(!test_launch::read_exe_version(scratch.file("header.exe", "MZ" + std::string(4096, '\xFF')).wstring()));
	CHECK(!test_launch::read_exe_version((scratch.root / std::wstring(40'000, L'a')).wstring()));

	// A real program cut short at various places.
	std::ifstream source(L"C:\\Windows\\System32\\kernel32.dll", std::ios::binary);
	std::stringstream buffer;
	buffer << source.rdbuf();
	const std::string bytes = buffer.str();
	REQUIRE(bytes.size() > 4096);
	for (const std::size_t length : { std::size_t(64), std::size_t(512), std::size_t(4096), bytes.size() / 2, bytes.size() - 1024 }) {
		const auto path = scratch.file(std::format("cut {}.exe", length), std::string_view(bytes).substr(0, length));
		// Either result is fine, it must only come back.
		test_launch::read_exe_version(path.wstring());
	}
}

TEST_CASE("test launch: a path is refused when the code page lacks one of its characters") {
	constexpr unsigned latin = 1252;
	constexpr unsigned utf8 = 65001;
	CHECK(test_launch::fits_code_page(L"", latin));
	CHECK(test_launch::fits_code_page(L"D:\\Maps\\-Arena &|^%!()=;,'", latin));
	CHECK(test_launch::fits_code_page(L"D:\\Über\\Maps", latin));
	CHECK(!test_launch::fits_code_page(L"D:\\Über 地图", latin));
	CHECK(!test_launch::fits_code_page(L"D:\\地图", latin));
	// No look-alikes: a full width letter and a Polish one would otherwise become plain Latin ones.
	CHECK(!test_launch::fits_code_page(L"D:\\\xFF21", latin));
	CHECK(!test_launch::fits_code_page(L"D:\\\x0142", latin));
	CHECK(test_launch::fits_code_page(L"D:\\Über 地图", utf8));
	CHECK(!test_launch::fits_code_page(std::wstring(L"D:\\a") + wchar_t(0xD800), utf8));
	CHECK(!test_launch::fits_code_page(std::wstring(L"D:\\a") + wchar_t(0xD800), latin));
	CHECK(test_launch::fits_code_page(std::wstring(100'000, L'a'), latin));
	// An unknown code page accepts nothing.
	CHECK(!test_launch::fits_code_page(L"a", 12345));
	// The system's own.
	CHECK(test_launch::fits_code_page(L"C:\\Program Files", 0));
}

TEST_CASE("test launch: only the project and WarMash folders have to reach Java") {
	const ScratchFolder scratch;
	// All of these hold characters code page 1252 lacks (the scratch folder itself does).
	const fs::path node = scratch.file("node.exe");
	const fs::path cli = scratch.file("ext/dist/cli/main.js");
	const auto receives = [](const std::wstring& path) { return test_launch::fits_code_page(path, 1252); };
	using test_launch::RunProblem;
	const auto problem = [&](const fs::path& project, const fs::path& warmash) {
		return test_launch::find_run_problem(node, cli, project, warmash, scratch.root / "jdk", receives);
	};
	CHECK(!problem(L"D:\\Über", L"D:\\WarMash"));
	CHECK(problem(L"D:\\Über 地图", L"D:\\WarMash") == RunProblem::project_path_unreadable);
	CHECK(problem(L"D:\\Maps", L"D:\\Über 地图") == RunProblem::warmash_path_unreadable);
	CHECK(problem(L"D:\\地图", L"D:\\地图") == RunProblem::project_path_unreadable);
}

TEST_CASE("test launch: a project is run only when node and the command line are there") {
	const ScratchFolder scratch;
	const fs::path node = scratch.file("node.exe");
	const fs::path cli = scratch.file("ext/dist/cli/main.js");
	const auto receives = [](const std::wstring&) { return true; };
	using test_launch::RunProblem;
	const auto problem = [&](const fs::path& program, const fs::path& script, const fs::path& project) {
		return test_launch::find_run_problem(program, script, project, L"D:\\W", L"D:\\J", receives);
	};
	CHECK(!problem(node, cli, L"D:\\P"));
	CHECK(problem({}, cli, L"D:\\P") == RunProblem::node_not_found);
	CHECK(problem(scratch.root / "missing" / "node.exe", cli, L"D:\\P") == RunProblem::node_not_found);
	CHECK(problem(scratch.file("node.cmd"), cli, L"D:\\P") == RunProblem::node_not_found);
	CHECK(problem(node, {}, L"D:\\P") == RunProblem::cli_not_found);
	CHECK(problem(node, scratch.root / "ext" / "missing.js", L"D:\\P") == RunProblem::cli_not_found);
	CHECK(problem(node, scratch.root / "ext", L"D:\\P") == RunProblem::cli_not_found);
	CHECK(problem(node, cli, L"D:\\" + std::wstring(33'000, L'a')) == RunProblem::command_too_long);
}

TEST_CASE("test launch: the project command passes every path as one argument without a separator at the end") {
	const auto command = test_launch::project_command(L"C:/Program Files/nodejs/node.exe",
		L"C:\\Users\\a b\\.vscode\\extensions\\x\\dist\\cli\\main.js", L"D:\\-My 地图 &|^%!()=;,'\\", L"D:/Games/War Mash/",
		L"C:\\Java\\jdk 21\\");
	CHECK(command.program.wstring() == L"C:\\Program Files\\nodejs\\node.exe");
	CHECK(command.directory.wstring() == L"D:\\-My 地图 &|^%!()=;,'");
	CHECK(command.arguments
		== std::vector<std::wstring> { L"C:\\Users\\a b\\.vscode\\extensions\\x\\dist\\cli\\main.js", L"run",
			L"--project=D:\\-My 地图 &|^%!()=;,'", L"--warmash=D:\\Games\\War Mash", L"--java-home=C:\\Java\\jdk 21" });
	// A drive's root keeps its backslash.
	CHECK(test_launch::project_command(L"C:\\n.exe", L"C:\\m.js", L"D:\\", L"E:\\", L"C:\\j").arguments[2] == L"--project=D:\\");
}

TEST_CASE("test launch: the command line length follows Qt's quoting") {
	const auto length = [](const std::wstring& program, const std::vector<std::wstring>& arguments) {
		return test_launch::command_line_length({ .program = program, .arguments = arguments, .directory = {} });
	};
	// The expected lines are written out as Qt builds them: the program, a space, then " " and each argument.
	CHECK(length(L"C:\\n.exe", {}) == std::wstring_view(L"C:\\n.exe ").size());
	CHECK(length(L"C:\\a b\\n.exe", {}) == std::wstring_view(L"\"C:\\a b\\n.exe\" ").size());
	CHECK(length(L"C:\\n.exe", { L"run", L"" }) == std::wstring_view(L"C:\\n.exe  run \"\"").size());
	CHECK(length(L"C:\\n.exe", { L"a b", L"c\td" }) == std::wstring_view(L"C:\\n.exe  \"a b\" \"c\td\"").size());
	CHECK(length(L"C:\\n.exe", { L"--p=D:\\a b\\" }) == std::wstring_view(L"C:\\n.exe  \"--p=D:\\a b\"\\").size());
	CHECK(length(L"C:\\n.exe", { L"say\"x" }) == std::wstring_view(L"C:\\n.exe  say\\\"x").size());
	// a\\"b"" becomes a\\\\\"b\"\"
	CHECK(length(L"C:\\n.exe", { L"a\\\\\"b\"\"" }) == std::wstring_view(L"C:\\n.exe  a\\\\\\\\\\\"b\\\"\\\"").size());
}

TEST_CASE("test launch: a command line of 32767 characters is too long") {
	const ScratchFolder scratch;
	const fs::path node = scratch.file("node.exe");
	const fs::path cli = scratch.file("main.js");
	const auto receives = [](const std::wstring&) { return true; };
	const auto length_with = [&](const std::size_t name) {
		return test_launch::command_line_length(
			test_launch::project_command(node, cli, L"D:\\" + std::wstring(name, L'a'), L"D:\\W", L"D:\\J")
		);
	};
	// The longest project folder name that still gives 32766 characters.
	const std::size_t longest = test_launch::command_line_limit - length_with(1);
	CHECK(length_with(longest) == test_launch::command_line_limit - 1);
	const auto problem = [&](const std::size_t name) {
		return test_launch::find_run_problem(node, cli, L"D:\\" + std::wstring(name, L'a'), L"D:\\W", L"D:\\J", receives);
	};
	CHECK(!problem(longest));
	CHECK(problem(longest + 1) == test_launch::RunProblem::command_too_long);
}

TEST_CASE("test launch: VS Code extensions are in VSCODE_EXTENSIONS or the user profile") {
	CHECK(test_launch::vscode_extensions_folder(L"D:\\ext", L"C:\\Users\\a") == fs::path(L"D:\\ext"));
	CHECK(test_launch::vscode_extensions_folder({}, L"C:\\Users\\a") == fs::path(L"C:\\Users\\a\\.vscode\\extensions"));
	CHECK(test_launch::vscode_extensions_folder({}, {}).empty());
}

namespace {
	/// One entry of extensions.json, shaped as VS Code writes it.
	std::string extension_entry(const std::string_view id, const std::string_view location) {
		return std::string("{\"identifier\":{\"id\":\"") + std::string(id)
			+ "\"},\"version\":\"9\",\"location\":{\"$mid\":1,\"path\":\"/c:/x\",\"scheme\":\"file\"},\"relativeLocation\":\""
			+ std::string(location) + "\",\"metadata\":{\"pinned\":true,\"relativeLocation\":\"no\",\"identifier\":{\"id\":\"no\"}}}";
	}

	/// The folder name of the command line that was found, empty when none was. Checks the rest of the path.
	std::wstring found_extension(const fs::path& extensions) {
		const auto cli = test_launch::find_extension_cli(extensions);
		if (!cli) {
			return {};
		}
		const fs::path folder = cli->parent_path().parent_path().parent_path();
		CHECK(folder.parent_path() == extensions);
		CHECK(*cli == folder / L"dist" / L"cli" / L"main.js");
		return folder.filename().wstring();
	}
}

TEST_CASE("test launch: the extension is the one extensions.json names") {
	const ScratchFolder scratch;
	const fs::path extensions = scratch.folder(L"extensions 地图");
	scratch.folder(L"extensions 地图/warmash.warmash-vscode-0.9.0");
	const auto write = [&](const std::string& content) { scratch.file(extensions / "extensions.json", content); };

	write("[" + extension_entry("other.extension", "other-1.0.0") + ","
		+ extension_entry("warmash.warmash-vscode", "warmash.warmash-vscode-0.2.0") + ","
		+ extension_entry("third.extension", "third-1.0.0") + "]");
	// The folder named need not exist: the missing command line is reported later. A newer folder on disk does not count.
	CHECK(found_extension(extensions) == L"warmash.warmash-vscode-0.2.0");
	write("\xEF\xBB\xBF[" + extension_entry("WarMash.WarMash-VSCode", "warmash.warmash-vscode-0.3.0-win32-x64") + "]");
	CHECK(found_extension(extensions) == L"warmash.warmash-vscode-0.3.0-win32-x64");
}

TEST_CASE("test launch: a readable extensions.json without a usable entry means not installed") {
	const ScratchFolder scratch;
	const fs::path extensions = scratch.folder("extensions");
	scratch.folder("extensions/warmash.warmash-vscode-0.2.0");
	const auto found = [&](const std::string& content) {
		scratch.file("extensions/extensions.json", content);
		return found_extension(extensions);
	};
	CHECK(found("[]").empty());
	CHECK(found("[" + extension_entry("other.extension", "warmash.warmash-vscode-0.2.0") + "]").empty());
	CHECK(found("[1, \"x\", null, [], {}, {\"identifier\": 5}, {\"identifier\": {\"id\": 5}, \"relativeLocation\": \"a\"}]").empty());
	CHECK(found("[{\"identifier\": {\"id\": \"warmash.warmash-vscode\"}}]").empty());
	CHECK(found("[{\"identifier\": {\"id\": \"warmash.warmash-vscode\"}, \"relativeLocation\": 5}]").empty());
	// Nested too far down to be an entry.
	CHECK(found("[[" + extension_entry("warmash.warmash-vscode", "a") + "]]").empty());
	CHECK(found("[{\"x\": {\"identifier\": {\"id\": \"warmash.warmash-vscode\"}, \"relativeLocation\": \"a\"}}]").empty());
	CHECK(found("[{\"identifier\": {\"x\": {\"id\": \"warmash.warmash-vscode\"}}, \"relativeLocation\": \"a\"}]").empty());
	// Names that lead elsewhere, as written in JSON.
	for (const char* location : { "", ".", "..", "...", "..\\\\..\\\\evil", "../evil", "a/b", "a\\\\b", "C:\\\\evil", "C:", "\\\\evil",
			 "\\\\\\\\server\\\\share", "name.", "name ", "name:stream", "a\\u0000b", "\\u5730" }) {
		CHECK_MESSAGE(found("[" + extension_entry("warmash.warmash-vscode", location) + "]").empty(), location);
	}
	CHECK(!test_launch::find_extension_cli({}));
	CHECK(!test_launch::find_extension_cli(L"relative"));
}

TEST_CASE("test launch: without a readable extensions.json the newest folder that is not obsolete counts") {
	const ScratchFolder scratch;
	const fs::path extensions = scratch.folder("extensions");
	for (const char* name : { "warmash.warmash-vscode-0.1.0", "warmash.warmash-vscode-0.2.0", "warmash.warmash-vscode-0.10.0",
			 "warmash.warmash-vscode-0.9.5", "warmash.warmash-vscode-next", "warmash.warmash-vscode-1.x", "warmash.warmash-vscode-",
			 "warmash.warmash-vscode", "warmash.warmash-vscode-pack-9.0.0", "other.warmash.warmash-vscode-9.0.0",
			 "warmash.warmash-vscode-99999999999999999999.0.0" }) {
		scratch.folder(fs::path("extensions") / name);
	}
	// A file is not an installed extension.
	scratch.file("extensions/warmash.warmash-vscode-50.0.0");

	// No extensions.json.
	CHECK(found_extension(extensions) == L"warmash.warmash-vscode-0.10.0");
	scratch.file("extensions/.obsolete", "{\"warmash.warmash-vscode-0.10.0\": true, \"warmash.warmash-vscode-0.9.5\": false}");
	CHECK(found_extension(extensions) == L"warmash.warmash-vscode-0.9.5");

	// Garbage, cut short, not a list, a NUL byte, nested without end and too large all count as unreadable.
	const std::string entry = "[" + extension_entry("warmash.warmash-vscode", "warmash.warmash-vscode-0.1.0") + "]";
	std::string huge = entry;
	huge.resize(test_launch::max_extension_list_bytes + 1, ' ');
	for (const std::string& content : { std::string("garbage"), std::string(), entry.substr(0, entry.size() - 1), std::string("{}"),
			 entry + std::string(1, '\0'), std::string(100'000, '['), std::string("[\"\xFF\"]"), huge }) {
		scratch.file("extensions/extensions.json", content);
		CHECK(found_extension(extensions) == L"warmash.warmash-vscode-0.9.5");
	}
	huge.resize(test_launch::max_extension_list_bytes);
	scratch.file("extensions/extensions.json", huge);
	CHECK(found_extension(extensions) == L"warmash.warmash-vscode-0.1.0");
	fs::remove(extensions / "extensions.json");
	fs::create_directory(extensions / "extensions.json");

	// A damaged .obsolete marks nothing.
	for (const std::string& content : { std::string("{\"warmash.warmash-vscode-0.10.0\": true"), std::string(100'000, '{'),
			 std::string("[\"warmash.warmash-vscode-0.10.0\"]"), std::string("\xFF\xFE") }) {
		scratch.file("extensions/.obsolete", content);
		CHECK(found_extension(extensions) == L"warmash.warmash-vscode-0.10.0");
	}
}

TEST_CASE("test launch: no extension folder means not installed") {
	const ScratchFolder scratch;
	CHECK(!test_launch::find_extension_cli(scratch.root / "missing"));
	CHECK(!test_launch::find_extension_cli(scratch.file("a file")));
	CHECK(!test_launch::find_extension_cli(scratch.folder("empty")));
	CHECK(!test_launch::find_extension_cli(scratch.root / std::wstring(40'000, L'a')));
	scratch.folder("old/warmash.warmash-vscode-0.1.0");
	scratch.file("old/.obsolete", "{\"WarMash.warmash-vscode-0.1.0\": true}");
	CHECK(!test_launch::find_extension_cli(scratch.root / "old"));
}

TEST_CASE("test launch: the last error line names the file, line and column") {
	const auto parsed = [](const std::string_view output) {
		const auto error = test_launch::last_cli_error(output);
		REQUIRE(error.has_value());
		return std::pair(error->location, error->message);
	};
	using Pair = std::pair<std::string, std::string>;
	CHECK(parsed("error: src/main.lua:3:5: syntax error: unexpected symbol near '='\nRun failed.")
		== Pair("src/main.lua:3:5", "syntax error: unexpected symbol near '='"));
	CHECK(parsed("error: D:\\My Maps\\src\\main.lua:12:1: boom\r\nBuild failed.\r\n") == Pair("D:\\My Maps\\src\\main.lua:12:1", "boom"));
	CHECK(parsed("error: C:/a/warcraft.json:4: invalid JSON: x") == Pair("C:/a/warcraft.json:4", "invalid JSON: x"));
	CHECK(parsed("error: WarMash ended with exit code 1 after 612.4 s\nRun failed.")
		== Pair("", "WarMash ended with exit code 1 after 612.4 s"));
	// No line number: the whole text.
	CHECK(parsed("error: warcraft.json: \"mapdir\" is missing") == Pair("", "warcraft.json: \"mapdir\" is missing"));
	CHECK(parsed("error: cannot reach host:80: refused") == Pair("", "cannot reach host:80: refused"));
	CHECK(parsed("error: see a.lua: it says b.lua:3: x") == Pair("", "see a.lua: it says b.lua:3: x"));
	CHECK(parsed("error: D:\\a folder\\main.lua not found") == Pair("", "D:\\a folder\\main.lua not found"));
	CHECK(parsed("error: main.lua:: x") == Pair("", "main.lua:: x"));
	CHECK(parsed("error: main.lua:3:5 x") == Pair("", "main.lua:3:5 x"));
	CHECK(parsed("error: main.lua:3:") == Pair("", "main.lua:3:"));
	// Several lines: the last one, and only its own line.
	CHECK(parsed("error: a.lua:1:1: first\nwarning: x\nerror: b.lua:2: second\nmore of the second\nerrors: no\n  error: indented\nRun failed.")
		== Pair("b.lua:2", "second"));
	CHECK(parsed("error: real\nerror: \nerror:    \r\n") == Pair("", "real"));
	// Bytes that are not UTF-8 pass through.
	CHECK(parsed("\x9C\xB0 cut\nerror: s\xFF.lua:3: \xE5\x9C") == Pair("s\xFF.lua:3", "\xE5\x9C"));
}

TEST_CASE("test launch: output without an error line gives none, whatever it holds") {
	for (const std::string_view output : { std::string_view(), std::string_view("\n\n"), std::string_view("Run failed."),
			 std::string_view("rror: cut short\nRun failed."), std::string_view("Error: x"), std::string_view("error:x"),
			 std::string_view("error:"), std::string_view("error: "), std::string_view("\0\0error: x", 10) }) {
		CHECK(!test_launch::last_cli_error(output).has_value());
	}
	// Every cut of a line, and long hostile lines.
	const std::string full = "error: C:\\a\\main.lua:3:5: boom";
	for (std::size_t length = 0; length <= full.size(); ++length) {
		test_launch::last_cli_error(std::string_view(full).substr(0, length));
		test_launch::last_cli_error(std::string_view(full).substr(length));
	}
	CHECK(test_launch::last_cli_error("error: " + std::string(1'000'000, ':'))->location.empty());
	CHECK(test_launch::last_cli_error("error: a.lua:" + std::string(1'000'000, '9'))->location.empty());
	CHECK(!test_launch::last_cli_error(std::string(1'000'000, '\n')).has_value());
}

TEST_CASE("test launch: the box of a failed project run names the error or the exit code") {
	CHECK(test_launch::project_failure_text("error: src/main.lua:3:5: boom\nRun failed.", 1) == "src/main.lua:3:5\nboom");
	CHECK(test_launch::project_failure_text("error: WarMash ended with exit code 1 after 612.4 s", 1)
		== "WarMash ended with exit code 1 after 612.4 s");
	CHECK(test_launch::project_failure_text("Run failed.", 1) == "Node.js ended with exit code 1 and gave no error line.");
	CHECK(test_launch::project_failure_text("", -1073741819) == "Node.js ended with exit code -1073741819 and gave no error line.");

	// The tail that is kept of a long output.
	test_launch::OutputTail tail;
	tail.append("error: lost\n");
	tail.append(std::string(test_launch::max_output_tail_bytes, 'x'));
	tail.append("\nerror: kept\r\nRun failed.\r\n");
	CHECK(test_launch::project_failure_text(tail.text(), 3) == "kept");
}
