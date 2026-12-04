module;

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

export module WmProtectBuild;

import std;
import types;
import BinaryReader;
import Imports;
import WmProtectClient;
import WmProtectProcess;

namespace fs = std::filesystem;

/// The flow of a protected build (.claude/plans/protected_build_plan.md step 6) without Qt: checks, temporary save of the map, staging
/// folder, `pack`, `inspect` of the result. The map folder is only read. Everything temporary lives in one folder of its own that is
/// removed on every way out. The save is injected, because only the editor can save its map.

export namespace wmprotect {
	// --- What is asked for ---------------------------------------------------------------------------------------------------------------

	struct BuildRequest {
		fs::path packer;
		/// The folder of the open map (map->filesystem_path), empty for a map that was never saved.
		fs::path map_folder;
		/// The bundled map HiveWE starts with.
		fs::path startup_map;
		fs::path target;
		/// The source backup, when one is to be written.
		std::optional<fs::path> backup;
		fs::path key_file;
		EngineKey engine_key = EngineKey::release;
		/// Where the temporary folder is made. Empty: the system's temporary folder.
		fs::path temp_root;
		/// How long `pack` waits for another packer run of HiveWE (a version or fingerprint check, a new project file) to end.
		std::chrono::milliseconds slot_wait = std::chrono::seconds(30);
	};

	/// Views of what the user typed. They are copied, and the copies are zeroed as soon as the packer has them or the build ends.
	struct BuildPasswords {
		std::wstring_view key;
		/// Both only with a backup.
		std::wstring_view backup;
		std::wstring_view backup_repeat;
	};

	// --- Why nothing was built -----------------------------------------------------------------------------------------------------------

	enum class RefusalReason {
		map,
		packer,
		path,
		key_file_missing,
		project_file_missing,
		/// Keys, backups or protected files in the map folder.
		blocking_files,
		/// A file or folder of the map folder cannot be listed, so it cannot be told that nothing in it blocks the build.
		map_unreadable,
		temp_in_map_folder,
		/// It cannot be found out whether the temporary folder is inside the map folder.
		temp_unchecked,
		key_password,
		backup_password,
		backup_repeat,
	};

	struct BuildRefusal {
		RefusalReason reason = RefusalReason::map;
		std::optional<MapProblem> map;
		std::optional<PackerProblem> packer;
		std::optional<PathError> path;
		std::optional<PasswordProblem> password;
		/// For blocking_files, relative to the map folder; for map_unreadable, the path that could not be read.
		std::vector<fs::path> files;
	};

	std::wstring build_refusal_text(const BuildRefusal& refusal) {
		switch (refusal.reason) {
			case RefusalReason::map:
				if (refusal.map == MapProblem::vscode_project) {
					return L"This map belongs to a VS Code project. Build the protected map from VS Code.";
				}
				return L"Save the map to its own folder first.";
			case RefusalReason::packer:
				if (refusal.packer == PackerProblem::not_set || refusal.packer == PackerProblem::not_found) {
					return L"wmprotect not found. Choose wmprotect.exe or set up WarMash first.";
				}
				if (refusal.packer == PackerProblem::command_too_long) {
					return L"The path of wmprotect.exe is too long to start it.";
				}
				if (refusal.packer == PackerProblem::folder_semicolon) {
					return std::wstring(folder_semicolon_text);
				}
				return L"Only a file named wmprotect.exe on a drive letter can be used as wmprotect.";
			case RefusalReason::path: {
				if (!refusal.path) {
					return L"A path cannot be used.";
				}
				const auto name = [](const PathRole role) -> std::wstring {
					switch (role) {
						case PathRole::target:
							return L"output file";
						case PathRole::backup:
							return L"backup file";
						case PathRole::key_file:
							return L"key file";
						case PathRole::project_file:
							return L"project file";
					}
					return L"file";
				};
				const std::wstring what = name(refusal.path->path);
				switch (refusal.path->problem) {
					case PathProblem::not_usable:
						return std::format(L"The {} needs a full path with names Windows can use.", what);
					case PathProblem::inside_map_folder:
						if (refusal.path->path == PathRole::key_file) {
							return L"The key file is inside the map folder. Move it somewhere else.";
						}
						return std::format(L"The {} cannot be inside the map folder.", what);
					case PathProblem::cannot_check:
						return std::format(L"HiveWE cannot check where the {} is.", what);
					case PathProblem::same_file:
						return std::format(L"The {} and the {} must be different files.", what, name(refusal.path->other.value_or(PathRole::target)));
					case PathProblem::would_overwrite:
						return std::format(L"The {} exists and is not a protected WarMash file. Choose another name.", what);
					case PathProblem::cannot_read:
						return std::format(L"The {} cannot be read. It may be in use, for example by WarMash. Close it and try again.", what);
				}
				return L"A path cannot be used.";
			}
			case RefusalReason::key_file_missing:
				return L"Choose a developer key to build.";
			case RefusalReason::project_file_missing:
				return L"Create the project id to build.";
			case RefusalReason::blocking_files: {
				std::wstring text = L"These files in the map folder must not be packed:\n";
				constexpr std::size_t shown = 10;
				for (std::size_t i = 0; i < std::min(refusal.files.size(), shown); ++i) {
					text += refusal.files[i].native() + L"\n";
				}
				if (refusal.files.size() > shown) {
					text += std::format(L"and {} more\n", refusal.files.size() - shown);
				}
				return text + L"Move them out of the map folder, then try again.";
			}
			case RefusalReason::map_unreadable:
				return L"The map folder cannot be read completely:\n" + (refusal.files.empty() ? std::wstring() : refusal.files.front().native());
			case RefusalReason::temp_in_map_folder:
				return L"The temporary folder of Windows is inside the map folder.";
			case RefusalReason::temp_unchecked:
				return L"HiveWE cannot check where the temporary folder of Windows is.";
			case RefusalReason::key_password:
			case RefusalReason::backup_password:
				switch (refusal.password.value_or(PasswordProblem::empty)) {
					case PasswordProblem::empty:
						return L"The password is empty.";
					case PasswordProblem::line_break_or_nul:
						return L"The password must not contain a line break or a NUL character.";
					case PasswordProblem::lone_surrogate:
						return L"The password contains a character that cannot be sent.";
					case PasswordProblem::too_long:
						return L"The password is longer than 1024 bytes.";
				}
				return L"The password cannot be used.";
			case RefusalReason::backup_repeat:
				return L"The backup passwords are not the same.";
		}
		return L"This map cannot be built.";
	}

