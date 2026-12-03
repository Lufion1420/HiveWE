module;

#define __STORMLIB_NO_STATIC_LINK__
#include "StormLib.h"
#include <filesystem>

export module ProtectionPipeline;

import std;
import Map;
import MapGlobal;
import Hierarchy;
import Imports;
import ScriptPreservation;
import MapInfo;
import BinaryReader;
import MPQ;
import AssetObfuscation;
import LuaSyntax;
import WmProtected;

namespace fs = std::filesystem;

export struct ProtectionOptions {
	// MPQ archive hardening
	bool remove_listfile = true;
	bool remove_attributes = true;
	bool encrypt_files = true;
	bool inject_junk_files = false;
	int junk_file_count = 50;

	// Trigger hardening
	bool remove_gui_triggers = true;
	bool strip_trigger_strings = false;

	// Metadata sanitization
	bool clear_author = false;
	bool clear_description = false;
	bool clear_loading_text = false;
	bool normalize_name = false;

	// Asset path obfuscation - plumbing only so far (see run_async_pack()); enumerate_rename_candidates()
	// runs to validate the module boundary, but no file is actually renamed or has its references
	// rewritten yet, so enabling this currently just fails the export with a clear message rather
	// than silently doing nothing or shipping a map with dangling references.
	bool obfuscate_asset_paths = false;
};

export struct SyncSaveResult {
	bool success = false;
	std::string error;
};

export struct PackResult {
	bool success = false;
	std::string error;
	/// Set on success when something was packed the user should know about (a Lua script that already had a syntax error).
	std::string warning;
};

/// The parse result of one Lua script under a map folder.
export struct LuaScriptParse {
	std::string name;
	std::optional<LuaSyntaxError> error;
};

/// Parses every Lua script of map_script_file_names present under `directory`. A file that cannot be read is left out.
export std::vector<LuaScriptParse> parse_lua_scripts(const fs::path& directory) {
	std::vector<LuaScriptParse> result;
	for (const std::string_view name : map_script_file_names) {
		if (!name.ends_with(".lua")) {
			continue;
		}
		std::ifstream in(directory / fs::path(name), std::ios::binary);
		if (!in) {
			continue;
		}
		const std::string text { std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>() };
		result.push_back({ std::string(name), check_lua_syntax(text) });
	}
	return result;
}

/// Compares the Lua scripts before and after the pack's rewrite steps. Refuses (success false) when a script that parsed before no
/// longer parses: a rewrite broke it. A script that already failed to parse is packed with a warning: protection did not cause it.
export PackResult judge_rewritten_lua_scripts(const std::vector<LuaScriptParse>& before, const std::vector<LuaScriptParse>& after) {
	PackResult result { true, "", "" };
	for (const LuaScriptParse& script : after) {
		if (!script.error) {
			continue;
		}
		const auto original = std::ranges::find(before, script.name, &LuaScriptParse::name);
		const std::string where = describe_lua_syntax_error(*script.error, {}, "It has a Lua syntax error", false);
		if (original == before.end() || !original->error) {
			return { false, std::format("Protecting the map broke '{}', so no protected map was written. {}", script.name, where), "" };
		}
		if (!result.warning.empty()) {
			result.warning += ' ';
		}
		result.warning += std::format("'{}' already had a syntax error before protection and was packed as it is. {}", script.name, where);
	}
	return result;
}

/// Runs `save`, then `restore`, which runs even when `save` throws. A throw becomes {false, what()}.
/// Test seam for run_sync_save_and_restore(), which cannot be called in tests (no Map).
export SyncSaveResult save_restoring_state(const std::function<SyncSaveResult()>& save, const std::function<void()>& restore) {
	struct RestoreGuard {
		const std::function<void()>& restore;
		~RestoreGuard() {
			// A throw out of a destructor would terminate the program; restore only assigns, so this is not expected.
			try {
				restore();
			} catch (...) {
				std::println(stderr, "Map Protector: restoring the editor state after the save failed");
			}
		}
	} guard{ restore };

	try {
		return save();
	} catch (const std::exception& e) {
		return { false, e.what() };
	} catch (...) {
		return { false, "Saving the map to a temporary folder failed with an unknown error." };
	}
}

