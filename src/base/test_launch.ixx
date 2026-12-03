module;

#include <nlohmann/json.hpp>

export module TestLaunch;

import std;

namespace fs = std::filesystem;

/// Test Map with another program (Settings, Testing, "Another program"), without Qt or GL so tests can drive it. Nothing here starts a
/// process, and a missing, unreadable or damaged file gives a result, never an exception.

namespace test_launch_detail {
	// Bounds the scan of a folder the user picked.
	constexpr std::size_t max_folder_entries = 10'000;

	std::wstring lower(std::wstring text) {
		for (wchar_t& c : text) {
			c = static_cast<wchar_t>(std::towlower(c));
		}
		return text;
	}

	bool is_file(const fs::path& path) {
		std::error_code ec;
		return fs::is_regular_file(path, ec);
	}

	/// Calls `visit` for the entries of a folder. A folder that cannot be listed (further) just ends the walk.
	void for_each_entry(const fs::path& folder, const auto& visit) {
		std::error_code ec;
		fs::directory_iterator entry(folder, ec);
		for (std::size_t count = 0; !ec && entry != fs::directory_iterator() && count < max_folder_entries; entry.increment(ec), ++count) {
			visit(*entry);
		}
	}

	fs::path warmash_lib(const fs::path& warmash_folder) {
		return warmash_folder / L"desktop" / L"build" / L"install" / L"warsmash" / L"lib";
	}

	bool has_jar(const fs::path& folder) {
		bool found = false;
		for_each_entry(folder, [&](const fs::directory_entry& entry) {
			std::error_code ec;
			found = found || (lower(entry.path().extension().wstring()) == L".jar" && entry.is_regular_file(ec));
		});
		return found;
	}

	/// The whole content of a regular file of at most `limit` bytes.
	std::optional<std::string> read_capped_file(const fs::path& path, const std::size_t limit) {
		if (!is_file(path)) {
			return std::nullopt;
		}
		std::ifstream file(path, std::ios::binary);
		if (!file) {
			return std::nullopt;
		}
		std::string content;
		char buffer[64 * 1024];
		while (file && content.size() <= limit) {
			file.read(buffer, sizeof(buffer));
			content.append(buffer, static_cast<std::size_t>(file.gcount()));
		}
		if (file.bad() || content.size() > limit) {
			return std::nullopt;
		}
		return content;
	}

	/// Deeper than any list VS Code writes.
	constexpr int max_json_depth = 64;

	/// A JSON reader that builds no tree and stops at max_json_depth, so memory and time stay bounded for any input.
	struct BoundedJson : nlohmann::json_sax<nlohmann::json> {
		/// Objects and lists open right now.
		int depth = 0;

		/// A value starts: `text` for a string, `is_true` for a true.
		virtual void value(std::optional<std::string> text, bool is_true) = 0;
		virtual void opened(bool /*object*/) {}
		virtual void closing() {}
		virtual void name(const std::string& text) = 0;

		bool plain(std::optional<std::string> text = std::nullopt, const bool is_true = false) {
			value(std::move(text), is_true);
			return true;
		}
		bool open(const bool object) {
			value(std::nullopt, false);
			if (++depth > max_json_depth) {
				return false;
			}
			opened(object);
			return true;
		}
		bool close() {
			closing();
			--depth;
			return true;
		}

		bool null() override {
			return plain();
		}
		bool boolean(const bool is_true) override {
			return plain(std::nullopt, is_true);
		}
		bool number_integer(number_integer_t) override {
			return plain();
		}
		bool number_unsigned(number_unsigned_t) override {
			return plain();
		}
		bool number_float(number_float_t, const string_t&) override {
			return plain();
		}
		bool string(string_t& text) override {
			return plain(std::move(text));
		}
		bool binary(binary_t&) override {
			return plain();
		}
		bool start_object(std::size_t) override {
			return open(true);
		}
		bool key(string_t& text) override {
			name(text);
			return true;
		}
		bool end_object() override {
			return close();
		}
		bool start_array(std::size_t) override {
			return open(false);
		}
		bool end_array() override {
			return close();
		}
		bool parse_error(std::size_t, const std::string&, const nlohmann::detail::exception&) override {
			return false;
		}
	};

	/// False for text that is not JSON or is nested too deeply.
	bool read_json(const std::string_view content, BoundedJson& reader) {
		// The library takes a NUL byte for the end of the text.
		if (content.contains('\0')) {
			return false;
		}
		try {
			return nlohmann::json::sax_parse(content.begin(), content.end(), &reader);
		} catch (const std::exception&) {
			return false;
		}
	}

