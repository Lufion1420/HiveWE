module;

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <nlohmann/json.hpp>

export module WmProtectClient;

import std;
import TestLaunch;
import VscodeProject;
import WmProtected;

namespace fs = std::filesystem;

/// What HiveWE knows about calling `wmprotect`, the program that writes protected WarMash files (WarMash docs/formats/protection.md,
/// "Packer wmprotect"), without Qt and without starting a process. The only command line argument HiveWE ever passes is
/// `--stdin-args`: the argument list goes to stdin as one JSON line, the passwords follow it as lines of their own. Nothing here takes a
/// password into an argument list, a message or a log.

namespace wmprotect_detail {
	bool is_letter(const wchar_t c) {
		return (c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z');
	}

	bool equal_ignoring_case(const std::wstring_view a, const std::wstring_view b) {
		return a.size() == b.size()
			&& CompareStringOrdinal(a.data(), static_cast<int>(a.size()), b.data(), static_cast<int>(b.size()), TRUE) == CSTR_EQUAL;
	}

	bool is_high_surrogate(const wchar_t c) {
		return c >= 0xD800 && c <= 0xDBFF;
	}

	bool is_low_surrogate(const wchar_t c) {
		return c >= 0xDC00 && c <= 0xDFFF;
	}

	void append_utf8(std::string& out, const char32_t c) {
		if (c < 0x80) {
			out += static_cast<char>(c);
		} else if (c < 0x800) {
			out += static_cast<char>(0xC0 | (c >> 6));
			out += static_cast<char>(0x80 | (c & 0x3F));
		} else if (c < 0x10000) {
			out += static_cast<char>(0xE0 | (c >> 12));
			out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
			out += static_cast<char>(0x80 | (c & 0x3F));
		} else {
			out += static_cast<char>(0xF0 | (c >> 18));
			out += static_cast<char>(0x80 | ((c >> 12) & 0x3F));
			out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
			out += static_cast<char>(0x80 | (c & 0x3F));
		}
	}

	/// Cuts a stream into lines. A line keeps at most its last `max` bytes, so memory does not grow with the output.
	class Lines {
	  public:
		explicit Lines(const std::size_t max): max(max) {}

		/// Calls `on_line(line, cut)` for every line that ended in this chunk, without its LF and the CRs before it.
		void feed(std::string_view chunk, const auto& on_line) {
			while (!chunk.empty()) {
				const std::size_t end = chunk.find('\n');
				append(chunk.substr(0, end));
				if (end == std::string_view::npos) {
					return;
				}
				finish(on_line);
				chunk.remove_prefix(end + 1);
			}
		}

		/// Hands out what is left, also an empty line.
		void finish(const auto& on_line) {
			while (buffer.ends_with('\r')) {
				buffer.pop_back();
			}
			on_line(std::string_view(buffer), cut);
			buffer.clear();
			cut = false;
		}

		bool pending() const {
			return !buffer.empty();
		}

	  private:
		void append(std::string_view part) {
			if (part.size() > max) {
				part.remove_prefix(part.size() - max);
				cut = true;
			}
			if (buffer.size() + part.size() > max) {
				buffer.erase(0, buffer.size() + part.size() - max);
				cut = true;
			}
			buffer.append(part);
		}

		std::size_t max;
		std::string buffer;
		bool cut = false;
	};

	/// A scalar member of the root object of a packer's JSON answer. Objects and lists are only noted.
	struct Nested {};
	using JsonValue = std::variant<std::nullptr_t, bool, std::uint64_t, std::int64_t, double, std::string, Nested>;

	struct FlatObjectReader final : nlohmann::json_sax<nlohmann::json> {
		static constexpr int max_depth = 32;

		int depth = 0;
		bool root_is_object = false;
		std::string name;
		std::map<std::string, JsonValue> members;

		bool value(JsonValue value) {
			if (depth != 1 || !root_is_object) {
				return depth != 0;
			}
			// Of a repeated name it is unclear which value counts.
			return members.emplace(name, std::move(value)).second;
		}
		bool open(const bool object) {
			if (depth == 0) {
				root_is_object = object;
			} else if (!value(Nested {})) {
				return false;
			}
			return ++depth <= max_depth;
		}
		bool close() {
			--depth;
			return true;
		}

		bool null() override {
			return value(nullptr);
		}
		bool boolean(const bool flag) override {
			return value(flag);
		}
		bool number_integer(const number_integer_t number) override {
			return value(static_cast<std::int64_t>(number));
		}
		bool number_unsigned(const number_unsigned_t number) override {
			return value(static_cast<std::uint64_t>(number));
		}
		bool number_float(const number_float_t number, const string_t&) override {
			return value(static_cast<double>(number));
		}
		bool string(string_t& text) override {
			return value(std::move(text));
		}
		bool binary(binary_t&) override {
			return false;
		}
		bool start_object(std::size_t) override {
			return open(true);
		}
		bool key(string_t& text) override {
			if (depth == 1) {
				name = std::move(text);
			}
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

	constexpr std::size_t max_json_bytes = 64 * 1024;

	/// The members of a text that is exactly one JSON object, UTF-8 without a byte order mark.
	std::optional<std::map<std::string, JsonValue>> read_object(const std::string_view text, const std::size_t max_bytes = max_json_bytes) {
		// The library skips a byte order mark and takes a NUL byte for the end of the text.
		if (text.size() > max_bytes || text.starts_with("\xEF\xBB\xBF") || text.contains('\0')) {
			return std::nullopt;
		}
		try {
			FlatObjectReader reader;
			if (!nlohmann::json::sax_parse(text.begin(), text.end(), &reader) || !reader.root_is_object) {
				return std::nullopt;
			}
			return std::move(reader.members);
		} catch (const std::exception&) {
			return std::nullopt;
		}
	}

	/// A name Windows takes as written: no stream, no trailing dot or space (Windows drops them), no NUL.
	bool is_plain_segment(const std::wstring_view segment) {
		return segment == L"." || segment == L".."
			|| (!segment.contains(L':') && !segment.contains(L'\0') && !segment.ends_with(L'.') && !segment.ends_with(L' '));
	}

	std::wstring without_trailing_dots(std::wstring_view segment) {
		while (!segment.empty() && (segment.back() == L'.' || segment.back() == L' ')) {
			segment.remove_suffix(1);
		}
		return std::wstring(segment);
	}

	/// The full path with links of its existing part resolved, in one form to compare by name. Empty when that cannot be found out.
	std::optional<std::wstring> canonical_name(const fs::path& path) {
		if (path.empty()) {
			return std::nullopt;
		}
		std::error_code ec;
		const fs::path full = fs::absolute(path, ec);
		if (ec) {
			return std::nullopt;
		}
		const fs::path resolved = fs::weakly_canonical(full.lexically_normal(), ec);
		if (ec) {
			return std::nullopt;
		}
		std::wstring name = resolved.native();
		std::ranges::replace(name, L'/', L'\\');
		std::wstring result;
		bool first = true;
		for (const auto part : std::views::split(std::wstring_view(name), L'\\')) {
			if (!first) {
				result += L'\\';
			}
			first = false;
			result += without_trailing_dots(std::wstring_view(part.begin(), part.end()));
		}
		while (result.ends_with(L'\\')) {
			result.pop_back();
		}
		return result;
	}

	std::wstring ascii_lower(std::wstring text) {
		for (wchar_t& c : text) {
			if (c >= L'A' && c <= L'Z') {
				c = static_cast<wchar_t>(c - L'A' + L'a');
			}
		}
		return text;
	}

	struct CodeText {
		std::string_view code;
		std::wstring_view text;
	};

	constexpr std::wstring_view call_refused = L"wmprotect did not accept the request from HiveWE.";
	constexpr std::wstring_view not_a_map_project = L"The project file is not for a map. HiveWE builds maps only.";
	constexpr std::wstring_view damaged = L"This protected file is damaged.";
	constexpr std::wstring_view changed = L"This file was changed after it was signed, or it is damaged.";
	constexpr std::wstring_view newer = L"This file was made for a newer version of WarMash or wmprotect.";
	constexpr std::wstring_view password_not_taken = L"wmprotect did not get a usable password.";

	// Exit codes 1 to 4 and 6.
	constexpr auto packer_codes = std::to_array<CodeText>({
		{ "usage", call_refused },
		{ "unsafe_argument", call_refused },
		{ "bad_stdin_args", call_refused },
		{ "stdin_bom", call_refused },
		{ "kind_mismatch", not_a_map_project },
		{ "unsupported_kind", not_a_map_project },
		{ "input_missing", L"A file or folder wmprotect needs is missing." },
		{ "input_link", L"The folder to pack holds a link or junction, which cannot be packed." },
		{ "input_unreadable", L"wmprotect could not read one of the files." },
		{ "input_changed", L"A file changed while it was being packed. Build again." },
		{ "bad_name", L"A file name in the map cannot be packed." },
		{ "duplicate_name", L"Two files in the map differ only in upper and lower case." },
		{ "limit", L"The map holds too much to be packed: a file or the number of files is over the limit." },
		{ "key_in_input", L"The developer key file or the backup is inside the folder to pack." },
		{ "output_in_input", L"The output is inside the folder to pack." },
		{ "bad_display_name", L"The display name cannot be used." },
		{ "bad_key_file", L"The developer key file is missing, damaged or not a developer key." },
		{ "wrong_password", L"The key password is wrong." },
		{ "no_release_key", L"This wmprotect has no release engine key yet. Build with the test key." },
		{ "password_eof", password_not_taken },
		{ "password_empty", L"A password is empty." },
		{ "password_mismatch", L"The two passwords differ." },
		{ "password_encoding", L"A password is too long or holds characters that cannot be used." },
		{ "output_exists", L"The file already exists. Choose another name." },
		{ "output_not_empty", L"The folder is not empty. Choose an empty or new folder." },
		{ "output_failed", L"wmprotect could not write the output." },
		{ "target_not_replaced", L"The backup was written, but the map file was not replaced because it is in use." },
		{ "internal", L"wmprotect ran into an internal error." },
	});

	// Exit code 5: the codes of the file reader. Some names are also used by exit code 2 with another meaning.
	constexpr auto reader_codes = std::to_array<CodeText>({
		{ "not_protected", L"This is not a protected WarMash file." },
		{ "short_file", L"This file is not a complete protected WarMash file." },
		{ "bad_magic", L"This file is not a protected WarMash file." },
		{ "bad_major", newer },
		{ "encrypted", newer },
		{ "unknown_flag", newer },
		{ "unknown_scheme", newer },
		{ "bad_scheme_major", newer },
		{ "unknown_kind", newer },
		{ "unknown_key_source", newer },
		{ "unknown_engine_key", newer },
		{ "unknown_signature_alg", newer },
		{ "unknown_version", newer },
		{ "unknown_format", newer },
		{ "unknown_compression", newer },
		{ "wrong_kind", L"This is a different kind of protected file than this action needs." },
		{ "wrong_key_source", damaged },
		{ "needs_server_key", L"This file needs a server key, which cannot be used here." },
		{ "test_key", L"This file was built with the test key." },
		{ "bad_header_size", damaged },
		{ "size_mismatch", damaged },
		{ "bad_segment_size", damaged },
		{ "bad_layout", damaged },
		{ "bad_kdf", damaged },
		{ "bad_signature_block", damaged },
		{ "too_many_entries", damaged },
		{ "bad_record_size", damaged },
		{ "tables_out_of_file", damaged },
		{ "raw_too_large", damaged },
		{ "data_out_of_range", damaged },
		{ "misaligned_offset", damaged },
		{ "stored_raw_mismatch", damaged },
		{ "bad_name", damaged },
		{ "duplicate_name", damaged },
		{ "required_unusable", damaged },
		{ "format_extension", damaged },
		{ "name_form", damaged },
		{ "skipped", damaged },
		{ "bad_signature", changed },
		{ "key_unwrap_failed", changed },
		{ "index_auth_failed", changed },
		{ "auth_failed", changed },
		{ "hash_mismatch", changed },
		{ "bad_zlib", changed },
		{ "raw_size_mismatch", changed },
		{ "io_error", L"The file could not be read." },
	});
}

export namespace wmprotect {
	inline constexpr std::uint64_t supported_interface = 1;
	/// The only argument on the command line of the packer.
	inline constexpr std::wstring_view stdin_args_option = L"--stdin-args";

	// --- Argument lists -----------------------------------------------------------------------------------------------------------------

	enum class Command { version, pack, inspect, restore, keygen, fingerprint, project_init, verify };

	enum class EngineKey { release, test };

	struct PackRequest {
		fs::path staging_folder;
		fs::path target;
		fs::path key_file;
		fs::path project_file;
		/// The source backup, when one is to be written.
		std::optional<fs::path> backup;
		EngineKey engine_key = EngineKey::release;
	};

	std::vector<std::wstring> version_arguments() {
		return { L"--version", L"--json" };
	}

	std::vector<std::wstring> pack_arguments(const PackRequest& request) {
		std::vector<std::wstring> arguments {
			L"pack",
			request.staging_folder.wstring(),
			request.target.wstring(),
			L"--key",
			request.key_file.wstring(),
			L"--project",
			request.project_file.wstring(),
			// A project file of another kind then fails instead of building that kind.
			L"--kind",
			L"map",
			L"--engine-key",
			request.engine_key == EngineKey::test ? L"test" : L"release",
		};
		if (request.backup) {
			arguments.emplace_back(L"--backup");
			arguments.push_back(request.backup->wstring());
		}
		return arguments;
	}

	std::vector<std::wstring> inspect_arguments(const fs::path& file) {
		return { L"inspect", file.wstring(), L"--json" };
	}

	std::vector<std::wstring> restore_arguments(const fs::path& backup, const fs::path& folder) {
		return { L"restore", backup.wstring(), folder.wstring() };
	}

	std::vector<std::wstring> keygen_arguments(const fs::path& key_file, const std::wstring_view display_name) {
		std::vector<std::wstring> arguments { L"keygen", L"--out", key_file.wstring() };
		if (!display_name.empty()) {
			arguments.emplace_back(L"--name");
			arguments.emplace_back(display_name);
		}
		return arguments;
	}

	std::vector<std::wstring> fingerprint_arguments(const fs::path& key_file) {
		return { L"fingerprint", key_file.wstring() };
	}

	std::vector<std::wstring> project_init_arguments(const fs::path& project_file) {
		return { L"project-init", project_file.wstring(), L"--kind", L"map" };
	}

	std::vector<std::wstring> verify_arguments(const fs::path& file) {
		return { L"verify", file.wstring() };
	}

	// --- stdin --------------------------------------------------------------------------------------------------------------------------

	/// The packer's limit for the first line, without the line end.
	inline constexpr std::size_t max_argument_line_bytes = 1024 * 1024;

	enum class ArgumentProblem { lone_surrogate, nul_character, too_long };

	/// The first stdin line: the argument list as a JSON array of strings, UTF-8, without the LF that ends it.
	std::expected<std::string, ArgumentProblem> argument_line(const std::span<const std::wstring> arguments) {
		namespace detail = wmprotect_detail;
		std::string line = "[";
		for (std::size_t i = 0; i < arguments.size(); ++i) {
			if (i != 0) {
				line += ',';
			}
			line += '"';
			const std::wstring_view argument = arguments[i];
			for (std::size_t at = 0; at < argument.size(); ++at) {
				const wchar_t c = argument[at];
				if (c == L'\0') {
					return std::unexpected(ArgumentProblem::nul_character);
				}
				if (c == L'"' || c == L'\\') {
					line += '\\';
					line += static_cast<char>(c);
				} else if (c < 0x20) {
					line += std::format("\\u{:04x}", static_cast<unsigned>(c));
				} else if (detail::is_high_surrogate(c) && at + 1 < argument.size() && detail::is_low_surrogate(argument[at + 1])) {
					detail::append_utf8(line, 0x10000 + ((c - 0xD800) << 10) + (argument[++at] - 0xDC00));
				} else if (detail::is_high_surrogate(c) || detail::is_low_surrogate(c)) {
					return std::unexpected(ArgumentProblem::lone_surrogate);
				} else {
					detail::append_utf8(line, c);
				}
				if (line.size() > max_argument_line_bytes) {
					return std::unexpected(ArgumentProblem::too_long);
				}
			}
			line += '"';
		}
		line += ']';
		if (line.size() > max_argument_line_bytes) {
			return std::unexpected(ArgumentProblem::too_long);
		}
		return line;
	}

	/// The packer's limit for a password line, in UTF-8 bytes.
	inline constexpr std::size_t max_password_bytes = 1024;

	enum class PasswordProblem { empty, line_break_or_nul, lone_surrogate, too_long };

	/// What keeps a password from being sent as a stdin line. Makes no copy of it.
	std::optional<PasswordProblem> check_password(const std::wstring_view password) {
		namespace detail = wmprotect_detail;
		if (password.empty()) {
			return PasswordProblem::empty;
		}
		std::size_t bytes = 0;
		for (std::size_t at = 0; at < password.size(); ++at) {
			const wchar_t c = password[at];
			if (c == L'\0' || c == L'\r' || c == L'\n') {
				return PasswordProblem::line_break_or_nul;
			}
			if (detail::is_high_surrogate(c) && at + 1 < password.size() && detail::is_low_surrogate(password[at + 1])) {
				++at;
				bytes += 4;
			} else if (detail::is_high_surrogate(c) || detail::is_low_surrogate(c)) {
				return PasswordProblem::lone_surrogate;
			} else {
				bytes += c < 0x80 ? 1 : c < 0x800 ? 2 : 3;
			}
		}
		return bytes > max_password_bytes ? std::optional(PasswordProblem::too_long) : std::nullopt;
	}

	// --- stdout and stderr --------------------------------------------------------------------------------------------------------------

	/// The packer writes UTF-8 whatever the code page is. Bytes that are not UTF-8 become U+FFFD.
	std::wstring from_utf8(const std::string_view text) {
		if (text.empty() || text.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
			return {};
		}
		const int size = static_cast<int>(text.size());
		std::wstring result(static_cast<std::size_t>(MultiByteToWideChar(CP_UTF8, 0, text.data(), size, nullptr, 0)), L'\0');
		MultiByteToWideChar(CP_UTF8, 0, text.data(), size, result.data(), static_cast<int>(result.size()));
		return result;
	}

	struct Progress {
		std::uint64_t done = 0;
		std::uint64_t total = 0;
	};

	/// The "progress <done> <total>" lines of `pack`. Other lines, impossible numbers and a step back are ignored. Progress at 100 % does
	/// not mean success: only the exit code does.
	class ProgressReader {
	  public:
		void feed(const std::string_view chunk) {
			lines.feed(chunk, [this](const std::string_view line, const bool cut) {
				if (!cut) {
					read(line);
				}
			});
		}

		const std::optional<Progress>& latest() const {
			return progress;
		}

	  private:
		void read(std::string_view line) {
			constexpr std::string_view prefix = "progress ";
			if (!line.starts_with(prefix)) {
				return;
			}
			line.remove_prefix(prefix.size());
			const char* const end = line.data() + line.size();
			Progress next;
			const auto done = std::from_chars(line.data(), end, next.done);
			if (done.ec != std::errc() || done.ptr == end || *done.ptr != ' ') {
				return;
			}
			const auto total = std::from_chars(done.ptr + 1, end, next.total);
			if (total.ec != std::errc() || total.ptr != end || next.done > next.total || (progress && next.done < progress->done)) {
				return;
			}
			progress = next;
		}

		wmprotect_detail::Lines lines { 128 };
		std::optional<Progress> progress;
	};

	/// A "warning <code>: <message>" or "error <code>: <message>" line.
	struct Message {
		std::string code;
		std::wstring text;
	};

	inline constexpr std::size_t max_warnings = 100;

	/// The stderr of a run: warnings, the error, and the end of everything else (the Java runtime may print too).
	class StderrReader {
	  public:
		void feed(const std::string_view chunk) {
			lines.feed(chunk, [this](const std::string_view line, const bool cut) { read(line, cut); });
		}

		/// Call once, when the stream ended: reads a last line that has no line end.
		void finish() {
			if (lines.pending()) {
				lines.finish([this](const std::string_view line, const bool cut) { read(line, cut); });
			}
		}

		/// Of several error lines the last counts.
		const std::optional<Message>& error() const {
			return last_error;
		}

		const std::vector<Message>& warnings() const {
			return found_warnings;
		}

		/// The last lines that are neither, for "Details". At most 8 KiB.
		std::wstring details() const {
			return from_utf8(tail.text());
		}

	  private:
		static std::optional<Message> parse(std::string_view line, const std::string_view prefix) {
			if (!line.starts_with(prefix)) {
				return std::nullopt;
			}
			line.remove_prefix(prefix.size());
			const std::size_t colon = line.find(": ");
			if (colon == std::string_view::npos || colon == 0 || colon > 64
				|| !std::ranges::all_of(line.substr(0, colon), [](const char c) { return (c >= 'a' && c <= 'z') || c == '_'; })) {
				return std::nullopt;
			}
			return Message { .code = std::string(line.substr(0, colon)), .text = from_utf8(line.substr(colon + 2)) };
		}

		void read(const std::string_view line, const bool cut) {
			if (!cut) {
				if (auto message = parse(line, "error ")) {
					if (last_error) {
						// Codes only: nothing the program printed goes into HiveWE's log.
						std::println("wmprotect printed more than one error line ({}, then {})", last_error->code, message->code);
					}
					last_error = std::move(message);
					return;
				}
				if (auto message = parse(line, "warning ")) {
					if (found_warnings.size() < max_warnings) {
						found_warnings.push_back(std::move(*message));
					}
					return;
				}
			}
			tail.append(line);
			tail.append("\n");
		}

		// A message can name a path of 32767 characters.
		wmprotect_detail::Lines lines { 128 * 1024 };
		std::optional<Message> last_error;
		std::vector<Message> found_warnings;
		test_launch::OutputTail tail;
	};

	// --- The end of a run ---------------------------------------------------------------------------------------------------------------

	enum class Outcome { success, did_not_start, stopped, failed };

	struct RunEnd {
		Outcome outcome = Outcome::success;
		/// What the user is told, without codes. Empty for success.
		std::wstring text;
	};

	/// `error_code` is the code of the "error" line, empty when there was none.
	RunEnd describe_end(const Command command, const int exit_code, const std::string_view error_code) {
		namespace detail = wmprotect_detail;
		if (exit_code == 0) {
			return {};
		}
		if (exit_code < 0 || exit_code > 6) {
			return { Outcome::stopped, L"wmprotect was stopped before it finished." };
		}
		// The Java runtime and the launcher use 1 when the packer never ran.
		if (exit_code == 1 && error_code.empty()) {
			return { Outcome::did_not_start, L"wmprotect did not start." };
		}

		if (command == Command::pack && error_code == "output_failed") {
			return { Outcome::failed, L"The map file is in use, for example by WarMash, or cannot be written. Close it and build again. "
									  L"Nothing was replaced." };
		}
		if (command == Command::restore && error_code == "wrong_password") {
			return { Outcome::failed, L"The backup password is wrong." };
		}
		if (command == Command::restore && exit_code == 5 && error_code == "wrong_kind") {
			return { Outcome::failed, L"Only a source backup can be restored." };
		}

		using Table = std::span<const detail::CodeText>;
		const Table table = exit_code == 5 ? Table(detail::reader_codes) : Table(detail::packer_codes);
		if (const auto found = std::ranges::find(table, error_code, &detail::CodeText::code); found != table.end()) {
			return { Outcome::failed, std::wstring(found->text) };
		}

		// A code HiveWE does not know, or none.
		constexpr std::array<std::wstring_view, 6> by_exit_code {
			detail::call_refused,
			L"wmprotect could not read the input.",
			L"wmprotect could not use the key or the password.",
			L"wmprotect could not write the output.",
			L"wmprotect refused the file.",
			L"wmprotect ran into an internal error.",
		};
		return { Outcome::failed, std::wstring(by_exit_code[static_cast<std::size_t>(exit_code - 1)]) };
	}

	// --- JSON answers -------------------------------------------------------------------------------------------------------------------

	struct Version {
		std::wstring packer_version;
	};

	enum class VersionProblem { not_wmprotect, too_old, too_new };

	struct VersionError {
		VersionProblem problem = VersionProblem::not_wmprotect;
		/// The interface number the program named, for too_old and too_new.
		std::uint64_t interface_number = 0;
	};

	/// The answer to `--version --json`. Only interface 1 is accepted: a higher number means an incompatible change.
	std::expected<Version, VersionError> parse_version(const std::string_view output) {
		const auto members = wmprotect_detail::read_object(output);
		if (!members) {
			return std::unexpected(VersionError {});
		}
		const auto version = members->find("packerVersion");
		const auto number = members->find("interface");
		if (version == members->end() || number == members->end()) {
			return std::unexpected(VersionError {});
		}
		const auto* text = std::get_if<std::string>(&version->second);
		const auto* interface_number = std::get_if<std::uint64_t>(&number->second);
		if (!text || text->size() > 64 || !interface_number) {
			return std::unexpected(VersionError {});
		}
		if (*interface_number != supported_interface) {
			const auto problem = *interface_number > supported_interface ? VersionProblem::too_new : VersionProblem::too_old;
			return std::unexpected(VersionError { problem, *interface_number });
		}
		return Version { from_utf8(*text) };
	}

	std::wstring version_error_text(const VersionError& error) {
		switch (error.problem) {
			case VersionProblem::too_new:
				return std::format(L"This wmprotect is newer than HiveWE supports (interface {}).", error.interface_number);
			case VersionProblem::too_old:
				return std::format(L"This wmprotect is older than HiveWE supports (interface {}).", error.interface_number);
			case VersionProblem::not_wmprotect:
				break;
		}
		return L"This file is not wmprotect.";
	}

	/// The answer to `inspect --json`. Texts are UTF-8. A field is empty when the check that validates it did not pass.
	struct Inspection {
		std::string packer_version;
		bool is_protected = false;
		bool signature_valid = false;
		std::optional<bool> test_key;
		std::optional<std::uint64_t> scheme_major;
		std::optional<std::uint64_t> scheme_minor;
		std::optional<std::uint64_t> file_size;
		std::optional<std::string> refusal;
		std::optional<std::string> kind;
		std::optional<std::string> key_source;
		std::optional<std::string> engine_key_id;
		std::optional<std::string> file_id;
		std::optional<std::string> project_id;
		std::optional<std::string> public_key;
		std::optional<std::string> fingerprint;
		std::optional<std::string> signer_name;
		std::optional<std::string> map_identity;
	};

	/// Empty for anything but one object of interface 1 whose known fields have their types.
	std::optional<Inspection> parse_inspect(const std::string_view output) {
		const auto members = wmprotect_detail::read_object(output);
		if (!members) {
			return std::nullopt;
		}
		bool well_typed = true;
		const auto read = [&]<typename T>(const char* name, std::optional<T>& field) {
			const auto member = members->find(name);
			if (member == members->end() || std::holds_alternative<std::nullptr_t>(member->second)) {
				return;
			}
			if (const T* value = std::get_if<T>(&member->second)) {
				field = *value;
			} else {
				well_typed = false;
			}
		};

		Inspection result;
		std::optional<std::uint64_t> interface_number;
		std::optional<std::string> packer_version;
		std::optional<bool> is_protected;
		std::optional<bool> signature_valid;
		read("interface", interface_number);
		read("packerVersion", packer_version);
		read("protected", is_protected);
		read("signatureValid", signature_valid);
		read("testKey", result.test_key);
		read("schemeMajor", result.scheme_major);
		read("schemeMinor", result.scheme_minor);
		read("fileSize", result.file_size);
		read("refusal", result.refusal);
		read("kind", result.kind);
		read("keySource", result.key_source);
		read("engineKeyId", result.engine_key_id);
		read("fileId", result.file_id);
		read("projectId", result.project_id);
		read("publicKey", result.public_key);
		read("fingerprint", result.fingerprint);
		read("signerName", result.signer_name);
		read("mapIdentity", result.map_identity);
		if (!well_typed || interface_number != supported_interface || !packer_version || !is_protected) {
			return std::nullopt;
		}
		result.packer_version = std::move(*packer_version);
		result.is_protected = *is_protected;
		result.signature_valid = signature_valid.value_or(false);
		return result;
	}

	// --- Developer key and project id ----------------------------------------------------------------------------------------------------

	/// The answer of `fingerprint` and `keygen`: 8 groups of 4 base32 characters joined by "-", with or without a line end. Empty for
	/// anything else.
	std::optional<std::wstring> parse_fingerprint(std::string_view output) {
		while (output.ends_with('\n') || output.ends_with('\r')) {
			output.remove_suffix(1);
		}
		if (output.size() != 39) {
			return std::nullopt;
		}
		for (std::size_t i = 0; i < output.size(); ++i) {
			const char c = output[i];
			if (i % 5 == 4 ? c != '-' : !((c >= 'A' && c <= 'Z') || (c >= '2' && c <= '7'))) {
				return std::nullopt;
			}
		}
		return std::wstring(output.begin(), output.end());
	}

	/// The most a project file may hold (spec "Project file").
	inline constexpr std::size_t max_project_file_bytes = 1024 * 1024;

	/// The project id of the text of a project file, in lower case, for display only: the packer is the validator.
	std::optional<std::wstring> parse_project_id(const std::string_view content) {
		const auto members = wmprotect_detail::read_object(content, max_project_file_bytes);
		if (!members) {
			return std::nullopt;
		}
		const auto format = members->find("format");
		const auto version = members->find("version");
		const auto id = members->find("projectId");
		if (format == members->end() || version == members->end() || id == members->end()) {
			return std::nullopt;
		}
		const auto* format_text = std::get_if<std::string>(&format->second);
		const auto* version_number = std::get_if<std::uint64_t>(&version->second);
		const auto* id_text = std::get_if<std::string>(&id->second);
		if (!format_text || *format_text != "wmproject" || !version_number || *version_number != 1 || !id_text || id_text->size() != 32) {
			return std::nullopt;
		}
		std::wstring result;
		for (const char c : *id_text) {
			if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'))) {
				return std::nullopt;
			}
			result += static_cast<wchar_t>(c >= 'A' && c <= 'F' ? c - 'A' + 'a' : c);
		}
		return result;
	}

	/// The packer's limit for a developer display name, in UTF-8 bytes.
	inline constexpr std::size_t max_display_name_bytes = 64;

	enum class NameProblem { too_long, bad_character };

	/// What keeps a developer display name from being used: more than 64 UTF-8 bytes, a control character, a bidirectional control or a
	/// lone surrogate (spec "Signature block"). An empty name is allowed.
	std::optional<NameProblem> check_display_name(const std::wstring_view name) {
		namespace detail = wmprotect_detail;
		std::size_t bytes = 0;
		for (std::size_t at = 0; at < name.size(); ++at) {
			const wchar_t c = name[at];
			if (c < 0x20 || (c >= 0x7F && c <= 0x9F) || (c >= 0x202A && c <= 0x202E) || (c >= 0x2066 && c <= 0x2069)) {
				return NameProblem::bad_character;
			}
			if (detail::is_high_surrogate(c) && at + 1 < name.size() && detail::is_low_surrogate(name[at + 1])) {
				++at;
				bytes += 4;
			} else if (detail::is_high_surrogate(c) || detail::is_low_surrogate(c)) {
				return NameProblem::bad_character;
			} else {
				bytes += c < 0x80 ? 1 : c < 0x800 ? 2 : 3;
			}
		}
		return bytes > max_display_name_bytes ? std::optional(NameProblem::too_long) : std::nullopt;
	}

	// --- Where the packer is ------------------------------------------------------------------------------------------------------------

	enum class PackerProblem { not_set, not_allowed, folder_semicolon, command_too_long, not_found };

	/// The launcher of the packaged packer starts itself again and again, without end, from a folder with ';' in its path.
	inline constexpr std::wstring_view folder_semicolon_text =
		L"wmprotect cannot run from a folder with a semicolon (;) in its path. Move or rename that folder.";

	/// What may be started as the packer, by name only: a file called wmprotect.exe, given with a drive letter. So never a .bat or .cmd
	/// file (Windows runs those through cmd.exe), no stream, no trailing dot or space and no network or device path, and no ';' anywhere.
	bool is_packer_path_allowed(const fs::path& packer) {
		const std::wstring_view path = packer.native();
		if (path.size() < 3 || !wmprotect_detail::is_letter(path[0]) || path[1] != L':' || (path[2] != L'\\' && path[2] != L'/')
			|| path.substr(2).contains(L':') || path.contains(L'\0') || path.contains(L'"') || path.contains(L';')) {
			return false;
		}
		const std::wstring_view name = path.substr(path.find_last_of(L"\\/") + 1);
		return wmprotect_detail::ascii_lower(std::wstring(name)) == L"wmprotect.exe";
	}

	/// The first thing that keeps `packer` from being started. Its version still has to be asked for. Nothing on disk is looked at for a
	/// path that is not allowed (a network path could block).
	std::optional<PackerProblem> check_packer(const fs::path& packer) {
		if (packer.empty()) {
			return PackerProblem::not_set;
		}
		const test_launch::Command command { .program = packer, .arguments = { std::wstring(stdin_args_option) }, .directory = {} };
		if (test_launch::command_line_length(command) >= test_launch::command_line_limit) {
			return PackerProblem::command_too_long;
		}
		if (packer.native().contains(L';')) {
			return PackerProblem::folder_semicolon;
		}
		if (!is_packer_path_allowed(packer)) {
			return PackerProblem::not_allowed;
		}
		if (test_launch::program_exists(packer)) {
			return std::nullopt;
		}
		// HiveWE has no long path support, so a file at 260 characters or more is seen only in the \\?\ form: say why it cannot be used.
		std::error_code ec;
		if (packer.native().size() >= MAX_PATH && fs::is_regular_file(fs::path(L"\\\\?\\" + fs::path(packer).make_preferred().native()), ec)) {
			return PackerProblem::command_too_long;
		}
		return PackerProblem::not_found;
	}

	/// The packer image built in a WarMash development folder, when it is there. One that cannot be run because of where it is counts as
	/// there, so that check_packer can say why.
	std::optional<fs::path> find_packer_in(const fs::path& warmash_folder) {
		if (warmash_folder.empty()) {
			return std::nullopt;
		}
		fs::path packer = warmash_folder / L"wmprotect" / L"build" / L"jpackage" / L"wmprotect" / L"wmprotect.exe";
		packer.make_preferred();
		const auto problem = check_packer(packer);
		// For ';' check_packer does not look at the disk; too long is only said of a file that is there.
		if (!problem || problem == PackerProblem::command_too_long
			|| (problem == PackerProblem::folder_semicolon && test_launch::program_exists(packer))) {
			return packer;
		}
		return std::nullopt;
	}

	// --- Paths --------------------------------------------------------------------------------------------------------------------------

	/// <name of the map folder>.wmproject.json next to the map folder, shared with the VS Code extension. Empty for a drive root.
	std::optional<fs::path> project_file_path(const fs::path& map_folder) {
		if (map_folder.empty()) {
			return std::nullopt;
		}
		const fs::path map = test_launch::map_argument(map_folder);
		if (!map.has_relative_path()) {
			return std::nullopt;
		}
		return map.parent_path() / (map.filename().wstring() + L".wmproject.json");
	}

	struct DefaultOutputs {
		fs::path target;
		fs::path backup;
	};

	/// Next to the map folder, named like it without ".w3x" or ".w3m". Empty for a drive root.
	std::optional<DefaultOutputs> default_outputs(const fs::path& map_folder) {
		if (map_folder.empty()) {
			return std::nullopt;
		}
		const fs::path map = test_launch::map_argument(map_folder);
		if (!map.has_relative_path()) {
			return std::nullopt;
		}
		std::wstring name = map.filename().wstring();
		const std::wstring lower = wmprotect_detail::ascii_lower(name);
		if (name.size() > 4 && (lower.ends_with(L".w3x") || lower.ends_with(L".w3m"))) {
			name.resize(name.size() - 4);
		}
		return DefaultOutputs { map.parent_path() / (name + L".wmmap"), map.parent_path() / (name + L".wmbak") };
	}

	/// A full path (drive letter or network share, no "\\?\" or "\\.\") whose names Windows takes as written.
	bool is_usable_path(const fs::path& path) {
		const std::wstring_view text = path.native();
		if (!path.is_absolute() || text.starts_with(L"\\\\?\\") || text.starts_with(L"\\\\.\\") || text.contains(L'\0')) {
			return false;
		}
		const std::wstring relative = path.relative_path().native();
		for (const auto part : std::views::split(std::wstring_view(relative), L'\\')) {
			for (const auto name : std::views::split(std::wstring_view(part.begin(), part.end()), L'/')) {
				if (!wmprotect_detail::is_plain_segment(std::wstring_view(name.begin(), name.end()))) {
					return false;
				}
			}
		}
		return true;
	}

	enum class Containment { outside, inside, unknown };

	/// Whether `path` is the folder or something in it, also by way of another case, "..", a junction or another name of the drive.
	Containment containment(const fs::path& folder, const fs::path& path) {
		namespace detail = wmprotect_detail;
		const auto outer = detail::canonical_name(folder);
		const auto inner = detail::canonical_name(path);
		if (!outer || !inner) {
			return Containment::unknown;
		}
		if (inner->size() >= outer->size() && detail::equal_ignoring_case(std::wstring_view(*inner).substr(0, outer->size()), *outer)
			&& (inner->size() == outer->size() || (*inner)[outer->size()] == L'\\')) {
			return Containment::inside;
		}
		std::error_code ec;
		for (fs::path ancestor = fs::absolute(path, ec).lexically_normal(); !ancestor.empty(); ancestor = ancestor.parent_path()) {
			if (fs::equivalent(ancestor, folder, ec)) {
				return Containment::inside;
			}
			if (ancestor == ancestor.parent_path()) {
				break;
			}
		}
		return Containment::outside;
	}

	/// Whether two paths name one file, existing or not. True when that cannot be found out.
	bool may_be_same_file(const fs::path& a, const fs::path& b) {
		namespace detail = wmprotect_detail;
		const auto first = detail::canonical_name(a);
		const auto second = detail::canonical_name(b);
		if (!first || !second || detail::equal_ignoring_case(*first, *second)) {
			return true;
		}
		std::error_code ec;
		if (fs::equivalent(a, b, ec)) {
			return true;
		}
		// Neither exists yet, but their folders are one.
		return detail::equal_ignoring_case(a.filename().native(), b.filename().native())
			&& fs::equivalent(a.parent_path(), b.parent_path(), ec);
	}

	struct BuildPaths {
		fs::path map_folder;
		fs::path target;
		std::optional<fs::path> backup;
		fs::path key_file;
		fs::path project_file;
	};

	enum class PathRole { target, backup, key_file, project_file };
	enum class PathProblem { not_usable, inside_map_folder, cannot_check, same_file, would_overwrite, cannot_read };

	struct PathError {
		PathRole path;
		PathProblem problem;
		/// For same_file.
		std::optional<PathRole> other;
	};

	/// The packer replaces whatever is at its output paths, so only nothing or an earlier protected file may be there: nullopt then. A
	/// folder or a file that cannot be read stays (would_overwrite, cannot_read).
	std::optional<PathProblem> replace_problem(const fs::path& output) {
		std::error_code ec;
		const fs::file_status status = fs::status(output, ec);
		if (status.type() == fs::file_type::not_found) {
			return std::nullopt;
		}
		if (status.type() == fs::file_type::none) {
			return PathProblem::cannot_read;
		}
		if (!fs::is_regular_file(status)) {
			return PathProblem::would_overwrite;
		}
		const auto sniff = sniff_protected(output);
		if (!sniff) {
			return PathProblem::cannot_read;
		}
		return sniff->is_protected ? std::nullopt : std::optional(PathProblem::would_overwrite);
	}

	/// The first path of a build that cannot be used.
	std::optional<PathError> check_build_paths(const BuildPaths& paths) {
		std::vector<std::pair<PathRole, const fs::path*>> checked { { PathRole::target, &paths.target } };
		if (paths.backup) {
			checked.emplace_back(PathRole::backup, &*paths.backup);
		}
		checked.emplace_back(PathRole::key_file, &paths.key_file);

		for (const auto& [role, path] : checked) {
			if (!is_usable_path(*path)) {
				return PathError { role, PathProblem::not_usable, std::nullopt };
			}
			const Containment where = containment(paths.map_folder, *path);
			if (where != Containment::outside) {
				const auto problem = where == Containment::inside ? PathProblem::inside_map_folder : PathProblem::cannot_check;
				return PathError { role, problem, std::nullopt };
			}
		}
		checked.emplace_back(PathRole::project_file, &paths.project_file);
		for (std::size_t i = 0; i < checked.size(); ++i) {
			for (std::size_t j = i + 1; j < checked.size(); ++j) {
				if (may_be_same_file(*checked[i].second, *checked[j].second)) {
					return PathError { checked[i].first, PathProblem::same_file, checked[j].first };
				}
			}
		}
		// Last, so that an output naming the key or project file is reported as that.
		if (const auto problem = replace_problem(paths.target)) {
			return PathError { PathRole::target, *problem, std::nullopt };
		}
		if (paths.backup) {
			if (const auto problem = replace_problem(*paths.backup)) {
				return PathError { PathRole::backup, *problem, std::nullopt };
			}
		}
		return std::nullopt;
	}

	// --- What gets packed ---------------------------------------------------------------------------------------------------------------

	struct StagingPlan {
		/// The files to copy into the staging folder.
		std::vector<fs::path> files;
		/// Keys, backups and protected files: while there is one, nothing may be built.
		std::vector<fs::path> blocking;
	};

	/// Sorts a listing of the files of a map folder (paths relative to it). Left out: files and folders at the top whose name starts with
	/// a dot (.git, .vscode) and HiveWE's temporary files. A key, backup or protected file blocks wherever it is.
	StagingPlan plan_staging(const std::span<const fs::path> relative_files) {
		StagingPlan plan;
		for (const fs::path& file : relative_files) {
			const std::wstring name =
				wmprotect_detail::ascii_lower(wmprotect_detail::without_trailing_dots(file.filename().native()));
			if (name.ends_with(L".wmdevkey") || name.ends_with(L".wmbak") || name.ends_with(L".wmmap")) {
				plan.blocking.push_back(file);
				continue;
			}
			const fs::path normal = file.lexically_normal();
			// HiveWE's temporary files (map_write_temp_suffix of Hierarchy), here in any case.
			if (normal.empty() || normal.begin()->native().starts_with(L'.') || name.ends_with(L".hivewe-tmp")) {
				continue;
			}
			plan.files.push_back(file);
		}
		return plan;
	}

	// --- Which maps can be built --------------------------------------------------------------------------------------------------------

	enum class MapProblem { not_saved, startup_map, vscode_project };

	/// `startup_map` is the bundled map HiveWE starts with. A map of a VS Code (warcraft.json) project is refused, also when its project
	/// file cannot be read: the extension builds that project's script, so the one in the map folder may be stale.
	std::optional<MapProblem> find_map_problem(const fs::path& map_folder, const fs::path& startup_map) {
		std::error_code ec;
		if (map_folder.empty() || !fs::is_directory(map_folder, ec)) {
			return MapProblem::not_saved;
		}
		if (fs::equivalent(map_folder, startup_map, ec)) {
			return MapProblem::startup_map;
		}
		if (!std::holds_alternative<vscode_project::NoProject>(vscode_project::find_project(map_folder))) {
			return MapProblem::vscode_project;
		}
		return std::nullopt;
	}
}