	std::optional<BuildRefusal> check_build_passwords(const BuildPasswords& passwords, const bool with_backup) {
		if (const auto problem = check_password(passwords.key)) {
			return BuildRefusal { .reason = RefusalReason::key_password, .password = *problem };
		}
		if (with_backup) {
			if (const auto problem = check_password(passwords.backup)) {
				return BuildRefusal { .reason = RefusalReason::backup_password, .password = *problem };
			}
			if (passwords.backup != passwords.backup_repeat) {
				return BuildRefusal { .reason = RefusalReason::backup_repeat };
			}
		}
		return std::nullopt;
	}
} // namespace wmprotect

namespace wmprotect_build_detail {
	/// More than any map has. A link that points back into its own folder would else be followed for a very long time.
	constexpr std::size_t max_files = 200'000;

	struct Listing {
		/// Relative to the listed folder.
		std::vector<fs::path> files;
		/// Set when the listing is incomplete.
		std::optional<fs::path> failed;
	};

	/// Every file below `folder`, following links as the recursive copy of Map::save does. Stops early when `cancel` is set.
	Listing list_files(const fs::path& folder, const std::atomic<bool>& cancel) {
		Listing listing;
		std::error_code ec;
		fs::recursive_directory_iterator entry(folder, fs::directory_options::follow_directory_symlink, ec);
		if (ec) {
			listing.failed = folder;
			return listing;
		}
		fs::path last = folder;
		for (const fs::recursive_directory_iterator end; entry != end && !cancel;) {
			last = entry->path();
			std::error_code status_error;
			if (!entry->is_directory(status_error)) {
				listing.files.push_back(last.lexically_relative(folder));
			}
			if (listing.files.size() > max_files) {
				listing.failed = last;
				return listing;
			}
			entry.increment(ec);
			if (ec) {
				listing.failed = last;
				return listing;
			}
		}
		return listing;
	}