	std::string ascii_lower(std::string text) {
		for (char& c : text) {
			if (c >= 'A' && c <= 'Z') {
				c = static_cast<char>(c - 'A' + 'a');
			}
		}
		return text;
	}

	bool is_ascii_letter_or_digit(const char c) {
		return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
	}

	/// A name as VS Code gives an extension folder. It cannot lead out of the folder it is in: no separator, no drive, not "." or "..",
	/// and no dot at the end (Windows ignores it).
	bool is_plain_folder_name(const std::string_view name) {
		return !name.empty() && name.size() <= 255 && !name.ends_with('.') && std::ranges::all_of(name, [](const char c) {
			return is_ascii_letter_or_digit(c) || c == '.' || c == '-' || c == '_' || c == '+';
		});
	}

	/// Finds the folder of one extension in the text of VS Code's extensions.json: a list of objects with "identifier": {"id"} and
	/// "relativeLocation".
	struct ExtensionList final : BoundedJson {
		explicit ExtensionList(const std::string_view wanted) : wanted(wanted) {}

		const std::string_view wanted;
		bool root_is_list = false;
		std::optional<std::string> folder;

		std::string entry_key;
		std::string identifier_key;
		bool in_identifier = false;
		std::optional<std::string> id;
		std::optional<std::string> location;

		void value(std::optional<std::string> text, bool) override {
			if (depth == 2 && entry_key == "identifier") {
				id.reset();
			} else if (depth == 2 && entry_key == "relativeLocation") {
				location = std::move(text);
			} else if (depth == 3 && in_identifier && identifier_key == "id") {
				id = std::move(text);
			}
		}
		void opened(const bool object) override {
			if (depth == 1) {
				root_is_list = !object;
			} else if (depth == 2) {
				entry_key.clear();
				id.reset();
				location.reset();
			} else if (depth == 3) {
				in_identifier = object && entry_key == "identifier";
				identifier_key.clear();
			}
		}
		void closing() override {
			if (depth == 3) {
				in_identifier = false;
			} else if (depth == 2 && root_is_list && !folder && id && ascii_lower(*id) == wanted && location
				&& is_plain_folder_name(*location)) {
				folder = location;
			}
		}
		void name(const std::string& text) override {
			if (depth == 2) {
				entry_key = text;
			} else if (depth == 3) {
				identifier_key = text;
			}
		}
	};

	/// The folder names VS Code's .obsolete file marks: {"<folder>": true}.
	struct ObsoleteList final : BoundedJson {
		std::set<std::string> folders;
		std::string key_name;

		void value(std::optional<std::string>, const bool is_true) override {
			if (depth == 1 && is_true) {
				folders.insert(ascii_lower(key_name));
			}
		}
		void name(const std::string& text) override {
			if (depth == 1) {
				key_name = text;
			}
		}
	};

	/// The numbers of "0.2.0" or "0.2.0-win32-x64". Empty for anything else.
	std::vector<unsigned> folder_version(std::string_view text) {
		std::vector<unsigned> numbers;
		const char* at = text.data();
		const char* const end = text.data() + text.size();
		while (true) {
			unsigned number = 0;
			const auto [next, error] = std::from_chars(at, end, number);
			if (error != std::errc()) {
				return {};
			}
			numbers.push_back(number);
			if (next == end || *next == '-') {
				return numbers;
			}
			if (*next != '.') {
				return {};
			}
			at = next + 1;
		}
	}

	/// Only for text that holds ASCII characters alone.
	std::string narrow_ascii(const std::wstring_view text) {
		std::string result;
		result.reserve(text.size());
		for (const wchar_t c : text) {
			result.push_back(static_cast<char>(c));
		}
		return result;
	}

	bool is_drive_absolute(const std::wstring_view path) {
		return path.size() >= 3 && ((path[0] >= L'A' && path[0] <= L'Z') || (path[0] >= L'a' && path[0] <= L'z')) && path[1] == L':'
			&& (path[2] == L'\\' || path[2] == L'/') && !path.contains(L'\0');
	}
}

export namespace test_launch {
	inline constexpr std::wstring_view map_placeholder = L"{map}";

	/// The three fields of "Another program".
	struct Program {
		fs::path program;
		/// One argument per line.
		std::wstring arguments;
		/// Empty: the folder of the program.
		fs::path folder;
	};

	/// One argument per line, without quoting or splitting: spaces and quotes inside a line stay. White space around a line is removed and
	/// empty lines are skipped.
	std::vector<std::wstring> argument_lines(const std::wstring_view text) {
		std::vector<std::wstring> arguments;
		for (const auto part : std::views::split(text, L'\n')) {
			std::wstring_view line(part.begin(), part.end());
			while (!line.empty() && std::iswspace(line.front())) {
				line.remove_prefix(1);
			}
			while (!line.empty() && std::iswspace(line.back())) {
				line.remove_suffix(1);
			}
			if (!line.empty()) {
				arguments.emplace_back(line);
			}
		}
		return arguments;
	}