/// Saves the currently loaded map into temp_dir with the requested metadata fields cleared.
///
/// This is the only function in the pipeline allowed to touch the global `map`/`hierarchy`
/// singletons. Map::save() mutates map->filesystem_path/map->name when the target path differs
/// from the map's own folder, and its sub-steps (info.save(), triggers.save(), etc.) resolve
/// their write locations through hierarchy.map_directory rather than the path passed to save() -
/// see HiveWE::save_current_map_as() for the existing precedent of redirecting map_directory
/// before a save to a different location. Both are redirected here and restored immediately and
/// unconditionally once save() returns, so no other code can observe the redirected state.
/// Must be called on the UI thread, synchronously, before any background work starts.
export SyncSaveResult run_sync_save_and_restore(const fs::path& temp_dir, const ProtectionOptions& options) {
	if (!map || !map->loaded) {
		return { false, "No map is loaded." };
	}

	const fs::path original_filesystem_path = map->filesystem_path;
	const std::string original_name = map->name;
	const fs::path original_map_directory = hierarchy.map_directory;

	const std::string original_author = map->info.author;
	const std::string original_description = map->info.description;
	const std::string original_loading_screen_text = map->info.loading_screen_text;
	const std::string original_loading_screen_title = map->info.loading_screen_title;
	const std::string original_loading_screen_subtitle = map->info.loading_screen_subtitle;
	const std::string original_info_name = map->info.name;

	if (options.clear_author) {
		map->info.author.clear();
	}
	if (options.clear_description) {
		map->info.description.clear();
	}
	if (options.clear_loading_text) {
		map->info.loading_screen_text.clear();
		map->info.loading_screen_title.clear();
		map->info.loading_screen_subtitle.clear();
	}
	if (options.normalize_name) {
		map->info.name = "Warcraft III Map";
	}

	return save_restoring_state(
		[&]() -> SyncSaveResult {
			hierarchy.map_directory = temp_dir;
			if (!map->save(temp_dir)) {
				return { false, "Failed to save map data to a temporary folder." };
			}
			// The temporary folder would hold the map's previous script, which no longer matches the saved data.
			if (map->script_compile_failed) {
				return { false, "The map script could not be generated, so no protected map was written." };
			}
			return { true, "" };
		},
		[&]() {
			map->filesystem_path = original_filesystem_path;
			map->name = original_name;
			hierarchy.map_directory = original_map_directory;
			map->info.author = original_author;
			map->info.description = original_description;
			map->info.loading_screen_text = original_loading_screen_text;
			map->info.loading_screen_title = original_loading_screen_title;
			map->info.loading_screen_subtitle = original_loading_screen_subtitle;
			map->info.name = original_info_name;
		}
	);
}

/// Copies a folder-mode map's loose files into temp_dir untouched. Unlike
/// run_sync_save_and_restore(), this never loads the map into HiveWE's Map object, so files
/// HiveWE doesn't fully understand (e.g. an externally compiled war3map.lua) pass through
/// byte-for-byte instead of being regenerated from HiveWE's own state.
SyncSaveResult copy_source_folder(const fs::path& source_directory, const fs::path& temp_dir) {
	if (!fs::exists(source_directory / "war3map.w3i")) {
		return { false, "The selected folder is not a Warcraft III map (no war3map.w3i)." };
	}

	std::error_code ec;
	fs::copy(source_directory, temp_dir, fs::copy_options::recursive | fs::copy_options::overwrite_existing, ec);
	if (ec) {
		return { false, "Failed to copy the source map: " + ec.message() };
	}
	remove_map_write_temp_files(temp_dir);
	return { true, "" };
}

/// Unpacks a .w3x/.w3m archive into temp_dir. Mirrors HiveWE::load_mpq(): wildcard enumeration
/// depends on the archive's (listfile) and loses real names when it's absent, so the fixed set
/// of core map files is also fetched directly by name, which works regardless of listfile
/// presence since MPQ files are looked up by name hash.
/// Parses war3map.imp's binary format - matches Imports::save()'s writer exactly: u32 version,
/// u32 count, then `count` entries of {u8 import-category flag; null-terminated path string}. Only
/// the path is needed here, so the flag (whose meaning doesn't matter for this purpose) is skipped
/// rather than interpreted. Returns whatever was parsed successfully if the file is truncated or
/// malformed, rather than failing the whole unpack over a manifest that's inherently non-critical to
/// map loading (see unpack_source_archive()'s doc comment on why this file is being read at all).
std::vector<std::string> parse_import_manifest_paths(const fs::path& imp_path) {
	std::vector<std::string> paths;
	auto file = read_file(imp_path);
	if (!file) {
		return paths;
	}

	try {
		BinaryReader& reader = file.value();
		reader.advance(4); // version
		const uint32_t count = reader.read<uint32_t>();
		paths.reserve(count);
		for (uint32_t i = 0; i < count; ++i) {
			reader.advance(1); // import-category flag, not needed here
			paths.push_back(reader.read_c_string());
		}
	} catch (const std::exception&) {
		// Truncated/malformed manifest: keep whatever was parsed before the failure.
	}
	return paths;
}

/// True for a filename matching StormLib's own placeholder pattern for an archive entry it couldn't
/// resolve a real name for: "File" + exactly 8 digits + "." + a guessed extension (falling back to
/// the literal extension ".xxx" when it can't even guess that). MPQ::unpack()'s wildcard enumeration
/// (used by unpack_source_archive() below to seed temp_dir from a source archive) produces exactly
/// these names for every entry a listfile-less archive can't identify - confirmed directly, via a
/// standalone repro against a real archive, that SFileAddFileEx unconditionally rejects re-adding
/// any file under this exact name pattern with ERROR_INVALID_PARAMETER (error 87), regardless of the
/// file's actual content: two different files sharing this pattern both failed identically, while
/// the same bytes under a normal name succeeded, so StormLib treats the pattern itself as reserved,
/// not just an unlucky guess.
export bool is_stormlib_fabricated_name(const std::string& filename) {
	constexpr std::string_view prefix = "File";
	if (!filename.starts_with(prefix)) {
		return false;
	}
	size_t i = prefix.size();
	const size_t digits_start = i;
	while (i < filename.size() && std::isdigit(static_cast<unsigned char>(filename[i]))) {
		++i;
	}
	return i - digits_start == 8 && i < filename.size() && filename[i] == '.' && i + 1 < filename.size();
}