	/// Takes out of the staged war3map.imp what staging left out: the save lists every file of its folder, the hidden ones too, and their
	/// names would be packed with the map. False when the list cannot be read or written.
	bool filter_staged_imports(const fs::path& staging) {
		const fs::path list = staging / L"war3map.imp";
		std::error_code ec;
		if (!fs::exists(list, ec)) {
			return !ec;
		}
		std::ifstream in(list, std::ios::binary);
		const std::string bytes { std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>() };
		if (!in) {
			return false;
		}
		in.close();
		BinaryReader reader({ bytes.begin(), bytes.end() });
		const auto filtered = filter_import_list(reader, [](const std::string& path) {
			const std::array<fs::path, 1> file { fs::path(wmprotect::from_utf8(path)) };
			return !path.empty() && wmprotect::plan_staging(file).files.empty();
		});
		if (!filtered) {
			std::println("Protected build: war3map.imp: {}", filtered.error());
			return false;
		}
		if (!*filtered) {
			return true;
		}
		// The staged copy can be read-only, as the file in the map folder.
		fs::remove(list, ec);
		std::ofstream out(list, std::ios::binary);
		out.write(reinterpret_cast<const char*>((*filtered)->data()), static_cast<std::streamsize>((*filtered)->size()));
		out.close();
		return !ec && !out.fail();
	}

	/// What is at an output path, to tell whether the packer has replaced it.
	struct FileStamp {
		bool exists = false;
		std::uintmax_t size = 0;
		fs::file_time_type time {};

		bool operator==(const FileStamp&) const = default;
	};

	/// Empty when that cannot be found out.
	std::optional<FileStamp> stamp_of(const fs::path& path) {
		std::error_code ec;
		const fs::file_status status = fs::status(path, ec);
		if (status.type() == fs::file_type::not_found) {
			return FileStamp {};
		}
		FileStamp stamp { .exists = true };
		stamp.size = fs::file_size(path, ec);
		if (ec) {
			return std::nullopt;
		}
		stamp.time = fs::last_write_time(path, ec);
		return ec ? std::nullopt : std::optional(stamp);
	}

	struct OutputStamps {
		std::optional<FileStamp> target;
		/// Only with a backup.
		std::optional<FileStamp> backup;
	};

	OutputStamps stamp_outputs(const wmprotect::BuildRequest& request) {
		return { stamp_of(request.target), request.backup ? stamp_of(*request.backup) : std::nullopt };
	}

	/// A folder of its own below `root`, removed with everything in it.
	class TempFolder {
	  public:
		/// Empty when no folder could be made.
		static std::shared_ptr<TempFolder> create(const fs::path& root) {
			std::random_device random;
			for (int attempt = 0; attempt < 16; ++attempt) {
				const std::uint64_t number = (static_cast<std::uint64_t>(random()) << 32) | random();
				const fs::path folder = root / std::format(L"hivewe-protected-{:016x}", number);
				std::error_code ec;
				if (fs::create_directory(folder, ec) && !ec) {
					return std::shared_ptr<TempFolder>(new TempFolder(folder));
				}
			}
			return nullptr;
		}

		~TempFolder() {
			remove();
		}
		TempFolder(const TempFolder&) = delete;
		TempFolder& operator=(const TempFolder&) = delete;

		const fs::path& path() const {
			return folder;
		}

		/// Retries for a few seconds: a process HiveWE just ended can hold a file a moment longer. False when something is left.
		bool remove() noexcept {
			try {
				const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
				while (!removed) {
					std::error_code ec;
					fs::remove_all(folder, ec);
					if (!ec) {
						removed = true;
					} else if (std::chrono::steady_clock::now() >= deadline) {
						break;
					} else {
						clear_read_only();
						std::this_thread::sleep_for(std::chrono::milliseconds(20));
					}
				}
			} catch (...) {
				std::println("Protected build: removing the temporary folder failed");
			}
			return removed;
		}

	  private:
		explicit TempFolder(fs::path folder) : folder(std::move(folder)) {}

		/// A map folder can hold read-only files (.git), and the copies keep that.
		void clear_read_only() const {
			std::error_code ec;
			for (fs::recursive_directory_iterator entry(folder, ec), end; !ec && entry != end; entry.increment(ec)) {
				const DWORD attributes = GetFileAttributesW(entry->path().c_str());
				if (attributes == INVALID_FILE_ATTRIBUTES) {
					continue;
				}
				if (attributes & FILE_ATTRIBUTE_REPARSE_POINT) {
					// Never through a link to something outside.
					entry.disable_recursion_pending();
				} else if (attributes & FILE_ATTRIBUTE_READONLY) {
					SetFileAttributesW(entry->path().c_str(), attributes & ~FILE_ATTRIBUTE_READONLY);
				}
			}
		}

		fs::path folder;
		bool removed = false;
	};

	/// A copy of a password that is zeroed when dropped. Filled once, so no reallocation leaves another copy.
	class Secret {
	  public:
		Secret() = default;
		~Secret() {
			wipe();
		}
		Secret(const Secret&) = delete;
		Secret& operator=(const Secret&) = delete;