	/// A path as typed or pasted: white space and quotes around it are removed. Windows paths cannot hold quotes, "Copy as path" adds them.
	fs::path path_from_text(std::wstring_view text) {
		const auto around = [](const wchar_t c) { return c == L'"' || std::iswspace(c); };
		while (!text.empty() && around(text.front())) {
			text.remove_prefix(1);
		}
		while (!text.empty() && around(text.back())) {
			text.remove_suffix(1);
		}
		return fs::path(text);
	}

	/// What "{map}" stands for: the full path of the saved map file or folder, without a separator at the end.
	fs::path map_argument(const fs::path& map) {
		std::error_code ec;
		fs::path path = fs::absolute(map, ec);
		if (ec) {
			path = map;
		}
		path = path.lexically_normal().make_preferred();
		if (!path.has_filename() && path.has_relative_path()) {
			path = path.parent_path();
		}
		return path;
	}

	/// False means the program is not told which map to open (a warning, the program is still started).
	bool has_map_placeholder(const std::wstring_view arguments) {
		return arguments.contains(map_placeholder);
	}

	/// Replaces every "{map}", also inside a longer argument. The inserted path is not searched again.
	std::vector<std::wstring> substitute_map(std::vector<std::wstring> arguments, const std::wstring_view map) {
		for (std::wstring& argument : arguments) {
			for (std::size_t at = argument.find(map_placeholder); at != std::wstring::npos; at = argument.find(map_placeholder, at + map.size())) {
				argument.replace(at, map_placeholder.size(), map);
			}
		}
		return arguments;
	}

	/// A program must be given with its full path: a relative one would be looked up from HiveWE's own folder.
	bool program_exists(const fs::path& program) {
		return program.is_absolute() && test_launch_detail::is_file(program);
	}

	/// An empty working folder is fine (the folder of the program is used), any other must be a folder given with its full path.
	bool working_folder_usable(const fs::path& folder) {
		std::error_code ec;
		return folder.empty() || (folder.is_absolute() && fs::is_directory(folder, ec));
	}

	fs::path working_directory(const fs::path& program, const fs::path& folder) {
		return folder.empty() ? program.parent_path() : folder;
	}

	enum class Problem { no_program, program_not_found, folder_not_found };

	/// The checks made after the map was saved: the first thing that keeps the program from being started.
	std::optional<Problem> find_problem(const Program& settings) {
		if (settings.program.empty()) {
			return Problem::no_program;
		}
		if (!program_exists(settings.program)) {
			return Problem::program_not_found;
		}
		if (!working_folder_usable(settings.folder)) {
			return Problem::folder_not_found;
		}
		return std::nullopt;
	}

	/// What to start. The arguments are passed to the process one by one, so none of them is quoted.
	struct Command {
		fs::path program;
		std::vector<std::wstring> arguments;
		fs::path directory;
	};

	/// `map` is the full path of the saved map (file or folder), in the form the program gets it.
	std::expected<Command, Problem> prepare(const Program& settings, const fs::path& map) {
		if (const auto problem = find_problem(settings)) {
			return std::unexpected(*problem);
		}
		return Command {
			.program = settings.program,
			.arguments = substitute_map(argument_lines(settings.arguments), map.wstring()),
			.directory = working_directory(settings.program, settings.folder),
		};
	}

	/// Only such a program may be started: Windows runs a .bat or .cmd file through cmd.exe, which reads paths and arguments as commands,
	/// and no quoting makes that safe. The path has to end in ".exe" (ASCII letters in any case), so a dot, a space or a stream name behind
	/// it is refused too.
	bool is_exe_program(const fs::path& program) {
		constexpr std::wstring_view extension = L".exe";
		const std::wstring_view path = program.native();
		return path.size() >= extension.size()
			&& std::ranges::equal(path.substr(path.size() - extension.size()), extension, [](const wchar_t c, const wchar_t expected) {
				   return (c >= L'A' && c <= L'Z' ? c - L'A' + L'a' : c) == expected;
			   });
	}

	// --- WarMash ----------------------------------------------------------------------------------------------------------------------------

	/// The javaw.exe next to the chosen Java (no console window), or the chosen program when there is none.
	fs::path java_window_program(const fs::path& java) {
		const fs::path javaw = java.parent_path() / L"javaw.exe";
		return test_launch_detail::is_file(javaw) ? javaw : java;
	}

