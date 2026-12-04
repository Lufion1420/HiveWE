export module WmProtectSetup;

import std;
import TestLaunch;
import WmProtectBuild;
import WmProtectClient;
import WmProtectProcess;

namespace fs = std::filesystem;

/// What has to be there before a protected build or a restore (.claude/plans/protected_build_plan.md steps 7 and 8), without Qt: the
/// packer and its version, the project file, the developer key, the source backup and the folder to restore into. The calls that look at the disk or wait for the packer block, so they are for a worker thread.
/// Nothing but `--version --json` is ever run on a program that has not answered that with interface 1.

export namespace wmprotect {
	inline constexpr std::chrono::milliseconds version_timeout = std::chrono::seconds(10);
	inline constexpr std::chrono::milliseconds fingerprint_timeout = std::chrono::seconds(10);
	inline constexpr std::chrono::milliseconds project_init_timeout = std::chrono::seconds(30);
	/// How long create_project_file waits for another packer run of HiveWE to end.
	inline constexpr std::chrono::milliseconds project_slot_wait = std::chrono::seconds(30);
	/// For the calls that have a cancel flag: they wait for the other run as long as the caller wants them to.
	inline constexpr std::chrono::milliseconds no_slot_limit = std::chrono::milliseconds::max();

	struct PackerCheck {
		bool usable = false;
		/// The program names a higher interface number than HiveWE supports.
		bool too_new = false;
		/// "wmprotect 0.0.0, interface 1", or why the program cannot be used.
		std::wstring text;
	};

	struct KeyFingerprint {
		/// Empty when it could not be told.
		std::wstring fingerprint;
		std::wstring error;
		/// The packer says the file is no usable developer key.
		bool bad_key = false;
	};

	inline constexpr std::chrono::milliseconds inspect_timeout = std::chrono::seconds(30);

	struct BackupCheck {
		/// `inspect` says it is a source backup that passes its checks: only then is a password asked for.
		bool source = false;
		/// "Source backup", or why the file cannot be restored.
		std::wstring text;
	};

	enum class RestoreStatus { success, wrong_password, cancelled, failed };

	struct RestoreResult {
		RestoreStatus status = RestoreStatus::failed;
		/// What the user is told, without codes. Empty for success.
		std::wstring text;
		/// For success: the files in the folder, and whether it holds a map HiveWE can offer to open.
		std::size_t files = 0;
		bool has_map_info = false;
		/// Temporary files and folders that could not be removed.
		std::vector<std::wstring> left_behind;
	};

	struct KeygenResult {
		bool created = false;
		/// Empty also for a created key whose fingerprint the packer did not print.
		std::wstring fingerprint;
		/// Why no key was created.
		std::wstring text;
	};
} // namespace wmprotect

namespace wmprotect_setup_detail {
	using namespace wmprotect;

	/// Runs a command without passwords to its end on this thread. Waits while another run of HiveWE is going on, at most `slot_wait`.
	/// Empty when `cancel` was set (the packer is then ended); the error is the text of a refused start.
	std::optional<std::expected<RunResult, std::wstring>>
	run_to_end(const RunRequest& request, const std::atomic<bool>& cancel, const std::chrono::milliseconds slot_wait = no_slot_limit) {
		constexpr auto step = std::chrono::milliseconds(20);
		const auto began = std::chrono::steady_clock::now();
		while (!cancel) {
			RunResult result;
			RunEvents events;
			// Called on the run's thread before wait_for returns true.
			events.ended = [&result](const RunResult& end) { result = end; };
			// Declared after `result`, so destroyed first.
			auto started = start(request, {}, std::move(events));
			if (!started) {
				if (started.error().reason != Refusal::busy) {
					return std::unexpected(refusal_text(started.error()));
				}
				if (slot_wait != no_slot_limit && std::chrono::steady_clock::now() - began >= slot_wait) {
					return std::unexpected(L"wmprotect is busy with another task. Try again once it has finished.");
				}
				std::this_thread::sleep_for(step);
				continue;
			}
			while (!(*started)->wait_for(step)) {
				if (cancel) {
					return std::nullopt;
				}
			}
			return result;
		}
		return std::nullopt;
	}

	/// Tells one state of a file from another: time and size.
	using Stamp = std::pair<fs::file_time_type, std::uintmax_t>;

	struct Cache {
		std::mutex mutex;
		std::map<std::wstring, std::pair<fs::file_time_type, PackerCheck>> versions;
		/// By packer and key file path.
		std::map<std::pair<std::wstring, std::wstring>, std::pair<std::pair<Stamp, Stamp>, KeyFingerprint>> fingerprints;
	};