SyncSaveResult unpack_source_archive(const fs::path& source_file, const fs::path& temp_dir) {
	mpq::MPQ mpq;
	if (!mpq.open(source_file)) {
		return { false, "Failed to open the archive. It might be open in another program." };
	}

	std::vector<std::string> failed_names;
	if (!mpq.unpack(temp_dir, &failed_names)) {
		std::string message = "Failed to unpack the archive. These files could not be extracted:";
		for (std::size_t i = 0; i < failed_names.size() && i < 5; ++i) {
			message += " " + failed_names[i];
		}
		if (failed_names.size() > 5) {
			message += std::format(" and {} more", failed_names.size() - 5);
		}
		return { false, message };
	}

	// extract_file: an absent name is skipped, a name the archive holds but cannot extract is an error.
	static const Imports imports;
	// Plus a script under scripts\: it has a fixed name too, and losing it would lose the map's code.
	std::vector<std::string> names_to_extract(imports.blacklist.begin(), imports.blacklist.end());
	names_to_extract.insert(names_to_extract.end(), subfolder_script_file_names.begin(), subfolder_script_file_names.end());
	for (const std::string& name : names_to_extract) {
		if (mpq.extract_file(name, temp_dir / name) == decltype(mpq)::ExtractResult::failed) {
			return { false, std::format("Failed to unpack the archive: {} could not be extracted.", name) };
		}
	}

	// Without a (listfile), mpq.unpack()'s wildcard enumeration above returns every custom import
	// under a StormLib-fabricated name (e.g. "File00001234.blp") - completely disconnected from the
	// name every script/object-data/model reference actually uses, which silently breaks every one
	// of those references (this is what previously made Asset Path Obfuscation rename real assets
	// out from under an entire map's worth of intact references - not a bug in the rewrite logic
	// itself, but every candidate it had to work with was already wrong). war3map.imp - the standard
	// WC3 import manifest, written by the World Editor, HiveWE, and evidently third-party build
	// tools too - already lists every custom import's real path, so it's reused here as a substitute
	// listfile: extract_file() looks files up by name hash, so this recovers the real name
	// regardless of whether the archive has a (listfile) at all.
	if (const fs::path imp_path = temp_dir / "war3map.imp"; fs::exists(imp_path)) {
		for (const std::string& name : parse_import_manifest_paths(imp_path)) {
			if (mpq.extract_file(name, temp_dir / name) == decltype(mpq)::ExtractResult::failed) {
				return { false, std::format("Failed to unpack the archive: {} could not be extracted.", name) };
			}
		}
	}

	// Delete every stale fabricated-name copy left over from the wildcard unpack above, now that
	// real-named copies have been recovered wherever the manifest lists them. Originally left in
	// place on the theory they were harmless clutter never referenced by anything - wrong: once
	// Asset Path Obfuscation runs, it doesn't know these are duplicates (there's no fabricated-name-
	// to-real-name mapping to check against - MPQ::unpack() doesn't expose one), so it treats each
	// one as an ordinary file, renames it to a *new*, non-fabricated-looking name, and ships it in
	// the output archive right alongside the real asset's own separately-renamed copy - silently
	// doubling the size of every custom asset in the protected map. A file matching this pattern
	// that ISN'T listed in war3map.imp was never going to pack successfully anyway (see
	// is_stormlib_fabricated_name()'s comment) and is simply dropped, same net effect as before.
	// Collected first, then deleted in a separate pass - modifying the directory tree while still
	// iterating it is unspecified behavior, even though only already-visited files are removed here.
	std::vector<fs::path> fabricated_files;
	for (const auto& entry : fs::recursive_directory_iterator(temp_dir)) {
		if (entry.is_regular_file() && is_stormlib_fabricated_name(entry.path().filename().string())) {
			fabricated_files.push_back(entry.path());
		}
	}
	std::error_code fabricated_cleanup_ec;
	for (const fs::path& path : fabricated_files) {
		fs::remove(path, fabricated_cleanup_ec);
	}

	if (!fs::exists(temp_dir / "war3map.w3i")) {
		return { false, "The archive does not contain a valid Warcraft III map (war3map.w3i is missing)." };
	}
	return { true, "" };
}

