module;

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <nlohmann/json.hpp>

export module VscodeProject;

import std;
import TestLaunch;

namespace fs = std::filesystem;

/// The VS Code (warcraft.json) project a map folder belongs to, without Qt or GL so tests can drive it. A missing, locked or damaged
/// file gives a result, never an exception.

namespace vscode_project_detail {
	/// Reads only what Test Map needs from the project file and builds no tree, so memory and time stay bounded for any input.
	struct ProjectFileReader final : nlohmann::json_sax<nlohmann::json> {
		explicit ProjectFileReader(const int max_depth) : max_depth(max_depth) {}

		const int max_depth;
		int depth = 0;
		bool root_is_object = false;
		/// The next value is the one of "mapdir" of the root object.
		bool at_mapdir = false;
		/// The text of the last "mapdir" entry; empty optional when there is none or it is not a string.
		std::optional<std::string> mapdir;
		bool too_deep = false;
		/// How many characters were read when the text turned out not to be JSON.
		std::optional<std::size_t> error_position;

		bool value(std::optional<std::string> text = std::nullopt) {
			if (at_mapdir) {
				mapdir = std::move(text);
				at_mapdir = false;
			}
			return true;
		}

		bool open(const bool object) {
			if (depth == 0) {
				root_is_object = object;
			}
			value();
			too_deep = ++depth > max_depth;
			return !too_deep;
		}

		bool close() {
			--depth;
			return true;
		}

		bool null() override {
			return value();
		}
		bool boolean(bool) override {
			return value();
		}
		bool number_integer(number_integer_t) override {
			return value();
		}
		bool number_unsigned(number_unsigned_t) override {
			return value();
		}
		bool number_float(number_float_t, const string_t&) override {
			return value();
		}
		bool string(string_t& text) override {
			return value(std::move(text));
		}
		bool binary(binary_t&) override {
			return value();
		}
		bool start_object(std::size_t) override {
			return open(true);
		}
		bool key(string_t& name) override {
			at_mapdir = depth == 1 && root_is_object && name == "mapdir";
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
		bool parse_error(const std::size_t position, const std::string&, const nlohmann::detail::exception&) override {
			error_position = position;
			return false;
		}
	};

	/// The 1-based line of the character at `position` (1-based: the number of characters up to and including it).
	std::size_t line_of(const std::string_view text, const std::size_t position) {
		const std::string_view before = text.substr(0, std::min(position == 0 ? 0 : position - 1, text.size()));
		return 1 + static_cast<std::size_t>(std::ranges::count(before, '\n'));
	}

	bool is_letter(const wchar_t c) {
		return (c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z');
	}

	bool equal_ignoring_case(const std::wstring_view a, const std::wstring_view b) {
		return a.size() == b.size()
			&& CompareStringOrdinal(a.data(), static_cast<int>(a.size()), b.data(), static_cast<int>(b.size()), TRUE) == CSTR_EQUAL;
	}

	struct Split {
		/// "D:" or "\\server\share".
		std::wstring_view volume;
		std::wstring_view rest;
	};

	/// For a full path written with backslashes. Empty for any other.
	std::optional<Split> split_volume(const std::wstring_view path) {
		if (path.size() >= 3 && is_letter(path[0]) && path[1] == L':' && path[2] == L'\\') {
			return Split { path.substr(0, 2), path.substr(3) };
		}
		if (!path.starts_with(L"\\\\")) {
			return std::nullopt;
		}
		const std::size_t server_end = path.find(L'\\', 2);
		if (server_end == std::wstring_view::npos || server_end == 2) {
			return std::nullopt;
		}
		const std::size_t share = server_end + 1;
		const std::size_t share_end = std::min(path.find(L'\\', share), path.size());
		if (share_end <= share) {
			return std::nullopt;
		}
		return Split { path.substr(0, share_end), path.substr(share_end) };
	}

	/// Adds the names of a path: "." is left out, ".." removes the name before it and stops at the volume.
	void add_names(std::vector<std::wstring_view>& names, const std::wstring_view path) {
		for (const auto part : std::views::split(path, L'\\')) {
			const std::wstring_view name(part.begin(), part.end());
			if (name == L"..") {
				if (!names.empty()) {
					names.pop_back();
				}
			} else if (!name.empty() && name != L".") {
				names.push_back(name);
			}
		}
	}

	std::wstring with_backslashes(const std::wstring_view path) {
		std::wstring result(path);
		std::ranges::replace(result, L'/', L'\\');
		return result;
	}

	std::wstring system_error_text(const DWORD error) {
		wchar_t buffer[512];
		const DWORD length = FormatMessageW(
			FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS | FORMAT_MESSAGE_MAX_WIDTH_MASK, nullptr, error, 0, buffer,
			static_cast<DWORD>(std::size(buffer)), nullptr
		);
		std::wstring text(buffer, length);
		text.erase(text.find_last_not_of(L" \r\n\t") + 1);
		return text.empty() ? std::format(L"Windows error {}", error) : text;
	}

	struct Handle {
		HANDLE handle;

		~Handle() {
			if (handle != INVALID_HANDLE_VALUE) {
				CloseHandle(handle);
			}
		}
	};

	struct FileContent {
		enum class State { not_a_file, unreadable, read };

		State state = State::not_a_file;
		std::string content;
		DWORD error = 0;
	};

	/// Reads at most `limit` bytes of a file, following links. Nothing there, or a folder, is "not a file".
	FileContent read_file(const fs::path& path, const std::size_t limit) {
		// No FILE_FLAG_BACKUP_SEMANTICS: such an open was seen to pass another program's lock. A folder fails to open without it.
		const Handle file { CreateFileW(
			path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
			FILE_ATTRIBUTE_NORMAL, nullptr
		) };
		if (file.handle == INVALID_HANDLE_VALUE) {
			const DWORD error = GetLastError();
			if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND || error == ERROR_INVALID_NAME || error == ERROR_BAD_NETPATH
				|| error == ERROR_BAD_NET_NAME || error == ERROR_DIRECTORY || error == ERROR_FILENAME_EXCED_RANGE) {
				return {};
			}
			const DWORD attributes = GetFileAttributesW(path.c_str());
			if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY)) {
				return {};
			}
			return { .state = FileContent::State::unreadable, .content = {}, .error = error };
		}