	/// What "Set Up WarMash..." fills in.
	Program warmash_preset(fs::path java_program, fs::path warmash_folder) {
		java_program.make_preferred();
		warmash_folder.make_preferred();
		// Java itself expands the "*" of the class path.
		const std::wstring class_path = (test_launch_detail::warmash_lib(warmash_folder) / L"*").wstring();
		return Program {
			.program = java_program,
			.arguments = L"-Xmx6g\n-cp\n" + class_path + L"\ncom.etheller.warsmash.desktop.DesktopLauncher\n-window\n-loadfile\n"
				+ std::wstring(map_placeholder),
			.folder = warmash_folder / L"core" / L"assets",
		};
	}

	/// The newest jar of the build `gradlew desktop:installDist` left in a WarMash folder: its modification time is the build date shown.
	/// Empty when there is no installed build (no desktop-*.jar).
	std::optional<fs::path> warmash_installed_jar(const fs::path& warmash_folder) {
		if (!warmash_folder.is_absolute()) {
			return std::nullopt;
		}
		bool has_desktop = false;
		std::optional<fs::path> newest;
		fs::file_time_type newest_time {};
		test_launch_detail::for_each_entry(test_launch_detail::warmash_lib(warmash_folder), [&](const fs::directory_entry& entry) {
			const fs::path& path = entry.path();
			std::error_code ec;
			if (test_launch_detail::lower(path.extension().wstring()) != L".jar" || !entry.is_regular_file(ec)) {
				return;
			}
			const fs::file_time_type time = entry.last_write_time(ec);
			if (ec) {
				return;
			}
			has_desktop = has_desktop || test_launch_detail::lower(path.filename().wstring()).starts_with(L"desktop-");
			if (!newest || time > newest_time) {
				newest = path;
				newest_time = time;
			}
		});
		return has_desktop ? newest : std::nullopt;
	}

	// --- Java -------------------------------------------------------------------------------------------------------------------------------

	inline constexpr int warmash_java_major = 21;
	/// A release file has a few KiB; anything far larger is not one.
	inline constexpr std::size_t max_release_file_bytes = 64 * 1024;

	struct JavaVersion {
		/// As written in the release file, for example "21.0.12.1" or "1.8.0_411".
		std::string text;
		/// The numbers of the text up to a "+" or "-" suffix. Never empty.
		std::vector<int> numbers;

		/// 8 for "1.8.0_411" (the numbering up to Java 8), otherwise the first number.
		int major() const {
			return numbers.size() > 1 && numbers[0] == 1 ? numbers[1] : numbers[0];
		}
	};

	/// The JAVA_VERSION="..." line of the text of a Java `release` file.
	std::expected<JavaVersion, std::string> parse_java_release(std::string_view content) {
		constexpr std::string_view key = "JAVA_VERSION=";
		constexpr std::size_t max_version_length = 64;
		if (content.starts_with("\xEF\xBB\xBF")) {
			content.remove_prefix(3);
		}
		for (const auto part : std::views::split(content, '\n')) {
			std::string_view line(part.begin(), part.end());
			if (line.ends_with('\r')) {
				line.remove_suffix(1);
			}
			if (!line.starts_with(key)) {
				continue;
			}
			std::string_view value = line.substr(key.size());
			if (value.size() < 2 || !value.starts_with('"') || !value.ends_with('"')) {
				return std::unexpected("The JAVA_VERSION line is damaged or cut short");
			}
			value = value.substr(1, value.size() - 2);
			const bool valid_characters = std::ranges::all_of(value, [](const char c) {
				return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '.' || c == '_' || c == '+' || c == '-';
			});
			if (value.empty() || value.size() > max_version_length || !valid_characters) {
				return std::unexpected("JAVA_VERSION is not a version number");
			}

			JavaVersion version { .text = std::string(value), .numbers = {} };
			const char* at = value.data();
			const char* const end = value.data() + value.size();
			while (true) {
				// Unsigned, so a "-" is never read as a sign.
				unsigned number = 0;
				const auto [next, error] = std::from_chars(at, end, number);
				if (error != std::errc() || number > static_cast<unsigned>(std::numeric_limits<int>::max())) {
					return std::unexpected("JAVA_VERSION is not a version number");
				}
				version.numbers.push_back(static_cast<int>(number));
				if (next == end || *next == '+' || *next == '-') {
					return version;
				}
				if (*next != '.' && *next != '_') {
					return std::unexpected("JAVA_VERSION is not a version number");
				}
				at = next + 1;
			}
		}
		return std::unexpected("The release file has no JAVA_VERSION line");
	}