/// Rewrites war3map.w3i's metadata fields under temp_dir in isolation. MapInfo only depends on
/// Hierarchy, not the rest of Map, so this avoids loading/regenerating terrain, triggers, or the
/// map script - unlike run_sync_save_and_restore(). MapInfo::save() needs a tileset byte that
/// MapInfo::load() itself discards, so it's read directly from war3map.w3e's header instead
/// (same layout Terrain::load() parses: 4-byte "W3E!" magic, 4-byte version, 1-byte tileset).
SyncSaveResult sanitize_metadata(const fs::path& temp_dir, const ProtectionOptions& options) {
	if (!options.clear_author && !options.clear_description && !options.clear_loading_text && !options.normalize_name) {
		return { true, "" };
	}

	// Restored on every exit, including a throw from the w3e header read below.
	struct MapDirectoryRestore {
		fs::path original = hierarchy.map_directory;
		~MapDirectoryRestore() { hierarchy.map_directory = original; }
	} restore_map_directory;
	hierarchy.map_directory = temp_dir;

	SyncSaveResult result{ true, "" };
	try {
		char tileset = 'L';
		if (auto w3e = hierarchy.map_file_read("war3map.w3e"); w3e && w3e->read_string(4) == "W3E!") {
			w3e->advance(4); // format version
			tileset = w3e->read<char>();
		}

		MapInfo info;
		info.load();
		if (options.clear_author) {
			info.author.clear();
		}
		if (options.clear_description) {
			info.description.clear();
		}
		if (options.clear_loading_text) {
			info.loading_screen_text.clear();
			info.loading_screen_title.clear();
			info.loading_screen_subtitle.clear();
		}
		if (options.normalize_name) {
			info.name = "Warcraft III Map";
		}
		info.save(tileset);
	} catch (const std::exception& e) {
		result = { false, std::string("Failed to sanitize map metadata: ") + e.what() };
	}

	return result;
}

/// Entry point for protecting an external map file/folder, bypassing Map::load()/save()
/// entirely. Must be called on the UI thread, synchronously, before any background work starts -
/// sanitize_metadata() briefly redirects the global hierarchy.map_directory, same constraint as
/// run_sync_save_and_restore().
export SyncSaveResult prepare_source_path(const fs::path& source, const fs::path& temp_dir, const ProtectionOptions& options) {
	std::error_code ec;
	const bool is_dir = fs::is_directory(source, ec);

	// Before StormLib. An unreadable file falls through to the archive error.
	if (!is_dir) {
		if (const auto sniff = sniff_protected(source); sniff && sniff->is_protected) {
			return { false, protected_refusal_text(*sniff) };
		}
	}

	SyncSaveResult result = is_dir ? copy_source_folder(source, temp_dir) : unpack_source_archive(source, temp_dir);
	if (!result.success) {
		return result;
	}

	return sanitize_metadata(temp_dir, options);
}

/// Adds `count` files with random names, extensions, and content to temp_dir so they get
/// packed into the archive alongside the real map files. Purely cosmetic noise for anyone
/// enumerating archive contents - WC3 only loads files that are actually referenced by name,
/// so unreferenced junk is silently ignored by the game.
void inject_junk_files(const fs::path& temp_dir, int count) {
	static constexpr std::array<std::string_view, 5> junk_extensions = { ".blp", ".mdx", ".wav", ".dat", ".txt" };

	std::mt19937 rng{ std::random_device{}() };
	std::uniform_int_distribution<int> hex_digit(0, 15);
	std::uniform_int_distribution<int> extension_index(0, static_cast<int>(junk_extensions.size()) - 1);
	std::uniform_int_distribution<int> content_size(64, 2048);
	std::uniform_int_distribution<int> content_byte(0, 255);

	for (int i = 0; i < count; ++i) {
		std::string name = "_junk_";
		for (int digit = 0; digit < 8; ++digit) {
			name += "0123456789abcdef"[hex_digit(rng)];
		}
		name += junk_extensions[extension_index(rng)];

		std::vector<char> content(content_size(rng));
		for (char& byte : content) {
			byte = static_cast<char>(content_byte(rng));
		}

		std::ofstream file(temp_dir / name, std::ios::binary);
		file.write(content.data(), static_cast<std::streamsize>(content.size()));
	}
}