		void assign(const std::wstring_view text) {
			wipe();
			characters.assign(text.begin(), text.end());
		}
		std::wstring_view view() const {
			return { characters.data(), characters.size() };
		}
		void wipe() {
			if (!characters.empty()) {
				SecureZeroMemory(characters.data(), characters.size() * sizeof(wchar_t));
				characters.clear();
			}
		}

	  private:
		std::vector<wchar_t> characters;
	};
} // namespace wmprotect_build_detail

export namespace wmprotect {
	/// Everything that keeps a build from starting, except the passwords (check_build_passwords). Looks at the disk, so a network path can
	/// block: not for the GUI thread. `cancel` stops the listing of the map folder early (the answer then means nothing).
	std::optional<BuildRefusal> check_build(const BuildRequest& request, const std::atomic<bool>& cancel) {
		if (const auto problem = find_map_problem(request.map_folder, request.startup_map)) {
			return BuildRefusal { .reason = RefusalReason::map, .map = *problem };
		}
		if (const auto problem = check_packer(request.packer)) {
			return BuildRefusal { .reason = RefusalReason::packer, .packer = *problem };
		}
		const auto project = project_file_path(request.map_folder);
		if (!project) {
			return BuildRefusal { .reason = RefusalReason::map, .map = MapProblem::not_saved };
		}
		if (request.key_file.empty()) {
			return BuildRefusal { .reason = RefusalReason::key_file_missing };
		}
		const BuildPaths paths {
			.map_folder = request.map_folder,
			.target = request.target,
			.backup = request.backup,
			.key_file = request.key_file,
			.project_file = *project,
		};
		if (const auto problem = check_build_paths(paths)) {
			return BuildRefusal { .reason = RefusalReason::path, .path = *problem };
		}
		std::error_code ec;
		if (!fs::is_regular_file(request.key_file, ec)) {
			return BuildRefusal { .reason = RefusalReason::key_file_missing };
		}
		if (!fs::is_regular_file(*project, ec)) {
			return BuildRefusal { .reason = RefusalReason::project_file_missing };
		}
		auto listing = wmprotect_build_detail::list_files(request.map_folder, cancel);
		if (listing.failed) {
			return BuildRefusal { .reason = RefusalReason::map_unreadable, .files = { *listing.failed } };
		}
		StagingPlan plan = plan_staging(listing.files);
		if (!plan.blocking.empty()) {
			std::ranges::sort(plan.blocking);
			return BuildRefusal { .reason = RefusalReason::blocking_files, .files = std::move(plan.blocking) };
		}
		return std::nullopt;
	}

	// --- The run -------------------------------------------------------------------------------------------------------------------------

	enum class BuildStage {
		checking,
		/// The save runs on the owner thread and cannot be cancelled until it returns (frame B7).
		saving,
		staging,
		packing,
		/// The file is built; only its signer is asked for. Cancel then skips that and still ends in success.
		inspecting,
	};

	enum class BuildStatus {
		success,			 // B10
		wrong_password,		 // B11
		target_in_use,		 // B12
		target_not_replaced, // B13
		no_release_key,		 // B14
		packer_broken,		 // B15: did not start, internal error, or ended by something else
		failed,				 // any other answer of the packer
		refused,			 // B16 and the inline checks; nothing was saved or started
		save_failed,
		staging_failed,
		cancelled,
	};

	struct Signer {
		std::wstring name;
		std::wstring fingerprint;
	};

	struct BuildResult {
		BuildStatus status = BuildStatus::failed;
		/// What the user is told, without codes. Empty for success.
		std::wstring text;
		/// For "Details": the save error, or what the packer printed. Never a password.
		std::wstring details;
		std::optional<BuildRefusal> refusal;
		fs::path target;
		std::optional<fs::path> backup;
		/// Of the built file, on success.
		std::optional<std::uint64_t> file_size;
		bool test_key = false;
		/// Only when `inspect` found a valid signature.
		std::optional<Signer> signer;
		std::vector<Message> warnings;
		/// For a run that was ended before the packer could say how far it got (cancelled, packer_broken): whether it had already written
		/// the output or the backup. `text` says so too. With only the backup replaced, it does not belong to the map file.
		bool target_replaced = false;
		bool backup_replaced = false;
		/// Temporary files and folders that could not be removed: the packer's own words for temp_file_left, and paths HiveWE found.
		std::vector<std::wstring> left_behind;
	};