	/// Never destroyed: a detached worker can still write to it while the program ends.
	Cache& cache() {
		static Cache* const value = new Cache;
		return *value;
	}

	/// Empty when the file cannot be looked at.
	std::optional<Stamp> stamp(const fs::path& path) {
		std::error_code ec;
		const auto time = fs::last_write_time(path, ec);
		if (ec) {
			return std::nullopt;
		}
		const auto size = fs::file_size(path, ec);
		if (ec) {
			return std::nullopt;
		}
		return Stamp(time, size);
	}

	bool ends_with_ignoring_case(const std::wstring_view text, const std::wstring_view lower_end) {
		return text.size() >= lower_end.size()
			&& std::ranges::equal(text.substr(text.size() - lower_end.size()), lower_end, [](const wchar_t c, const wchar_t expected) {
				   return (c >= L'A' && c <= L'Z' ? c - L'A' + L'a' : c) == expected;
			   });
	}
} // namespace wmprotect_setup_detail

export namespace wmprotect {
	/// Asks the program for its version. The answer is remembered per path and modification time; a timeout or a program that did not
	/// start is asked again next time. Empty when `cancel` was set.
	std::optional<PackerCheck> check_packer_version(
		const fs::path& packer, const std::atomic<bool>& cancel, const std::chrono::milliseconds timeout = version_timeout,
		const std::chrono::milliseconds slot_wait = no_slot_limit
	) {
		namespace detail = wmprotect_setup_detail;
		if (const auto problem = check_packer(packer)) {
			return PackerCheck { .text = build_refusal_text({ .reason = RefusalReason::packer, .packer = *problem }) };
		}
		std::error_code ec;
		const fs::file_time_type time = fs::last_write_time(packer, ec);
		const bool stamped = !ec;
		if (stamped) {
			const std::lock_guard lock(detail::cache().mutex);
			const auto known = detail::cache().versions.find(packer.native());
			if (known != detail::cache().versions.end() && known->second.first == time) {
				return known->second.second;
			}
		}

		const auto run = detail::run_to_end(version_request(packer, timeout), cancel, slot_wait);
		if (!run) {
			return std::nullopt;
		}
		if (!*run) {
			return PackerCheck { .text = run->error() };
		}
		const RunResult& result = **run;
		if (result.timed_out) {
			const auto seconds = std::chrono::duration_cast<std::chrono::seconds>(timeout).count();
			return PackerCheck { .text = std::format(L"wmprotect did not answer within {} seconds.", seconds) };
		}
		if (result.start_failure != StartFailure::none || result.end.outcome == Outcome::did_not_start || result.cancelled) {
			return PackerCheck { .text = result.end.text };
		}

		PackerCheck answer { .text = version_error_text({}) };
		if (result.end.outcome == Outcome::success && !result.output_cut) {
			if (const auto version = parse_version(result.output)) {
				std::wstring shown = version->packer_version;
				std::erase_if(shown, [](const wchar_t c) { return c < 0x20 || c == 0x7F; });
				answer = { .usable = true, .text = std::format(L"wmprotect {}, interface {}", shown, supported_interface) };
			} else {
				answer = { .too_new = version.error().problem == VersionProblem::too_new, .text = version_error_text(version.error()) };
			}
		}
		if (stamped) {
			const std::lock_guard lock(detail::cache().mutex);
			detail::cache().versions[packer.native()] = { time, answer };
		}
		return answer;
	}

	/// The packer image of the WarMash folder that "Test with: Another program" runs, when it is there.
	std::optional<fs::path> find_warmash_packer(const test_launch::Program& settings) {
		const auto warmash = test_launch::recognise_warmash(settings);
		return warmash ? find_packer_in(warmash->warmash_folder) : std::nullopt;
	}

