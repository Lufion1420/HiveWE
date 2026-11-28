#define DOCTEST_CONFIG_USE_STD_HEADERS
#include <doctest/doctest.h>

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