	/// The version of the Java installed in `java_home`, read from its `release` file. Java is not run.
	std::expected<JavaVersion, std::string> read_java_version(const fs::path& java_home) {
		const fs::path release = java_home / L"release";
		if (!java_home.is_absolute() || !test_launch_detail::is_file(release)) {
			return std::unexpected("There is no release file");
		}
		std::ifstream file(release, std::ios::binary);
		if (!file) {
			return std::unexpected("The release file cannot be opened");
		}
		// One byte more than allowed tells a file that is too large, whatever its size was a moment ago.
		std::string content(max_release_file_bytes + 1, '\0');
		file.read(content.data(), static_cast<std::streamsize>(content.size()));
		if (file.bad()) {
			return std::unexpected("The release file cannot be read");
		}
		content.resize(static_cast<std::size_t>(file.gcount()));
		if (content.size() > max_release_file_bytes) {
			return std::unexpected("The release file is too large");
		}
		return parse_java_release(content);
	}

	/// <home> for <home>\bin\java.exe or javaw.exe. Empty for a program that is not in a "bin" folder.
	fs::path java_home_of(const fs::path& java_program) {
		const fs::path bin = java_program.parent_path();
		return test_launch_detail::lower(bin.filename().wstring()) == L"bin" ? bin.parent_path() : fs::path();
	}

	struct JavaInstall {
		fs::path home;
		/// Empty when the release file is missing or cannot be understood.
		std::optional<JavaVersion> version;
	};

	/// Where installs are looked for: JAVA_HOME and the usual vendor folders under Program Files. Either argument may be empty.
	std::vector<fs::path> java_search_folders(const fs::path& java_home_variable, const fs::path& program_files) {
		std::vector<fs::path> folders;
		if (!java_home_variable.empty()) {
			folders.push_back(java_home_variable);
		}
		if (!program_files.empty()) {
			for (const wchar_t* vendor : { L"Eclipse Adoptium", L"Java", L"Microsoft", L"Zulu", L"Amazon Corretto", L"BellSoft" }) {
				folders.push_back(program_files / vendor);
			}
		}
		return folders;
	}

	/// The Java installs (folders with bin\javaw.exe) that are one of the given folders or directly inside one. Newest version first,
	/// unknown versions last, each install once.
	std::vector<JavaInstall> find_java_installs(const std::span<const fs::path> folders) {
		std::vector<JavaInstall> installs;
		const auto consider = [&](const fs::path& home) {
			if (!test_launch_detail::is_file(home / L"bin" / L"javaw.exe")) {
				return;
			}
			const bool listed = std::ranges::any_of(installs, [&](const JavaInstall& install) {
				std::error_code ec;
				return fs::equivalent(install.home, home, ec);
			});
			if (!listed) {
				const auto version = read_java_version(home);
				installs.push_back({ .home = home, .version = version ? std::optional(*version) : std::nullopt });
			}
		};
		for (fs::path folder : folders) {
			if (!folder.is_absolute()) {
				continue;
			}
			folder.make_preferred();
			consider(folder);
			test_launch_detail::for_each_entry(folder, [&](const fs::directory_entry& entry) {
				std::error_code ec;
				if (entry.is_directory(ec)) {
					consider(entry.path());
				}
			});
		}
		std::ranges::sort(installs, [](const JavaInstall& a, const JavaInstall& b) {
			if (a.version.has_value() != b.version.has_value()) {
				return a.version.has_value();
			}
			if (a.version && a.version->numbers != b.version->numbers) {
				return a.version->numbers > b.version->numbers;
			}
			return a.home.native() < b.home.native();
		});
		return installs;
	}

	// --- A VS Code project: node runs the WarMash extension's command line ------------------------------------------------------------------

	struct WarmashSetup {
		fs::path warmash_folder;
		fs::path java_home;
	};

	/// The WarMash folder and Java home of "Another program", when its fields run an installed WarMash: java.exe or javaw.exe in the bin
	/// folder of a Java 21 or newer, and after "-cp" the "desktop\build\install\warsmash\lib\*" of a folder with jar files there.
	std::optional<WarmashSetup> recognise_warmash(const Program& settings) {
		fs::path program = settings.program;
		program.make_preferred();
		const std::wstring name = test_launch_detail::lower(program.filename().wstring());
		const fs::path java_home = java_home_of(program);
		if ((name != L"java.exe" && name != L"javaw.exe") || java_home.empty() || !program_exists(program)) {
			return std::nullopt;
		}
		const auto version = read_java_version(java_home);
		if (!version || version->major() < warmash_java_major) {
			return std::nullopt;
		}

		const std::vector<std::wstring> arguments = argument_lines(settings.arguments);
		const auto option = std::ranges::find(arguments, L"-cp");
		if (option == arguments.end() || std::next(option) == arguments.end()) {
			return std::nullopt;
		}
		std::wstring class_path = *std::next(option);
		std::ranges::replace(class_path, L'/', L'\\');
		constexpr std::wstring_view tail = L"\\desktop\\build\\install\\warsmash\\lib\\*";
		if (!test_launch_detail::lower(class_path).ends_with(tail)) {
			return std::nullopt;
		}
		// The backslash stays, so a drive's root is still a full path.
		const fs::path folder = class_path.substr(0, class_path.size() - tail.size() + 1);
		if (!folder.is_absolute()) {
			return std::nullopt;
		}
		WarmashSetup setup { .warmash_folder = map_argument(folder), .java_home = map_argument(java_home) };
		if (!test_launch_detail::has_jar(test_launch_detail::warmash_lib(setup.warmash_folder))) {
			return std::nullopt;
		}
		return setup;
	}