	/// The outcome of the `pack` run itself.
	BuildStatus pack_status(const RunResult& run) {
		if (run.cancelled) {
			return BuildStatus::cancelled;
		}
		if (run.start_failure == StartFailure::output_exists) {
			return BuildStatus::failed;
		}
		if (run.start_failure != StartFailure::none || run.end.outcome == Outcome::did_not_start || run.end.outcome == Outcome::stopped) {
			return BuildStatus::packer_broken;
		}
		if (run.end.outcome == Outcome::success) {
			return BuildStatus::success;
		}
		const std::string code = run.error ? run.error->code : std::string();
		if (run.exit_code == 3 && code == "wrong_password") {
			return BuildStatus::wrong_password;
		}
		if (run.exit_code == 3 && code == "no_release_key") {
			return BuildStatus::no_release_key;
		}
		if (run.exit_code == 4 && code == "output_failed") {
			return BuildStatus::target_in_use;
		}
		if (run.exit_code == 4 && code == "target_not_replaced") {
			return BuildStatus::target_not_replaced;
		}
		return run.exit_code == 6 ? BuildStatus::packer_broken : BuildStatus::failed;
	}

	/// Saves the open map, with all its files, into the existing empty folder. Called on the owner thread. It may show a dialog and so run
	/// a nested event loop. The editor passes run_sync_save_and_restore(folder, ProtectionOptions {}), which also fails when the map script
	/// could not be generated.
	using SaveStep = std::function<std::expected<void, std::string>(const fs::path& folder)>;

	/// Runs a task later on the owner thread (the GUI thread). It is called from other threads too, must never run the task inside the call,
	/// and must stay callable as long as the Build lives.
	using Post = std::function<void(std::function<void()>)>;

	/// All called on the owner thread, through `Post`. A handler may cancel or destroy the Build.
	struct BuildEvents {
		std::function<void(BuildStage)> stage;
		std::function<void(const Progress&)> progress;
		/// Once, after the temporary files are removed. Not called when the Build is destroyed first.
		std::function<void(const BuildResult&)> finished;
	};
} // namespace wmprotect

namespace wmprotect_build_detail {
	using namespace wmprotect;

	/// The state of one build. Everything but the work of `worker` happens on the owner thread. Tasks that were posted keep it alive.
	struct State : std::enable_shared_from_this<State> {
		BuildRequest request;
		SaveStep save;
		BuildEvents events;
		Post post;
		Secret key_password;
		Secret backup_password;
		Secret backup_repeat;

		std::atomic<bool> open { true };
		std::atomic<bool> cancel_requested { false };
		std::thread worker;
		std::unique_ptr<Run> run;
		std::shared_ptr<TempFolder> temp;
		BuildStage current = BuildStage::checking;
		/// The outputs as they were just before `pack`.
		OutputStamps before;
		BuildResult result;
		bool ending = false;
		bool finished = false;
		/// Until when `pack` waits for another packer run to end.
		std::chrono::steady_clock::time_point slot_deadline;

		using Continuation = std::function<void(State&)>;

		/// Runs `task` later on the owner thread, unless the Build is gone by then.
		static void later(const Post& post, std::weak_ptr<State> weak, Continuation task) {
			post([weak = std::move(weak), task = std::move(task)]() {
				const auto state = weak.lock();
				if (!state || !state->open) {
					return;
				}
				try {
					task(*state);
				} catch (const std::exception& e) {
					std::println("Protected build failed: {}", e.what());
					state->fail(BuildStatus::failed, L"The protected build failed.");
				}
			});
		}

		/// Runs `work` on a thread of its own, then what it returns on the owner thread. One at a time.
		void in_background(std::function<Continuation()> work) {
			if (worker.joinable()) {
				worker.join();
			}
			worker = std::thread([work = std::move(work), post = post, weak = weak_from_this()]() {
				Continuation next;
				try {
					next = work();
				} catch (const std::exception& e) {
					std::println("Protected build failed in the background: {}", e.what());
					next = [](State& state) { state.fail(BuildStatus::failed, L"The protected build failed."); };
				}
				later(post, weak, std::move(next));
			});
		}

		/// False when the handler destroyed the Build.
		bool enter(const BuildStage stage) {
			current = stage;
			if (const auto handler = events.stage) {
				handler(stage);
			}
			return open;
		}

		void check() {
			in_background([this]() -> Continuation {
				auto refusal = check_build(request, cancel_requested);
				Continuation no_temp;
				if (!refusal && !cancel_requested) {
					no_temp = make_temp();
				}
				return [refusal = std::move(refusal), no_temp = std::move(no_temp)](State& state) {
					if (state.cancel_requested) {
						return state.fail(BuildStatus::cancelled, L"The build was cancelled.");
					}
					if (refusal) {
						return state.refuse(*refusal);
					}
					if (no_temp) {
						return no_temp(state);
					}
					if (!state.enter(BuildStage::saving)) {
						return;
					}
					// A task of its own, so that the window can show the stage before the save blocks it.
					later(state.post, state.weak_from_this(), [](State& s) { s.save_map(); });
				};
			});
		}