		// A device or a pipe behind a link.
		if (GetFileType(file.handle) != FILE_TYPE_DISK) {
			return {};
		}
		std::string content(limit, '\0');
		std::size_t size = 0;
		while (size < content.size()) {
			DWORD count = 0;
			if (!ReadFile(file.handle, content.data() + size, static_cast<DWORD>(content.size() - size), &count, nullptr)) {
				return { .state = FileContent::State::unreadable, .content = {}, .error = GetLastError() };
			}
			if (count == 0) {
				break;
			}
			size += count;
		}
		content.resize(size);
		return { .state = FileContent::State::read, .content = std::move(content), .error = 0 };
	}
}

export namespace vscode_project {
	inline constexpr std::wstring_view file_name = L"warcraft.json";
	inline constexpr std::size_t max_file_bytes = 1024 * 1024;
	/// Objects and lists inside one another, the root object included.
	inline constexpr int max_depth = 64;

	/// Why a project file cannot be used.
	enum class Problem { cannot_read, too_large, invalid_json, too_deep, not_an_object, no_mapdir };

	struct ParseError {
		Problem problem;
		/// Only for invalid_json, when known.
		std::optional<std::size_t> line;
	};

	/// The "mapdir" entry of the text of a project file, read as the extension reads it: UTF-8, one byte order mark allowed, no comments,
	/// of repeated entries the last counts. An empty or non-string entry is no_mapdir.
	std::expected<std::wstring, ParseError> parse_mapdir(std::string_view content) {
		const auto failed = [](const Problem problem, const std::optional<std::size_t> line = std::nullopt) {
			return std::unexpected(ParseError { problem, line });
		};
		if (content.size() > max_file_bytes) {
			return failed(Problem::too_large);
		}
		if (content.starts_with("\xEF\xBB\xBF")) {
			content.remove_prefix(3);
		}
		// The JSON library skips a mark of its own and takes a NUL byte for the end of the text. Neither is JSON.
		if (content.starts_with("\xEF\xBB\xBF")) {
			return failed(Problem::invalid_json, 1);
		}
		if (const std::size_t nul = content.find('\0'); nul != std::string_view::npos) {
			return failed(Problem::invalid_json, vscode_project_detail::line_of(content, nul + 1));
		}
		try {
			vscode_project_detail::ProjectFileReader reader(max_depth);
			if (!nlohmann::json::sax_parse(content.begin(), content.end(), &reader)) {
				if (reader.too_deep) {
					return failed(Problem::too_deep);
				}
				std::optional<std::size_t> line;
				if (reader.error_position) {
					line = vscode_project_detail::line_of(content, *reader.error_position);
				}
				return failed(Problem::invalid_json, line);
			}
			if (!reader.root_is_object) {
				return failed(Problem::not_an_object);
			}
			if (!reader.mapdir || reader.mapdir->empty()) {
				return failed(Problem::no_mapdir);
			}
			// The library has checked that the text is UTF-8.
			return fs::path(std::u8string(reader.mapdir->begin(), reader.mapdir->end())).wstring();
		} catch (const std::exception&) {
			return failed(Problem::invalid_json);
		}
	}