	// --- node.exe ---------------------------------------------------------------------------------------------------------------------------

	inline constexpr int required_node_major = 22;

	/// The first node.exe in the folders of the PATH variable that are given with a drive letter (relative, empty and network entries are
	/// skipped), then the one in Program Files\nodejs. `exists` answers whether a file is there.
	std::optional<fs::path> find_node(
		const std::wstring_view path_variable, const fs::path& program_files, const std::function<bool(const fs::path&)>& exists
	) {
		const auto node_in = [&](const std::wstring_view folder) -> std::optional<fs::path> {
			if (!test_launch_detail::is_drive_absolute(folder)) {
				return std::nullopt;
			}
			fs::path node = fs::path(folder) / L"node.exe";
			node.make_preferred();
			if (is_exe_program(node) && exists(node)) {
				return node;
			}
			return std::nullopt;
		};

		// A ";" between quotes belongs to the folder name.
		std::wstring entry;
		bool quoted = false;
		for (const wchar_t c : path_variable) {
			if (c == L'"') {
				quoted = !quoted;
			} else if (c != L';' || quoted) {
				entry.push_back(c);
			} else {
				if (const auto node = node_in(entry)) {
					return node;
				}
				entry.clear();
			}
		}
		if (const auto node = node_in(entry)) {
			return node;
		}
		return program_files.empty() ? std::nullopt : node_in((program_files / L"nodejs").native());
	}

	/// Whether the version resource of a node.exe says it cannot run the extension. A program that does not call itself Node.js is
	/// accepted.
	bool is_node_too_old(const std::wstring_view product_name, const int major) {
		return product_name == L"Node.js" && major < required_node_major;
	}

	// --- The extension's command line -------------------------------------------------------------------------------------------------------

	inline constexpr std::string_view extension_id = "warmash.warmash-vscode";
	inline constexpr std::size_t max_extension_list_bytes = 16 * 1024 * 1024;

	/// Where VS Code keeps its extensions: the VSCODE_EXTENSIONS variable when set, else .vscode\extensions of the user profile.
	fs::path vscode_extensions_folder(const fs::path& vscode_extensions_variable, const fs::path& user_profile) {
		if (!vscode_extensions_variable.empty()) {
			return vscode_extensions_variable;
		}
		return user_profile.empty() ? fs::path() : user_profile / L".vscode" / L"extensions";
	}

	/// The dist\cli\main.js of the installed WarMash extension (it may be missing from the folder): the folder extensions.json names, or,
	/// when that file cannot be read, the newest warmash.warmash-vscode-<version> folder .obsolete does not list. Empty: not installed.
	std::optional<fs::path> find_extension_cli(const fs::path& extensions_folder) {
		namespace detail = test_launch_detail;
		if (!extensions_folder.is_absolute()) {
			return std::nullopt;
		}
		const auto cli_in = [&](const fs::path& name) {
			fs::path cli = extensions_folder / name / L"dist" / L"cli" / L"main.js";
			cli.make_preferred();
			return cli;
		};

		if (const auto content = detail::read_capped_file(extensions_folder / L"extensions.json", max_extension_list_bytes)) {
			detail::ExtensionList list(extension_id);
			if (detail::read_json(*content, list) && list.root_is_list) {
				if (!list.folder) {
					return std::nullopt;
				}
				// Only ASCII characters are in such a name.
				return cli_in(std::wstring(list.folder->begin(), list.folder->end()));
			}
		}

		detail::ObsoleteList obsolete;
		if (const auto content = detail::read_capped_file(extensions_folder / L".obsolete", max_extension_list_bytes)) {
			if (!detail::read_json(*content, obsolete)) {
				obsolete.folders.clear();
			}
		}
		const std::string prefix = std::string(extension_id) + '-';
		std::vector<unsigned> newest_version;
		std::optional<std::string> newest;
		detail::for_each_entry(extensions_folder, [&](const fs::directory_entry& entry) {
			const std::wstring wide = entry.path().filename().wstring();
			if (!std::ranges::all_of(wide, [](const wchar_t c) { return c > 0 && c < 128; })) {
				return;
			}
			const std::string name = detail::narrow_ascii(wide);
			const std::string folded = detail::ascii_lower(name);
			std::error_code ec;
			if (!detail::is_plain_folder_name(name) || !folded.starts_with(prefix) || obsolete.folders.contains(folded)
				|| !entry.is_directory(ec)) {
				return;
			}
			const auto version = detail::folder_version(std::string_view(name).substr(prefix.size()));
			// Of two folders of one version the shorter name (no platform suffix) wins.
			if (!version.empty()
				&& (!newest || version > newest_version || (version == newest_version && name.size() < newest->size()))) {
				newest_version = version;
				newest = name;
			}
		});
		if (!newest) {
			return std::nullopt;
		}
		return cli_in(std::wstring(newest->begin(), newest->end()));
	}