		/// Makes the temporary folder and its `save` folder. Part of the background work of check(), as it looks at the disk; `temp` is
		/// touched by no one else until that work is done. Returns how to end the build when there is no folder, else nothing.
		Continuation make_temp() {
			const auto failed = [](std::wstring text) -> Continuation {
				return [text = std::move(text)](State& state) { state.fail(BuildStatus::save_failed, text); };
			};
			std::error_code ec;
			const fs::path root = request.temp_root.empty() ? fs::temp_directory_path(ec) : request.temp_root;
			if (ec || root.empty()) {
				return failed(L"Windows has no temporary folder.");
			}
			// A save into a folder inside the map folder would copy the folder into itself.
			if (const Containment where = containment(request.map_folder, root); where != Containment::outside) {
				const auto reason = where == Containment::inside ? RefusalReason::temp_in_map_folder : RefusalReason::temp_unchecked;
				return [reason](State& state) { state.refuse({ .reason = reason }); };
			}
			temp = TempFolder::create(root);
			if (!temp || !fs::create_directory(temp->path() / L"save", ec)) {
				return failed(L"The temporary folder could not be made.");
			}
			return {};
		}

		void save_map() {
			if (cancel_requested) {
				return fail(BuildStatus::cancelled, L"The build was cancelled.");
			}
			// Held here too: a dialog of the save can end the Build, and the folder must stay until the save has returned.
			const std::shared_ptr<TempFolder> folder = temp;

			std::expected<void, std::string> saved;
			const SaveStep step = save;
			try {
				saved = step(folder->path() / L"save");
			} catch (const std::exception& e) {
				saved = std::unexpected(std::string(e.what()));
			}
			if (!open) {
				return;
			}
			if (cancel_requested) {
				return fail(BuildStatus::cancelled, L"The build was cancelled.");
			}
			if (!saved) {
				result.details = from_utf8(saved.error());
				return fail(BuildStatus::save_failed, L"The map could not be saved, so nothing was built.");
			}
			if (!enter(BuildStage::staging)) {
				return;
			}
			stage_files();
		}

		void stage_files() {
			in_background([this, folder = temp->path()]() -> Continuation {
				const fs::path saved = folder / L"save";
				const fs::path staging = folder / L"stage";
				const auto failed = [](std::wstring text) -> Continuation {
					return [text = std::move(text)](State& state) { state.fail(BuildStatus::staging_failed, text); };
				};

				const Listing listing = list_files(saved, cancel_requested);
				if (listing.failed) {
					return failed(L"The saved map could not be read: " + listing.failed->native());
				}
				StagingPlan plan = plan_staging(listing.files);
				if (!plan.blocking.empty()) {
					return [blocking = std::move(plan.blocking)](State& state) {
						state.refuse({ .reason = RefusalReason::blocking_files, .files = blocking });
					};
				}
				std::error_code ec;
				fs::create_directory(staging, ec);
				if (ec) {
					return failed(L"The folder to pack could not be made.");
				}
				for (const fs::path& file : plan.files) {
					if (cancel_requested) {
						break;
					}
					const fs::path to = staging / file;
					fs::create_directories(to.parent_path(), ec);
					if (!ec) {
						fs::copy_file(saved / file, to, ec);
					}
					if (ec) {
						return failed(L"This file could not be copied: " + file.native());
					}
				}
				if (!cancel_requested && !filter_staged_imports(staging)) {
					return failed(L"The import list (war3map.imp) of the saved map is damaged or cannot be rewritten, so nothing was built.");
				}
				return [stamps = stamp_outputs(request)](State& state) {
					state.before = stamps;
					state.pack();
				};
			});
		}

		void pack() {
			if (cancel_requested) {
				return fail(BuildStatus::cancelled, L"The build was cancelled.");
			}
			if (!enter(BuildStage::packing)) {
				return;
			}
			slot_deadline = std::chrono::steady_clock::now() + request.slot_wait;
			start_pack();
		}