	/// The fingerprint of a developer key file. The answer is remembered until the key file or the packer changes; a failure other than
	/// "no developer key" is asked again next time. Empty when `cancel` was set.
	std::optional<KeyFingerprint> ask_fingerprint(const fs::path& packer, const fs::path& key_file, const std::atomic<bool>& cancel) {
		namespace detail = wmprotect_setup_detail;
		std::error_code ec;
		if (!is_usable_path(key_file) || !fs::is_regular_file(key_file, ec)) {
			return KeyFingerprint { .error = L"The key file was not found." };
		}
		const auto version = check_packer_version(packer, cancel);
		if (!version) {
			return std::nullopt;
		}
		if (!version->usable) {
			return KeyFingerprint { .error = version->text };
		}
		// Taken before the run: a file written while the packer reads it is asked about again.
		const auto packer_stamp = detail::stamp(packer);
		const auto key_stamp = detail::stamp(key_file);
		const bool stamped = packer_stamp && key_stamp;
		const std::pair<std::wstring, std::wstring> name(packer.native(), key_file.native());
		if (stamped) {
			const std::lock_guard lock(detail::cache().mutex);
			const auto known = detail::cache().fingerprints.find(name);
			if (known != detail::cache().fingerprints.end() && known->second.first == std::pair(*packer_stamp, *key_stamp)) {
				return known->second.second;
			}
		}
		const auto remembered = [&](const KeyFingerprint& answer) {
			if (stamped) {
				const std::lock_guard lock(detail::cache().mutex);
				detail::cache().fingerprints[name] = { { *packer_stamp, *key_stamp }, answer };
			}
			return answer;
		};
		const auto run = detail::run_to_end(
			[&]() {
				RunRequest request = fingerprint_request(packer, key_file);
				request.timeout = fingerprint_timeout;
				return request;
			}(),
			cancel
		);
		if (!run) {
			return std::nullopt;
		}
		if (!*run) {
			return KeyFingerprint { .error = run->error() };
		}
		const RunResult& result = **run;
		if (result.end.outcome != Outcome::success) {
			const KeyFingerprint answer { .error = result.end.text, .bad_key = result.error && result.error->code == "bad_key_file" };
			return answer.bad_key ? remembered(answer) : answer;
		}
		if (const auto fingerprint = result.output_cut ? std::nullopt : parse_fingerprint(result.output)) {
			return remembered({ .fingerprint = *fingerprint });
		}
		return KeyFingerprint { .error = L"wmprotect did not tell the fingerprint." };
	}

	/// Asks `inspect` what the file is, before any password is typed. Empty when `cancel` was set.
	std::optional<BackupCheck> check_restore_backup(const fs::path& packer, const fs::path& backup, const std::atomic<bool>& cancel) {
		namespace detail = wmprotect_setup_detail;
		if (const auto problem = check_packer(packer)) {
			if (problem == PackerProblem::not_set || problem == PackerProblem::not_found) {
				return BackupCheck { .text = L"wmprotect not found. Choose wmprotect.exe in Settings, Testing, or set up WarMash first." };
			}
			return BackupCheck { .text = build_refusal_text({ .reason = RefusalReason::packer, .packer = *problem }) };
		}
		std::error_code ec;
		if (!is_usable_path(backup) || !fs::is_regular_file(backup, ec)) {
			return BackupCheck { .text = L"The backup file was not found." };
		}
		const auto version = check_packer_version(packer, cancel);
		if (!version) {
			return std::nullopt;
		}
		if (!version->usable) {
			return BackupCheck { .text = version->text };
		}
		RunRequest request = inspect_request(packer, backup);
		request.timeout = inspect_timeout;
		const auto run = detail::run_to_end(request, cancel);
		if (!run) {
			return std::nullopt;
		}
		if (!*run) {
			return BackupCheck { .text = run->error() };
		}
		const RunResult& result = **run;
		if (result.end.outcome != Outcome::success) {
			return BackupCheck { .text = result.end.text };
		}
		const auto inspection = result.output_cut ? std::nullopt : parse_inspect(result.output);
		if (!inspection) {
			return BackupCheck { .text = L"wmprotect did not tell what this file is." };
		}
		if (!inspection->is_protected) {
			return BackupCheck { .text = L"This is not a protected WarMash file." };
		}
		if (inspection->kind && *inspection->kind != "source") {
			return BackupCheck { .text = L"Only a source backup can be restored." };
		}
		if (inspection->refusal) {
			return BackupCheck { .text = describe_end(Command::inspect, 5, *inspection->refusal).text };
		}
		if (!inspection->kind) {
			return BackupCheck { .text = L"wmprotect did not tell what this file is." };
		}
		return BackupCheck { .source = true, .text = L"Source backup" };
	}