	// --- The project run --------------------------------------------------------------------------------------------------------------------

	/// node <cli> run --project=<folder> --warmash=<folder> --java-home=<folder>, started in the project folder. Every path is made full,
	/// without a separator at the end.
	Command project_command(
		const fs::path& node, const fs::path& cli, const fs::path& project, const fs::path& warmash_folder, const fs::path& java_home
	) {
		const fs::path root = map_argument(project);
		return Command {
			.program = map_argument(node),
			.arguments = { map_argument(cli).wstring(), L"run", L"--project=" + root.wstring(),
				L"--warmash=" + map_argument(warmash_folder).wstring(), L"--java-home=" + map_argument(java_home).wstring() },
			.directory = root,
		};
	}

	/// Held around every start of a program that inherits handles (QProcess always does). The wmprotect runner makes its pipe ends
	/// inheritable only while it holds this, so a program started at the same time on another thread cannot get a copy of the password
	/// pipe (Asana 1220970633044765).
	std::mutex& process_start_mutex() {
		static std::mutex mutex;
		return mutex;
	}

	/// Windows takes fewer characters than this as the command line of a program.
	inline constexpr std::size_t command_line_limit = 32'767;

	/// The length of the command line QProcess builds from a command (Qt 6.10, qt_create_commandline in qprocess_win.cpp).
	std::size_t command_line_length(const Command& command) {
		const std::wstring_view program = command.program.native();
		const bool quote_program = program.contains(L' ') && !program.starts_with(L'"') && !program.ends_with(L'"');
		// The program and a space; every argument then comes with a space of its own.
		std::size_t length = program.size() + (quote_program ? 2 : 0) + 1;
		for (const std::wstring& argument : command.arguments) {
			length += 1 + argument.size();
			std::size_t backslashes = 0;
			for (const wchar_t c : argument) {
				// A quote gets a backslash, and the backslashes before it are doubled.
				if (c == L'"') {
					length += backslashes + 1;
				}
				backslashes = c == L'\\' ? backslashes + 1 : 0;
			}
			if (argument.empty() || argument.contains(L' ') || argument.contains(L'\t')) {
				length += 2;
			}
		}
		return length;
	}

	enum class RunProblem { node_not_found, cli_not_found, project_path_unreadable, warmash_path_unreadable, command_too_long };

	/// The first thing that keeps a project from being run. `java_receives` answers whether a path survives the way to Java: it is asked
	/// for the project and WarMash folders only.
	std::optional<RunProblem> find_run_problem(
		const fs::path& node, const fs::path& cli, const fs::path& project, const fs::path& warmash_folder, const fs::path& java_home,
		const std::function<bool(const std::wstring&)>& java_receives
	) {
		if (!is_exe_program(node) || !program_exists(node)) {
			return RunProblem::node_not_found;
		}
		if (!program_exists(cli)) {
			return RunProblem::cli_not_found;
		}
		if (!java_receives(map_argument(project).wstring())) {
			return RunProblem::project_path_unreadable;
		}
		if (!java_receives(map_argument(warmash_folder).wstring())) {
			return RunProblem::warmash_path_unreadable;
		}
		if (command_line_length(project_command(node, cli, project, warmash_folder, java_home)) >= command_line_limit) {
			return RunProblem::command_too_long;
		}
		return std::nullopt;
	}

	/// An "error:" line of the command line's output. Both parts are bytes of that output.
	struct CliError {
		/// "file:line" or "file:line:column", empty when the line names none.
		std::string location;
		std::string message;
	};