		/// Starts `pack`, or tries again shortly while another run of HiveWE holds the packer.
		void start_pack() {
			if (cancel_requested) {
				return fail(BuildStatus::cancelled, L"The build was cancelled.");
			}
			const PackRequest request_to_pack {
				.staging_folder = temp->path() / L"stage",
				.target = request.target,
				.key_file = request.key_file,
				.project_file = *project_file_path(request.map_folder),
				.backup = request.backup,
				.engine_key = request.engine_key,
			};
			std::vector<std::wstring_view> passwords { key_password.view() };
			if (request.backup) {
				passwords.push_back(backup_password.view());
				passwords.push_back(backup_repeat.view());
			}
			RunEvents run_events;
			run_events.progress = [this](const Progress& value) {
				if (const auto handler = events.progress) {
					handler(value);
				}
			};
			run_events.ended = [this](const RunResult& end) { packed(end); };
			auto started = start(pack_request(request.packer, request_to_pack), passwords, queued_here(std::move(run_events)));
			// A refused start has copied no password, so they are kept for the next try.
			if (!started && started.error().reason == Refusal::busy && std::chrono::steady_clock::now() < slot_deadline) {
				return in_background([]() -> Continuation {
					std::this_thread::sleep_for(std::chrono::milliseconds(50));
					return [](State& state) { state.start_pack(); };
				});
			}
			wipe_passwords();
			if (!started) {
				return fail(BuildStatus::failed, refusal_text(started.error()));
			}
			run = std::move(*started);
		}

		/// `queued` drops the calls once the Run is destroyed; `this` is held for the length of each call.
		RunEvents queued_here(RunEvents run_events) {
			return queued(std::move(run_events), [post = post, weak = weak_from_this()](std::function<void()> task) {
				later(post, weak, [task = std::move(task)](State&) { task(); });
			});
		}

		void take(const RunResult& end) {
			for (const Message& warning : end.warnings) {
				result.warnings.push_back(warning);
				if (warning.code == "temp_file_left") {
					result.left_behind.push_back(warning.text);
				}
				if (warning.code == "test_engine_key") {
					result.test_key = true;
				}
			}
			for (const fs::path& path : end.temp_files_left) {
				result.left_behind.push_back(path.native());
			}
		}

		void packed(const RunResult& end) {
			run.reset();
			take(end);
			result.details = end.details;
			if (end.error) {
				if (!result.details.empty() && !result.details.ends_with(L'\n')) {
					result.details += L'\n';
				}
				result.details += L"error " + std::wstring(end.error->code.begin(), end.error->code.end()) + L": " + end.error->text;
			}
			const BuildStatus status = pack_status(end);
			if (status == BuildStatus::cancelled || status == BuildStatus::packer_broken) {
				return ended_early(status, status == BuildStatus::cancelled ? std::wstring(L"The build was cancelled.") : end.end.text);
			}
			// With a backup, the code does not say which of the two files could not be written (a held backup gives it too).
			if (status == BuildStatus::target_in_use && request.backup) {
				return fail(status, L"The map file or the backup file is in use, for example by WarMash, or cannot be written. Close it and "
									L"build again. Nothing was replaced.");
			}
			if (status != BuildStatus::success) {
				return fail(status, end.end.text);
			}
			result.details.clear();
			// The output can be on a network drive.
			in_background([target = request.target]() -> Continuation {
				std::error_code ec;
				const std::uintmax_t size = fs::file_size(target, ec);
				return [size, known = !ec](State& state) {
					if (known) {
						state.result.file_size = size;
					}
					state.inspect();
				};
			});
		}

		/// The packer renames the backup into place before the output, and being ended it cannot say how far it got: looks.
		void ended_early(const BuildStatus status, std::wstring text) {
			in_background([this, status, text = std::move(text)]() -> Continuation {
				return [status, text, now = stamp_outputs(request)](State& state) {
					const bool with_backup = state.request.backup.has_value();
					const bool unknown = !state.before.target || !now.target || (with_backup && (!state.before.backup || !now.backup));
					state.result.target_replaced = state.before.target && now.target && *state.before.target != *now.target;
					state.result.backup_replaced = state.before.backup && now.backup && *state.before.backup != *now.backup;
					std::wstring said = text;
					if (state.result.target_replaced) {
						said += state.result.backup_replaced ? L" The new map file and backup had already been written."
															 : L" The new map file had already been written.";
					} else if (state.result.backup_replaced) {
						said += L" The new backup had already been written, but the map file was not replaced: they do not belong together.";
					} else if (unknown) {
						said += L" HiveWE cannot tell whether the map file or the backup had already been replaced.";
					}
					state.fail(status, std::move(said));
				};
			});
		}