	/// What node's path.resolve(root, mapdir) gives, by name only: nothing on disk is looked at. Empty for what is refused: an empty text,
	/// a NUL character, a drive without a backslash ("D:x"), "\\?\" and "\\.\" paths, and a root that is not a full path.
	std::optional<fs::path> resolve_mapdir(const fs::path& root, const std::wstring_view mapdir) {
		namespace detail = vscode_project_detail;
		if (mapdir.empty() || mapdir.contains(L'\0')) {
			return std::nullopt;
		}
		const std::wstring target = detail::with_backslashes(mapdir);
		if (target.starts_with(L"\\\\?\\") || target.starts_with(L"\\\\.\\")) {
			return std::nullopt;
		}
		if (target.size() >= 2 && detail::is_letter(target[0]) && target[1] == L':' && (target.size() == 2 || target[2] != L'\\')) {
			return std::nullopt;
		}
		const std::wstring base = detail::with_backslashes(root.native());
		const auto base_split = detail::split_volume(base);
		if (!base_split) {
			return std::nullopt;
		}

		std::vector<std::wstring_view> names;
		std::wstring result;
		if (const auto full = detail::split_volume(target)) {
			result = full->volume;
			detail::add_names(names, full->rest);
		} else {
			result = base_split->volume;
			if (!target.starts_with(L'\\')) {
				detail::add_names(names, base_split->rest);
			}
			detail::add_names(names, target);
		}
		result += L'\\';
		for (std::size_t i = 0; i < names.size(); ++i) {
			if (i != 0) {
				result += L'\\';
			}
			result += names[i];
		}
		return fs::path(result);
	}

	/// Whether `path` names something inside `folder`, not the folder itself. Both are full paths; compared by name, ignoring case.
	bool is_strictly_below(const fs::path& folder, const fs::path& path) {
		const auto outer = resolve_mapdir(folder, L".");
		const auto inner = resolve_mapdir(path, L".");
		if (!outer || !inner) {
			return false;
		}
		std::wstring prefix = outer->native();
		if (!prefix.ends_with(L'\\')) {
			prefix += L'\\';
		}
		const std::wstring_view name = inner->native();
		return name.size() > prefix.size() && vscode_project_detail::equal_ignoring_case(name.substr(0, prefix.size()), prefix);
	}

	/// The map is not part of a project: Test Map behaves as without projects.
	struct NoProject {};

	struct Project {
		/// The folder that holds warcraft.json.
		fs::path root;
	};

	/// There is a project file next to the map that cannot be used: nothing must be started.
	struct BrokenProject {
		fs::path root;
		Problem problem;
		/// Only for invalid_json, when known.
		std::optional<std::size_t> line;
		/// Only for cannot_read: the Windows error text.
		std::wstring system_error;
	};

	using Detection = std::variant<NoProject, Project, BrokenProject>;

	/// Looks for warcraft.json in the parent of the map folder, nowhere else. It is the map's project when its "mapdir" is that folder.
	Detection find_project(const fs::path& map_folder) {
		const fs::path map = test_launch::map_argument(map_folder);
		if (!map.is_absolute() || !map.has_relative_path()) {
			return NoProject {};
		}
		const fs::path root = map.parent_path();

		// One byte more than allowed tells a file that is too large.
		const auto file = vscode_project_detail::read_file(root / file_name, max_file_bytes + 1);
		using State = vscode_project_detail::FileContent::State;
		if (file.state == State::not_a_file) {
			return NoProject {};
		}
		if (file.state == State::unreadable) {
			return BrokenProject {
				.root = root,
				.problem = Problem::cannot_read,
				.line = std::nullopt,
				.system_error = vscode_project_detail::system_error_text(file.error),
			};
		}
		const auto mapdir = parse_mapdir(file.content);
		if (!mapdir) {
			return BrokenProject { .root = root, .problem = mapdir.error().problem, .line = mapdir.error().line, .system_error = {} };
		}

		const auto target = resolve_mapdir(root, *mapdir);
		if (!target || !is_strictly_below(root, *target)) {
			return NoProject {};
		}
		const auto name = resolve_mapdir(map, L".");
		std::error_code ec;
		if ((name && vscode_project_detail::equal_ignoring_case(target->native(), name->native())) || fs::equivalent(*target, map, ec)) {
			return Project { root };
		}
		return NoProject {};
	}
}