	/// What keeps `folder` from being restored into, empty when nothing does: it must be new (below an existing folder) or empty, and
	/// not in the folder of the open map, also by way of "..", another case or a junction. `open_map_folder` is empty when no map of the
	/// user's is open (the bundled startup map is none). Looks at the disk.
	std::wstring restore_folder_problem(const fs::path& folder, const fs::path& open_map_folder) {
		if (!is_usable_path(folder)) {
			return L"The folder needs a full path with names Windows can use.";
		}
		if (!open_map_folder.empty()) {
			const Containment where = containment(open_map_folder, folder);
			if (where != Containment::outside) {
				return where == Containment::inside ? L"The folder cannot be inside the folder of the open map."
													: L"HiveWE cannot check where the folder is.";
			}
		}
		std::error_code ec;
		const fs::file_status status = fs::status(folder, ec);
		if (status.type() == fs::file_type::not_found) {
			// The packer creates the last level only. A trailing separator is not a level of its own.
			const fs::path whole = folder.has_filename() ? folder : folder.parent_path();
			return fs::is_directory(whole.parent_path(), ec) ? L"" : L"The folder above it does not exist.";
		}
		if (status.type() == fs::file_type::regular) {
			return L"This is a file. Choose a new or empty folder.";
		}
		const bool empty = fs::is_directory(status) && fs::is_empty(folder, ec);
		if (!fs::is_directory(status) || ec) {
			return L"HiveWE cannot read this folder.";
		}
		return empty ? L"" : L"This folder is not empty. Choose a new or empty folder.";
	}

	/// What a finished `restore` into `folder` means. Looks at the restored files, so it is for the run's thread.
	RestoreResult restore_result(const RunResult& run, const fs::path& folder) {
		RestoreResult result;
		for (const Message& warning : run.warnings) {
			if (warning.code == "temp_file_left") {
				result.left_behind.push_back(warning.text);
			}
		}
		for (const fs::path& path : run.temp_files_left) {
			result.left_behind.push_back(path.native());
		}
		if (run.cancelled) {
			result.status = RestoreStatus::cancelled;
			result.text = L"The restore was cancelled.";
			return result;
		}
		if (run.start_failure == StartFailure::none && run.end.outcome == Outcome::success) {
			result.status = RestoreStatus::success;
			std::error_code ec;
			for (fs::recursive_directory_iterator entry(folder, ec), end; !ec && entry != end; entry.increment(ec)) {
				std::error_code status_error;
				result.files += entry->is_regular_file(status_error) ? 1 : 0;
			}
			result.has_map_info = fs::is_regular_file(folder / L"war3map.w3i", ec);
			return result;
		}
		result.text = run.end.text;
		if (run.exit_code == 3 && run.error && run.error->code == "wrong_password") {
			result.status = RestoreStatus::wrong_password;
		} else if (run.start_failure == StartFailure::none && run.end.outcome == Outcome::stopped) {
			// Not by HiveWE: the packer could not remove what it had written.
			result.text += L" Files already restored stay in the folder.";
		}
		return result;
	}

	/// For display. Empty when the file is missing, too large or not a project file.
	std::optional<std::wstring> read_project_id(const fs::path& project_file) {
		std::error_code ec;
		if (!fs::is_regular_file(project_file, ec)) {
			return std::nullopt;
		}
		std::ifstream file(project_file, std::ios::binary);
		// One byte more than allowed tells a file that is too large.
		std::string content(max_project_file_bytes + 1, '\0');
		file.read(content.data(), static_cast<std::streamsize>(content.size()));
		if (!file.is_open() || file.bad()) {
			return std::nullopt;
		}
		content.resize(static_cast<std::size_t>(file.gcount()));
		return parse_project_id(content);
	}

	/// Lets the packer create the project file. A file that is there already stays and counts as success: the caller reads it. Waits at
	/// most `slot_wait` for another packer run. The error is the text for the user.
	std::expected<void, std::wstring>
	create_project_file(const fs::path& packer, const fs::path& project_file, const std::chrono::milliseconds slot_wait = project_slot_wait) {
		namespace detail = wmprotect_setup_detail;
		if (!is_usable_path(project_file) || !detail::ends_with_ignoring_case(project_file.native(), L".wmproject.json")) {
			return std::unexpected(L"The project file needs a full path with names Windows can use.");
		}
		std::error_code ec;
		if (fs::is_regular_file(project_file, ec)) {
			return {};
		}
		const std::atomic<bool> never { false };
		const PackerCheck version = *check_packer_version(packer, never, version_timeout, slot_wait);
		if (!version.usable) {
			return std::unexpected(version.text);
		}
		RunRequest request = project_init_request(packer, project_file);
		request.timeout = project_init_timeout;
		const auto run = *detail::run_to_end(request, never, slot_wait);
		if (!run) {
			return std::unexpected(run.error());
		}
		const bool there = fs::is_regular_file(project_file, ec);
		// Someone else, for example the VS Code extension, can have made it in the meantime.
		const bool existed = run->start_failure == StartFailure::output_exists || (run->error && run->error->code == "output_exists");
		if (there && (existed || run->end.outcome == Outcome::success)) {
			return {};
		}
		if (run->end.outcome == Outcome::success) {
			return std::unexpected(L"wmprotect did not create the project file.");
		}
		return std::unexpected(run->end.text);
	}