		void inspect() {
			if (cancel_requested || !enter(BuildStage::inspecting) || cancel_requested) {
				// The file is built: a cancel now only skips the signer.
				if (open) {
					end_with(BuildStatus::success);
				}
				return;
			}
			RunRequest asked = inspect_request(request.packer, request.target);
			asked.timeout = std::chrono::seconds(30);
			RunEvents run_events;
			run_events.ended = [this](const RunResult& end) {
				run.reset();
				if (end.end.outcome == Outcome::success && !end.output_cut) {
					const auto inspection = parse_inspect(end.output);
					if (inspection && inspection->is_protected && inspection->signature_valid && inspection->fingerprint) {
						result.signer = Signer {
							.name = from_utf8(inspection->signer_name.value_or("")),
							.fingerprint = from_utf8(*inspection->fingerprint),
						};
					}
				}
				end_with(BuildStatus::success);
			};
			auto started = start(std::move(asked), {}, queued_here(std::move(run_events)));
			if (!started) {
				return end_with(BuildStatus::success);
			}
			run = std::move(*started);
		}

		void refuse(const BuildRefusal& refusal) {
			if (ending) {
				return;
			}
			result.refusal = refusal;
			fail(BuildStatus::refused, build_refusal_text(refusal));
		}

		void fail(const BuildStatus status, std::wstring text) {
			// The first outcome stands.
			if (ending) {
				return;
			}
			result.text = std::move(text);
			end_with(status);
		}

		/// Removes the temporary folder, then reports.
		void end_with(const BuildStatus status) {
			if (ending) {
				return;
			}
			ending = true;
			result.status = status;
			wipe_passwords();
			run.reset();
			in_background([folder = std::exchange(temp, nullptr)]() -> Continuation {
				std::optional<fs::path> left;
				if (folder && !folder->remove()) {
					left = folder->path();
				}
				return [left](State& state) {
					if (left) {
						state.result.left_behind.push_back(left->native());
					}
					state.finished = true;
					// Copies: the handler may destroy the Build.
					const auto handler = state.events.finished;
					const BuildResult ended = state.result;
					if (handler) {
						handler(ended);
					}
				};
			});
		}

		void wipe_passwords() {
			key_password.wipe();
			backup_password.wipe();
			backup_repeat.wipe();
		}

		void close() {
			open = false;
			cancel_requested = true;
			// Ends a running packer and waits for it, before its folder is removed.
			run.reset();
			if (worker.joinable()) {
				worker.join();
			}
			wipe_passwords();
			// While the save runs, it holds the folder too and the folder goes when it returns.
			temp.reset();
		}
	};
} // namespace wmprotect_build_detail

export namespace wmprotect {
	/// One protected build. Create, use and destroy it on the owner thread. Destroying it ends the packer, waits for the background work
	/// and removes the temporary files; no event is called after that. A window holds it as a member (and passes a `Post` that queues to
	/// itself), so that it dies with the window.
	class Build {
	  public:
		/// Copies the passwords and starts. Every outcome, also a refusal, arrives later through `events.finished`.
		Build(BuildRequest request, const BuildPasswords& passwords, SaveStep save, BuildEvents events, Post post)
			: state(std::make_shared<wmprotect_build_detail::State>()) {
			const auto refusal = check_build_passwords(passwords, request.backup.has_value());
			state->request = std::move(request);
			state->save = std::move(save);
			state->events = std::move(events);
			state->post = std::move(post);
			state->result.target = state->request.target;
			state->result.backup = state->request.backup;
			state->result.test_key = state->request.engine_key == EngineKey::test;
			if (refusal) {
				wmprotect_build_detail::State::later(state->post, state, [refusal = *refusal](wmprotect_build_detail::State& s) {
					s.refuse(refusal);
				});
				return;
			}
			state->key_password.assign(passwords.key);
			if (state->request.backup) {
				state->backup_password.assign(passwords.backup);
				state->backup_repeat.assign(passwords.backup_repeat);
			}
			state->check();
		}

		~Build() {
			state->close();
		}
		Build(const Build&) = delete;
		Build& operator=(const Build&) = delete;

		/// Asks to stop. `finished` then comes with `cancelled`, or with what had happened already. Does not block. While the map is being
		/// saved it takes effect when the save returns.
		void cancel() {
			if (state->ending) {
				return;
			}
			state->cancel_requested = true;
			if (state->run) {
				state->run->cancel();
			}
		}

		BuildStage stage() const {
			return state->current;
		}

		/// False once `finished` was called (or is being called).
		bool running() const {
			return !state->finished;
		}

	  private:
		std::shared_ptr<wmprotect_build_detail::State> state;
	};
} // namespace wmprotect
