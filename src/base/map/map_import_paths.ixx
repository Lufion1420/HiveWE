export module MapImportPaths;

import std;
import Imports;

// Which paths Import to Map may write inside a map folder (Asana 1220970799990460).

export namespace map_import {
	enum class FileRole {
		model,
		texture
	};

	struct MapPath {
		/// Backslash separated, in the case given.
		std::string display;
		/// `display` in lowercase: Windows and the game take two paths with the same key for one file.
		std::string key;
	};

	struct PathRefusal {
		enum class Kind {
			/// The path may not be written at all.
			bad_path,
			/// The path is fine, but this kind of file is not imported.
			not_supported
		};
		Kind kind;
		std::string reason;
	};

	/// All in bytes, which are characters here. An MDX texture name holds 259, and the rest is headroom for the map folder and the
	/// temporary file suffix under MAX_PATH.
	constexpr std::size_t max_path_length = 200;
	constexpr std::size_t max_components = 8;
	constexpr std::size_t max_component_length = 100;

	/// What a part of a path may hold: ASCII letters, digits and a few marks. Left out on purpose: `~` (the 8.3 short name of another
	/// file, WAR3MA~1.W3I), `:` (drives and streams), wildcards, control characters and everything outside ASCII.
	bool is_allowed_character(const char character) {
		return (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z') || (character >= '0' && character <= '9')
			|| std::string_view(" _-.()[]+,'&!#@$%=").contains(character);
	}
}

namespace {
	std::string ascii_lowercase(const std::string_view text) {
		std::string result(text);
		for (char& character : result) {
			if (character >= 'A' && character <= 'Z') {
				character += 'a' - 'A';
			}
		}
		return result;
	}

	/// Windows reads these as a device in any folder and with any extension.
	bool is_device_name(const std::string_view lowercase_component) {
		std::string_view stem = lowercase_component.substr(0, lowercase_component.find('.'));
		while (stem.ends_with(' ')) {
			stem.remove_suffix(1);
		}
		if (stem.size() == 4 && (stem.starts_with("com") || stem.starts_with("lpt")) && stem[3] >= '0' && stem[3] <= '9') {
			return true;
		}
		constexpr std::array<std::string_view, 7> names = { "con", "prn", "aux", "nul", "conin$", "conout$", "clock$" };
		return std::ranges::contains(names, stem);
	}

	/// Names that belong to the map, its archive or version control.
	bool is_reserved_name(const std::string_view lowercase_component) {
		constexpr std::array<std::string_view, 6> names = {
			"(listfile)", "(attributes)", "(signature)", "conversation.json", ".git", ".svn",
		};
		static const Imports imports {};
		return std::ranges::contains(names, lowercase_component)
			|| std::ranges::any_of(imports.blacklist, [&](const std::string& name) {
				   return ascii_lowercase(name) == lowercase_component;
			   });
	}
}

export namespace map_import {
	/// The allowlist for a file Import to Map writes. `utf8` is relative to the map folder, separated by backslashes or slashes, and
	/// untrusted. A path that passes stays inside the map folder and names no file of the map itself; links in the folders on the way are
	/// the writer's check.
	std::expected<MapPath, PathRefusal> validate_map_path(const std::string_view utf8, const FileRole role) {
		const auto bad = [](std::string reason) {
			return std::unexpected(PathRefusal { .kind = PathRefusal::Kind::bad_path, .reason = std::move(reason) });
		};

		if (utf8.empty() || utf8.size() > max_path_length) {
			return bad(std::format("the path is empty or longer than {} characters", max_path_length));
		}
		if (!std::ranges::all_of(utf8, [](const char c) { return c == '\\' || c == '/' || map_import::is_allowed_character(c); })) {
			return bad("the path holds a character that is not allowed");
		}

		MapPath path { .display = std::string(utf8) };
		std::ranges::replace(path.display, '/', '\\');
		path.key = ascii_lowercase(path.display);

		std::size_t components = 0;
		for (std::size_t start = 0; start <= path.key.size(); components++) {
			const std::size_t end = std::min(path.key.find('\\', start), path.key.size());
			const std::string_view component = std::string_view(path.key).substr(start, end - start);
			const bool first = start == 0;
			start = end + 1;

			if (components == max_components) {
				return bad(std::format("the path is deeper than {} levels", max_components));
			}
			if (component.empty() || component.size() > max_component_length) {
				return bad(std::format("a part of the path is empty or longer than {} characters", max_component_length));
			}
			// A trailing dot also covers "." and "..".
			if (component.starts_with(' ') || component.ends_with('.') || component.ends_with(' ')) {
				return bad("a part of the path starts with a space or ends with a dot or space");
			}
			if (is_device_name(component)) {
				return bad("the path holds a Windows device name");
			}
			const bool import_folder = first && component == "war3mapimported";
			if ((component.starts_with("war3map") && !import_folder) || is_reserved_name(component)) {
				return bad("the path names a file or folder reserved for the map");
			}
			if (component.ends_with(".hivewe-tmp")) {
				return bad("the path names a temporary file");
			}
			if (first && component.ends_with(".w3mod")) {
				return bad("the path would override game data");
			}
		}

		const std::string_view file_name = std::string_view(path.key).substr(path.key.rfind('\\') + 1);
		const std::size_t dot = file_name.rfind('.');
		// A name that is only an extension has none.
		const std::string_view extension = dot == std::string_view::npos || dot == 0 ? std::string_view() : file_name.substr(dot);
		const bool supported = role == FileRole::model ? extension == ".mdx"
													   : extension == ".blp" || extension == ".dds" || extension == ".tga";
		if (!supported) {
			return std::unexpected(PathRefusal {
				.kind = PathRefusal::Kind::not_supported,
				.reason = role == FileRole::model ? "only .mdx models are imported" : "only .blp, .dds and .tga textures are imported",
			});
		}
		return path;
	}
}