	/// What is wrong with the key file name or the display name, without looking at the disk. Empty when both can be used.
	std::wstring key_file_problem(const fs::path& key_file) {
		if (!is_usable_path(key_file)) {
			return L"The key file needs a full path with names Windows can use.";
		}
		const std::wstring name = key_file.filename().native();
		if (name.size() <= 9 || !wmprotect_setup_detail::ends_with_ignoring_case(name, L".wmdevkey")) {
			return L"The key file name must end in .wmdevkey.";
		}
		return {};
	}

	std::wstring display_name_problem(const std::wstring_view name) {
		const auto problem = check_display_name(name);
		if (!problem) {
			return {};
		}
		return problem == NameProblem::too_long ? L"The name is longer than 64 bytes."
												: L"The name holds a character that cannot be used.";
	}

	/// What the disk and the packer say before a key is made: the packer is usable, the file does not exist and is outside the map folder
	/// (`map_folder` may be empty). Makes the folders of the key file. Empty when `keygen` may start, or when `cancel` was set.
	std::wstring prepare_keygen(const fs::path& packer, const fs::path& key_file, const fs::path& map_folder, const std::atomic<bool>& cancel) {
		if (std::wstring problem = key_file_problem(key_file); !problem.empty()) {
			return problem;
		}
		const auto version = check_packer_version(packer, cancel);
		if (!version) {
			return {};
		}
		if (!version->usable) {
			return version->text;
		}
		if (!map_folder.empty()) {
			const Containment where = containment(map_folder, key_file);
			if (where != Containment::outside) {
				return where == Containment::inside ? L"The key file cannot be inside the map folder."
													: L"HiveWE cannot check where the key file is.";
			}
		}
		std::error_code ec;
		if (fs::symlink_status(key_file, ec).type() != fs::file_type::not_found) {
			return L"The file already exists. Choose another name.";
		}
		fs::create_directories(key_file.parent_path(), ec);
		if (ec) {
			return L"The folder of the key file could not be made.";
		}
		return {};
	}

	/// What a finished `keygen` means. Looks whether a failed run left a file.
	KeygenResult keygen_result(const RunResult& run, const fs::path& key_file) {
		KeygenResult result;
		if (run.start_failure == StartFailure::none && run.end.outcome == Outcome::success) {
			result.created = true;
			if (const auto fingerprint = run.output_cut ? std::nullopt : parse_fingerprint(run.output)) {
				result.fingerprint = *fingerprint;
			}
			return result;
		}
		result.text = run.end.text;
		std::error_code ec;
		// A file that was there before the start is not this run's.
		if (run.start_failure == StartFailure::none && !(run.error && run.error->code == "output_exists")
			&& fs::symlink_status(key_file, ec).type() != fs::file_type::not_found) {
			result.text += L" A file now exists at that path. It may be empty or incomplete: do not use it before you have checked it, "
						   L"and delete it if you do not need it.";
		}
		return result;
	}

	/// Starts `keygen`, which HiveWE never ends: the run is held by a thread of its own until it is over, whatever happens to the caller.
	/// `ended` is called once, on the run's thread, so it must not use anything that may be gone by then. Looks at no disk, so it is safe
	/// on the GUI thread, and takes the passwords as views without copying them. The error is the text for the user.
	std::expected<void, std::wstring> start_keygen(
		const fs::path& packer, const fs::path& key_file, const std::wstring_view display_name, const std::wstring_view password,
		const std::wstring_view repeat, std::function<void(const KeygenResult&)> ended
	) {
		if (std::wstring problem = key_file_problem(key_file); !problem.empty()) {
			return std::unexpected(std::move(problem));
		}
		if (std::wstring problem = display_name_problem(display_name); !problem.empty()) {
			return std::unexpected(std::move(problem));
		}
		if (password != repeat) {
			return std::unexpected(L"The passwords are not the same.");
		}
		RunEvents events;
		events.ended = [key_file, ended = std::move(ended)](const RunResult& run) { ended(keygen_result(run, key_file)); };
		const std::array<std::wstring_view, 2> passwords { password, repeat };
		auto started = start(keygen_request(packer, key_file, display_name), passwords, std::move(events));
		if (!started) {
			return std::unexpected(refusal_text(started.error()));
		}
		std::thread([run = std::move(*started)]() {
			while (!run->wait_for(std::chrono::seconds(1))) {}
		}).detach();
		return {};
	}
} // namespace wmprotect