	/// The last line of the output that starts with "error: ". Only that line: further lines of an error are not part of it.
	std::optional<CliError> last_cli_error(const std::string_view output) {
		constexpr std::string_view prefix = "error: ";
		constexpr std::string_view blank = " \t\r";
		std::string_view found;
		for (const auto part : std::views::split(output, '\n')) {
			std::string_view line(part.begin(), part.end());
			if (!line.starts_with(prefix)) {
				continue;
			}
			line.remove_prefix(prefix.size());
			const std::size_t first = line.find_first_not_of(blank);
			if (first != std::string_view::npos) {
				found = line.substr(first, line.find_last_not_of(blank) - first + 1);
			}
		}
		if (found.empty()) {
			return std::nullopt;
		}
		CliError error { .location = {}, .message = std::string(found) };

		// The only colon a file path may hold is the one after a drive letter.
		const bool drive = found.size() > 2 && found[1] == ':' && (found[2] == '\\' || found[2] == '/');
		const std::size_t colon = found.find(':', drive ? 2 : 0);
		if (colon == std::string_view::npos) {
			return error;
		}
		const std::string_view file = found.substr(0, colon);
		// A file has an extension; "connect to host:80" does not name one.
		const std::size_t dot = file.find_last_of("./\\");
		if (dot == std::string_view::npos || dot == 0 || file[dot] != '.' || dot + 1 == file.size() || file.size() - dot > 17
			|| !std::ranges::all_of(file.substr(dot + 1), test_launch_detail::is_ascii_letter_or_digit)) {
			return error;
		}
		/// The position behind ":<digits>" at `at`, or `at` when there is none.
		const auto number = [&](const std::size_t at) {
			if (at >= found.size() || found[at] != ':') {
				return at;
			}
			std::size_t end = at + 1;
			while (end < found.size() && found[end] >= '0' && found[end] <= '9') {
				++end;
			}
			return end == at + 1 ? at : end;
		};
		const std::size_t line_end = number(colon);
		if (line_end == colon) {
			return error;
		}
		const std::size_t end = number(line_end);
		if (!found.substr(end).starts_with(": ")) {
			return error;
		}
		const std::size_t message = found.find_first_not_of(blank, end + 1);
		if (message != std::string_view::npos) {
			error.location = found.substr(0, end);
			error.message = found.substr(message);
		}
		return error;
	}

	/// What the box of a failed project run says below its first paragraph.
	std::string project_failure_text(const std::string_view output, const int exit_code) {
		const auto error = last_cli_error(output);
		if (!error) {
			return std::format("Node.js ended with exit code {} and gave no error line.", exit_code);
		}
		return error->location.empty() ? error->message : error->location + '\n' + error->message;
	}

	// --- After the start --------------------------------------------------------------------------------------------------------------------

	inline constexpr std::chrono::milliseconds early_exit_window { 10'000 };

	/// Whether a program that stopped is reported: within 10 seconds of its start with an exit code other than 0 or -1 (WarMash closes
	/// with -1).
	bool is_early_failure(const int exit_code, const std::chrono::milliseconds running) {
		return exit_code != 0 && exit_code != -1 && running <= early_exit_window;
	}

	/// The "stopped N seconds after it started" number: the nearest second, at least 1.
	int reported_seconds(const std::chrono::milliseconds running) {
		return static_cast<int>(std::max<std::chrono::seconds::rep>(1, std::chrono::round<std::chrono::seconds>(running).count()));
	}

	inline constexpr std::size_t max_output_tail_bytes = 8 * 1024;

	/// The last max_output_tail_bytes bytes a program printed. Its memory does not grow with the amount printed.
	class OutputTail {
	  public:
		void append(std::string_view chunk) {
			if (chunk.size() > max_output_tail_bytes) {
				chunk.remove_prefix(chunk.size() - max_output_tail_bytes);
				cut = true;
			}
			if (bytes.size() + chunk.size() > max_output_tail_bytes) {
				bytes.erase(0, bytes.size() + chunk.size() - max_output_tail_bytes);
				cut = true;
			}
			bytes.append(chunk);
		}

		/// The tail as text to show: it starts at a UTF-8 character, control characters of binary output become spaces, carriage returns and
		/// white space at the end are dropped.
		std::string text() const {
			std::string_view view = bytes;
			for (int i = 0; cut && i < 3 && !view.empty() && (static_cast<unsigned char>(view.front()) & 0xC0) == 0x80; ++i) {
				view.remove_prefix(1);
			}
			std::string result;
			result.reserve(view.size());
			for (const char c : view) {
				const auto byte = static_cast<unsigned char>(c);
				if (c != '\r') {
					result.push_back((byte < 0x20 && c != '\n' && c != '\t') || byte == 0x7F ? ' ' : c);
				}
			}
			result.erase(result.find_last_not_of(" \t\n") + 1);
			return result;
		}

	  private:
		std::string bytes;
		bool cut = false;
	};
}
