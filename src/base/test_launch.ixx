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