/// Reads temp_dir/war3map.wts directly off disk and parses it into id -> text, independent of
/// the TriggerStrings class (which reads through the global hierarchy) so this stays a plain,
/// background-thread-safe file operation. Mirrors TriggerStrings::load()'s parsing exactly,
/// including its zero-pad-to-3-digits key convention, since callers match against that format.
std::unordered_map<std::string, std::string> parse_trigger_strings_file(const fs::path& wts_path) {
	std::unordered_map<std::string, std::string> table;

	std::ifstream stream(wts_path, std::ios::binary);
	if (!stream) {
		return table;
	}
	std::string contents((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());

	// Skip a leading UTF-8 BOM, which TriggerStrings::save() always writes.
	if (contents.starts_with("\xEF\xBB\xBF")) {
		contents.erase(0, 3);
	}

	std::istringstream file(contents);
	std::string key;
	std::string line;
	while (std::getline(file, line)) {
		if (!line.empty() && line.back() == '\r') {
			line.pop_back();
		}
		if (line.empty() || line.starts_with("//")) {
			continue;
		}

		if (line.front() == '{') {
			std::string value;
			bool first = true;
			while (std::getline(file, line) && !line.empty() && line.front() != '}') {
				if (!line.empty() && line.back() == '\r') {
					line.pop_back();
				}
				value += (first ? "" : "\n") + line;
				first = false;
			}
			table[key] = value;
		} else {
			const size_t found = line.find(' ') + 1;
			if (found == std::string::npos || found >= line.size()) {
				continue;
			}
			const int padsize = std::max(0, 3 - (static_cast<int>(line.size()) - static_cast<int>(found)));
			key = "TRIGSTR_" + std::string(padsize, '0') + line.substr(found);
		}
	}
	return table;
}

/// If `literal` (a string literal's raw, still-escaped content as it appears in source) is a
/// trigger string reference, returns its canonical zero-padded key (e.g. "TRIGSTR_007").
/// WC3 recognizes a string value as a trigger string reference if it *starts* with "TRIGSTR_"
/// followed by digits - trailing characters after the digits are accepted but ignored by the
/// engine (community-documented: "TRIGSTR_7abc" still resolves to trigger string #7) - so this
/// matches on the same prefix+digits rule rather than requiring an exact whole-string match.
std::optional<std::string> trigstr_key_from_literal(const std::string& literal) {
	constexpr std::string_view prefix = "TRIGSTR_";
	if (!literal.starts_with(prefix)) {
		return std::nullopt;
	}

	size_t i = prefix.size();
	const size_t digits_start = i;
	while (i < literal.size() && std::isdigit(static_cast<unsigned char>(literal[i]))) {
		++i;
	}
	if (i == digits_start) {
		return std::nullopt;
	}

	std::string digits = literal.substr(digits_start, i - digits_start);
	const size_t first_nonzero = digits.find_first_not_of('0');
	digits = (first_nonzero == std::string::npos) ? "0" : digits.substr(first_nonzero);
	if (digits.size() < 3) {
		digits.insert(0, 3 - digits.size(), '0');
	}
	return "TRIGSTR_" + digits;
}

/// Resolves TRIGSTR references in war3map.w3i's own text fields (name, author, description,
/// loading screen text/title/subtitle, plus every player's and force's custom name) and rewrites
/// the file if anything changed. These are plain strings that can themselves literally read
/// "TRIGSTR_XXX" - the World Editor writes that when a field is set via a localized/custom-text
/// string picker, which is the common case for the loading screen fields and sometimes the map
/// name - and exactly the same applies to a force's custom name (e.g. "Konoha", "Otogakure"): found
/// via a real map whose forces all read the World-Editor-default "Team 1"/"Team 2" labels in-game
/// after protection despite the .w3i itself listing real custom names, because those names were
/// stored as TRIGSTR_XXX placeholders this function didn't resolve. Left unpatched, any of these
/// fields go dangling the instant war3map.wts is deleted: the map name/loading screen text/force
/// names then show up blank or revert to their default in-game, even with every "Metadata
/// Sanitization" checkbox left off, since that's a separate code path.
/// Fails (does not delete war3map.wts) if a referenced key has no entry in the wts table, mirroring
/// the script-patching behavior below - a dangling reference here is unrecoverable once wts is gone.
SyncSaveResult inline_map_info_trigger_strings(const fs::path& temp_dir, const std::unordered_map<std::string, std::string>& trigger_string_table) {
	if (!fs::exists(temp_dir / "war3map.w3i")) {
		return { true, "" };
	}

	// Restored on every exit, including a throw from the w3e header read below.
	struct MapDirectoryRestore {
		fs::path original = hierarchy.map_directory;
		~MapDirectoryRestore() { hierarchy.map_directory = original; }
	} restore_map_directory;
	hierarchy.map_directory = temp_dir;

	SyncSaveResult result{ true, "" };
	try {
		char tileset = 'L';
		if (auto w3e = hierarchy.map_file_read("war3map.w3e"); w3e && w3e->read_string(4) == "W3E!") {
			w3e->advance(4); // format version
			tileset = w3e->read<char>();
		}

		MapInfo info;
		info.load();

		bool changed = false;
		std::string unresolved_key;
		auto resolve = [&](std::string& field) -> bool {
			const std::optional<std::string> key = trigstr_key_from_literal(field);
			if (!key) {
				return true;
			}
			const auto found = trigger_string_table.find(*key);
			if (found == trigger_string_table.end()) {
				unresolved_key = *key;
				return false;
			}
			field = found->second;
			changed = true;
			return true;
		};

		bool ok = resolve(info.name) && resolve(info.author) && resolve(info.description)
			&& resolve(info.loading_screen_text) && resolve(info.loading_screen_title) && resolve(info.loading_screen_subtitle);

		for (auto& player : info.players) {
			ok = ok && resolve(player.name);
		}
		for (auto& force : info.forces) {
			ok = ok && resolve(force.name);
		}

		if (!ok) {
			result = { false, std::format("war3map.w3i references {} which has no entry in war3map.wts - aborting rather than shipping a map with unresolved map name/loading screen/force text.", unresolved_key) };
		} else if (changed) {
			info.save(tileset);
		}
	} catch (const std::exception& e) {
		result = { false, std::string("Failed to inline trigger strings into war3map.w3i: ") + e.what() };
	}

	return result;
}

/// Rewrites literal path arguments in war3map.j/war3map.lua string literals that match a renamed
/// asset candidate (e.g. AddSpecialEffect("war3mapImported\\Foo.mdx", ...) after Foo.mdx has been
/// renamed). Reuses find_string_literals() - the same JASS/Lua-aware literal scanner built for
/// TRIGSTR inlining below - but unlike TRIGSTR resolution, a literal that doesn't match any
/// candidate is not an error: most string literals in a script aren't asset paths at all (dialogue
/// text, unit names, ...), so only literals whose unescaped content match-keys to a candidate are
/// touched. Must run before strip_trigger_strings_step() in the pipeline (see run_async_pack()) so
/// the TRIGSTR pass, which also rewrites these same two files, always sees the final script text.
///
/// Known, disclosed limitation: a path built at runtime via string concatenation
/// (e.g. "war3mapImported\\" .. part .. ".mdx") is not a single literal and is invisible to this
/// static scan - that asset will not be rewritten. Same category of limitation already disclosed
/// for strip_trigger_strings' object-data scope gap above.
export AssetObfuscationResult rewrite_script_asset_references(const fs::path& temp_dir, const std::vector<RenameCandidate>& candidates) {
	if (candidates.empty()) {
		return { true, "" };
	}

	std::unordered_map<std::string, const RenameCandidate*> candidates_by_match_key;
	for (const RenameCandidate& candidate : candidates) {
		candidates_by_match_key[candidate.match_key] = &candidate;
	}

	// Every script location, scripts\ included: a kept script may live only there.
	for (const std::string_view script_name : map_script_file_names) {
		const fs::path script_path = temp_dir / fs::path(script_name);
		if (!fs::exists(script_path)) {
			continue;
		}

		std::string text;
		{
			std::ifstream in(script_path, std::ios::binary);
			text.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
		}

		const std::vector<StringLiteralSpan> spans = find_string_literals(text, script_name.ends_with(".lua"));

		std::string rebuilt;
		rebuilt.reserve(text.size());
		size_t cursor = 0;
		bool changed = false;
		for (const StringLiteralSpan& span : spans) {
			const auto found = candidates_by_match_key.find(asset_match_key(unescape_script_string(span.raw_content)));
			if (found == candidates_by_match_key.end()) {
				continue;
			}

			rebuilt.append(text, cursor, span.start - cursor);
			rebuilt += '"';
			rebuilt += escape_script_string(found->second->new_relative_path.string());
			rebuilt += '"';
			cursor = span.end;
			changed = true;
		}
		rebuilt.append(text, cursor, text.size() - cursor);

		if (changed) {
			std::ofstream out(script_path, std::ios::binary | std::ios::trunc);
			out.write(rebuilt.data(), static_cast<std::streamsize>(rebuilt.size()));
		}
	}

	return { true, "" };
}

/// Replaces every trigger-string-reference literal in war3map.j/war3map.lua (whichever are
/// present under temp_dir) with the resolved, escaped text from war3map.wts, then inlines any
/// TRIGSTR references in war3map.w3i's own metadata fields (map name / loading screen text), then
/// deletes war3map.wts. Fails the whole step - callers should abort the export rather than ship a
/// partially-resolved script - if any matched reference has no corresponding entry in the wts
/// table, since silently leaving a raw "TRIGSTR_007" literal behind means that text is gone
/// forever once war3map.wts is deleted.
///
/// Scope note: this covers the script and war3map.w3i's own fields. Object data fields (unit/item/
/// ability tooltips etc.) can independently store a TRIGSTR reference too, but patching those would
/// require loading the full SLK/meta tables this pipeline's external-source path deliberately
/// avoids touching. If a map stores long custom object-data text this way, that field will show
/// raw "TRIGSTR_XXX" text in-game after stripping - a disclosed, known limitation, not a bug.
SyncSaveResult strip_trigger_strings_step(const fs::path& temp_dir) {
	const fs::path wts_path = temp_dir / "war3map.wts";
	if (!fs::exists(wts_path)) {
		return { true, "" };
	}

	const std::unordered_map<std::string, std::string> trigger_string_table = parse_trigger_strings_file(wts_path);

	// Every script location, scripts\ included: war3map.wts is deleted below, so a script left unresolved would lose its text.
	for (const std::string_view script_name : map_script_file_names) {
		const fs::path script_path = temp_dir / fs::path(script_name);
		if (!fs::exists(script_path)) {
			continue;
		}

		std::string text;
		{
			std::ifstream in(script_path, std::ios::binary);
			text.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
		}

		const std::vector<StringLiteralSpan> spans = find_string_literals(text, script_name.ends_with(".lua"));

		std::string rebuilt;
		rebuilt.reserve(text.size());
		size_t cursor = 0;
		for (const StringLiteralSpan& span : spans) {
			const std::optional<std::string> key = trigstr_key_from_literal(span.raw_content);
			if (!key) {
				continue;
			}

			const auto found = trigger_string_table.find(*key);
			if (found == trigger_string_table.end()) {
				return { false, std::format("'{}' references {} which has no entry in war3map.wts - aborting rather than shipping a script with an unresolved reference.", script_name, *key) };
			}

			rebuilt.append(text, cursor, span.start - cursor);
			rebuilt += '"';
			rebuilt += escape_script_string(found->second);
			rebuilt += '"';
			cursor = span.end;
		}
		rebuilt.append(text, cursor, text.size() - cursor);

		std::ofstream out(script_path, std::ios::binary | std::ios::trunc);
		out.write(rebuilt.data(), static_cast<std::streamsize>(rebuilt.size()));
	}

	const SyncSaveResult info_result = inline_map_info_trigger_strings(temp_dir, trigger_string_table);
	if (!info_result.success) {
		return info_result;
	}

	std::error_code ec;
	fs::remove(wts_path, ec);
	return { true, "" };
}

/// Packs temp_dir into a protected MPQ at output_path. Operates only on plain files under
/// temp_dir/output_path - never touches map/hierarchy - so it is safe to run on a background
/// thread once run_sync_save_and_restore() has returned. Mirrors HiveWE::export_mpq()'s raw
/// StormLib usage; the MPQ wrapper in mpq.ixx has no archive-creation support.
/// Runs the full Asset Path Obfuscation pipeline: enumerate rename candidates, rewrite every known
/// reference kind (object data, war3map.w3i, MDX-internal paths, .toc file listings, .fdf UI-template
/// files, war3mapSkin.txt's CustomSkin overrides, script literals), verify nothing was missed, then
/// physically rename the files - strictly in that order, aborting immediately (and renaming nothing)
/// if any step fails, since a partially-applied rename is worse than none at all.
/// Runs before strip_trigger_strings_step() in the pipeline below: both steps can touch
/// war3map.j/war3map.lua, and this one should see (and rewrite paths within) the script before the
/// TRIGSTR pass makes its own final pass over the same files.
/// Everything below runs on run_async_pack()'s background QThread (see MapProtector::on_export_clicked()).
/// An exception that escapes a QThread's entry point is unrecoverable - Qt/the C++ runtime calls
/// std::terminate() and the whole application crashes, not just this export. try/catch here is a
/// deliberate outer safety net around the entire pipeline, not just the one call site found and
/// fixed this session (shadow_map_to_slk() in modification_tables.ixx could throw std::out_of_range
/// for a real map's object data - fixed at the source too, see that function's own comment) - object
/// data, SLK/MDX parsing, and file I/O all have other paths that can throw on data this pipeline
/// hasn't been exercised against yet, and any one of them crashing the whole editor instead of
/// failing this one export gracefully is categorically worse than the export simply not succeeding.
export AssetObfuscationResult run_asset_obfuscation(const fs::path& temp_dir) {
	try {
		// The rewrites below are not verified against 3.0 maps. Only the version is read, so a map lacking
		// required files is not newly refused here the way a full preflight would refuse it.
		{
			std::uint32_t w3i_version = 0;
			std::ifstream w3i(temp_dir / "war3map.w3i", std::ios::binary);
			if (w3i.read(reinterpret_cast<char*>(&w3i_version), sizeof(w3i_version)) && w3i_version >= 39) {
				return { false, std::format("Asset Path Obfuscation does not support war3map.w3i version {} yet.", w3i_version) };
			}
		}

		static const Imports imports;
		const std::vector<RenameCandidate> candidates = enumerate_rename_candidates(
			temp_dir, imports.blacklist, [](const fs::path& path) { return hierarchy.game_file_exists(path); }
		);
		if (candidates.empty()) {
			return { true, "" };
		}

		// Sequential, short-circuiting on the first failure - deliberately not a loop over a
		// pre-built list of results, which would evaluate every step regardless of an earlier one
		// failing.
		if (const AssetObfuscationResult step = rewrite_object_data_references(temp_dir, candidates); !step.success) {
			return step;
		}
		if (const AssetObfuscationResult step = rewrite_map_info_references(temp_dir, candidates); !step.success) {
			return step;
		}
		if (const AssetObfuscationResult step = rewrite_mdx_references(temp_dir, candidates); !step.success) {
			return step;
		}
		if (const AssetObfuscationResult step = rewrite_toc_references(temp_dir, candidates); !step.success) {
			return step;
		}
		if (const AssetObfuscationResult step = rewrite_fdf_references(temp_dir, candidates); !step.success) {
			return step;
		}
		if (const AssetObfuscationResult step = rewrite_war3mapskin_references(temp_dir, candidates); !step.success) {
			return step;
		}
		if (const AssetObfuscationResult step = rewrite_script_asset_references(temp_dir, candidates); !step.success) {
			return step;
		}
		if (const AssetObfuscationResult step = verify_no_dangling_text_references(temp_dir, candidates); !step.success) {
			return step;
		}

		return apply_renames(temp_dir, candidates);
	} catch (const std::exception& e) {
		return { false, std::string("Asset Path Obfuscation failed unexpectedly: ") + e.what() };
	}
}

export PackResult run_async_pack(const fs::path& temp_dir, const fs::path& output_path, const ProtectionOptions& options) {
	// The rewrite steps below edit war3map.lua as text; their output is parsed again just before packing.
	const std::vector<LuaScriptParse> scripts_before = parse_lua_scripts(temp_dir);

	if (options.obfuscate_asset_paths) {
		const AssetObfuscationResult obfuscation_result = run_asset_obfuscation(temp_dir);
		if (!obfuscation_result.success) {
			return { false, obfuscation_result.error };
		}
	}

	if (options.remove_gui_triggers) {
		std::error_code ec;
		fs::remove(temp_dir / "war3map.wtg", ec);
	}

	if (options.strip_trigger_strings) {
		const SyncSaveResult strip_result = strip_trigger_strings_step(temp_dir);
		if (!strip_result.success) {
			return { false, strip_result.error };
		}
	}

	const PackResult script_check = judge_rewritten_lua_scripts(scripts_before, parse_lua_scripts(temp_dir));
	if (!script_check.success) {
		return script_check;
	}

	if (options.inject_junk_files && options.junk_file_count > 0) {
		inject_junk_files(temp_dir, options.junk_file_count);
	}

	std::error_code remove_ec;
	fs::remove(output_path, remove_ec);

	std::error_code dir_ec;
	fs::create_directories(output_path.parent_path(), dir_ec);

	const uint64_t file_count = std::distance(fs::recursive_directory_iterator{ temp_dir }, {});

	// SFileCreateArchive always writes a (listfile) whatever MPQ_CREATE_LISTFILE says (StormLib 9.30,
	// SFileCreateArchive.cpp), so the create info is filled here with the values SFileCreateArchive uses
	// for a version 1 archive, and dwFileFlags1 = 0 is what actually leaves the listfile out.
	SFILE_CREATE_MPQ create_info {};
	create_info.cbSize = sizeof(SFILE_CREATE_MPQ);
	create_info.dwMpqVersion = MPQ_FORMAT_VERSION_1;
	create_info.dwStreamFlags = STREAM_PROVIDER_FLAT | BASE_PROVIDER_FILE;
	create_info.dwFileFlags1 = options.remove_listfile ? 0 : MPQ_FILE_DEFAULT_INTERNAL;
	create_info.dwFileFlags2 = options.remove_attributes ? 0 : MPQ_FILE_DEFAULT_INTERNAL;
	create_info.dwFileFlags3 = 0;
	create_info.dwAttrFlags = options.remove_attributes ? 0 : (MPQ_ATTRIBUTE_CRC32 | MPQ_ATTRIBUTE_FILETIME | MPQ_ATTRIBUTE_MD5);
	create_info.dwSectorSize = 0x1000;
	create_info.dwRawChunkSize = 0;
	create_info.dwMaxFileCount = static_cast<DWORD>(file_count);

	HANDLE handle;
	if (!SFileCreateArchive2(output_path.c_str(), &create_info, &handle)) {
		return { false, std::format("There was an error creating the protected archive (error code {}).", GetLastError()) };
	}

	const unsigned long file_flags = static_cast<unsigned long>(MPQ_FILE_COMPRESS)
		| (options.encrypt_files ? static_cast<unsigned long>(MPQ_FILE_ENCRYPTED) : 0ul);

	for (const auto& entry : fs::recursive_directory_iterator(temp_dir)) {
		if (entry.is_regular_file()) {
			if (is_stormlib_fabricated_name(entry.path().filename().string()) || is_map_write_temp_file(entry.path())) {
				continue;
			}
			// MPQ internal files left in the map folder are StormLib's to write (or to leave out), never ours.
			std::wstring filename = entry.path().filename().wstring();
			std::ranges::transform(filename, filename.begin(), [](const wchar_t c) { return std::towlower(c); });
			if (filename == L"(listfile)" || filename == L"(attributes)" || filename == L"(signature)") {
				continue;
			}
			if (!SFileAddFileEx(handle, entry.path().c_str(), entry.path().lexically_relative(temp_dir).string().c_str(), file_flags, MPQ_COMPRESSION_ZLIB, MPQ_COMPRESSION_NEXT_SAME)) {
				const DWORD add_file_error = GetLastError();
				SFileCloseArchive(handle);
				return { false, std::format("There was an error adding '{}' to the protected archive (error code {}).", entry.path().filename().string(), add_file_error) };
			}
		}
	}

	if (!SFileCompactArchive(handle, nullptr, false)) {
		const DWORD compact_error = GetLastError();
		SFileCloseArchive(handle);
		return { false, std::format("There was an error compacting the protected archive (error code {}).", compact_error) };
	}
	if (!SFileCloseArchive(handle)) {
		return { false, std::format("There was an error writing the protected archive (error code {}).", GetLastError()) };
	}

	return { true, "", script_check.warning };
}
