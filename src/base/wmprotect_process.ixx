module;

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

export module WmProtectProcess;

import std;
import TestLaunch;
import WmProtectClient;

namespace fs = std::filesystem;

/// Runs `wmprotect.exe --stdin-args` (.claude/plans/protected_build_plan.md step 3) without Qt: three pipes of its own, the argument
/// line and the passwords on stdin, a Job object that ends the packer with HiveWE, and one run at a time in the whole program. Events are
/// called on threads of the run, never on the thread that started it; `src/menus/wmprotect_process.h` moves them to the GUI thread.
///
/// Passwords: they are taken as views, written once into one UTF-8 buffer of fixed size, sent and then zeroed. They never reach the
/// command line, an argument list, a result, an error text or a log line. Copies the caller holds (QString) are the caller's.

namespace wmprotect_process_detail {
	/// Only one packer runs at a time, in all of HiveWE: runs are not coordinated by the packer (P:499).
	std::atomic<bool> running { false };

	class Handle {
	  public:
		Handle() = default;
		explicit Handle(const HANDLE value) : value(value == INVALID_HANDLE_VALUE ? nullptr : value) {}
		~Handle() {
			close();
		}
		Handle(const Handle&) = delete;
		Handle& operator=(const Handle&) = delete;
		Handle(Handle&& other) noexcept : value(std::exchange(other.value, nullptr)) {}
		Handle& operator=(Handle&& other) noexcept {
			if (this != &other) {
				close();
				value = std::exchange(other.value, nullptr);
			}
			return *this;
		}

		HANDLE get() const {
			return value;
		}
		HANDLE* put() {
			close();
			return &value;
		}
		HANDLE release() {
			return std::exchange(value, nullptr);
		}
		void close() {
			if (value) {
				CloseHandle(value);
				value = nullptr;
			}
		}

	  private:
		HANDLE value = nullptr;
	};

	/// Bytes that are zeroed when sent or dropped. The size is fixed before the first byte is written, so no reallocation leaves a copy.
	class SecretBytes {
	  public:
		SecretBytes() = default;
		~SecretBytes() {
			wipe();
		}
		SecretBytes(const SecretBytes&) = delete;
		SecretBytes& operator=(const SecretBytes&) = delete;

		void reserve(const std::size_t size) {
			bytes.reserve(size);
		}
		void append(const std::string_view text) {
			bytes.insert(bytes.end(), text.begin(), text.end());
		}
		/// Appends the UTF-8 form of an already checked password and LF.
		void append_password(const std::wstring_view password) {
			const std::size_t at = bytes.size();
			const int length = WideCharToMultiByte(
				CP_UTF8, WC_ERR_INVALID_CHARS, password.data(), static_cast<int>(password.size()), nullptr, 0, nullptr, nullptr
			);
			bytes.resize(at + static_cast<std::size_t>(std::max(length, 0)));
			WideCharToMultiByte(
				CP_UTF8, WC_ERR_INVALID_CHARS, password.data(), static_cast<int>(password.size()), bytes.data() + at, length, nullptr, nullptr
			);
			bytes.push_back('\n');
		}
		static std::size_t utf8_size(const std::wstring_view password) {
			return static_cast<std::size_t>(std::max(
				WideCharToMultiByte(
					CP_UTF8, WC_ERR_INVALID_CHARS, password.data(), static_cast<int>(password.size()), nullptr, 0, nullptr, nullptr
				),
				0
			));
		}
		const char* data() const {
			return bytes.data();
		}
		std::size_t size() const {
			return bytes.size();
		}
		void wipe() {
			if (bytes.capacity() != 0) {
				SecureZeroMemory(bytes.data(), bytes.capacity());
			}
			bytes.clear();
		}

	  private:
		std::vector<char> bytes;
	};

	bool equal_ignoring_case(const std::wstring_view a, const std::wstring_view b) {
		return a.size() == b.size()
			&& CompareStringOrdinal(a.data(), static_cast<int>(a.size()), b.data(), static_cast<int>(b.size()), TRUE) == CSTR_EQUAL;
	}

	/// HiveWE's environment without the variables that make every Java runtime read options: a heap dump on out-of-memory would write
	/// the passwords to disk. A double-NUL-ended block for CREATE_UNICODE_ENVIRONMENT.
	std::wstring child_environment() {
		constexpr std::array<std::wstring_view, 3> removed { L"JAVA_TOOL_OPTIONS", L"_JAVA_OPTIONS", L"JDK_JAVA_OPTIONS" };
		std::wstring block;
		wchar_t* const strings = GetEnvironmentStringsW();
		if (strings) {
			for (const wchar_t* entry = strings; *entry; entry += std::wcslen(entry) + 1) {
				const std::wstring_view text(entry);
				// Entries such as "=C:=C:\x" start with "=": the name ends at the next one.
				const std::size_t equals = text.find(L'=', 1);
				const std::wstring_view name = text.substr(0, equals);
				if (std::ranges::any_of(removed, [&](const std::wstring_view r) { return equal_ignoring_case(name, r); })) {
					continue;
				}
				block.append(text);
				block.push_back(L'\0');
			}
			FreeEnvironmentStringsW(strings);
		}
		if (block.empty()) {
			block.push_back(L'\0');
		}
		block.push_back(L'\0');
		return block;
	}

	std::wstring system_error_text(const DWORD error) {
		wchar_t* buffer = nullptr;
		const DWORD length = FormatMessageW(
			FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
			nullptr,
			error,
			0,
			reinterpret_cast<wchar_t*>(&buffer),
			0,
			nullptr
		);
		std::wstring text = length && buffer ? std::wstring(buffer, length) : std::format(L"Windows error {}.", error);
		if (buffer) {
			LocalFree(buffer);
		}
		while (!text.empty() && std::iswspace(text.back())) {
			text.pop_back();
		}
		return text;
	}

	bool is_hex(const wchar_t c) {
		return (c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'f') || (c >= L'A' && c <= L'F');
	}
} // namespace wmprotect_process_detail

export namespace wmprotect {
	/// The exit code a run gets when HiveWE ends it (cancel, timeout, HiveWE closing). Outside the packer's 0 to 6.
	inline constexpr DWORD killed_exit_code = 0xC000013A;
	/// The most stdout that is kept for a JSON answer. `pack` prints only progress lines.
	inline constexpr std::size_t max_output_bytes = 1024 * 1024;
	/// Progress is passed on at most this often, however fast the packer prints.
	inline constexpr std::chrono::milliseconds progress_interval { 100 };

	/// One run of the packer. Build it with the functions below, which fill in the arguments, the number of passwords and the outputs.
	struct RunRequest {
		fs::path packer;
		Command command = Command::version;
		std::vector<std::wstring> arguments;
		std::size_t password_count = 0;
		/// Files the run may replace. Each must be missing or a protected WarMash file, else nothing is started. Their
		/// "<name>.wmprotect-<16 hex>.tmp" files are removed after HiveWE ended the run.
		std::vector<fs::path> replaced_outputs;
		/// Files the run creates. Each must be missing, else nothing is started.
		std::vector<fs::path> new_outputs;
		/// Of `restore`: must be missing or an empty folder, else nothing is started. After HiveWE or someone else ended the run, the
		/// "wmprotect-<16 hex>.tmp" files below it are removed; the files already restored stay.
		fs::path restore_folder;
		/// Zero: no time limit.
		std::chrono::milliseconds timeout { 0 };
		/// Neither HiveWE's exit nor the destruction of the Run ends the packer (the destructor then waits for it): only cancel() and the
		/// timeout do. For `keygen`: a killed one can leave an empty or complete key file behind (plan G10).
		bool outlives_hivewe = false;
	};

	RunRequest version_request(const fs::path& packer, const std::chrono::milliseconds timeout) {
		return { .packer = packer, .command = Command::version, .arguments = version_arguments(), .timeout = timeout };
	}

	/// Passwords: the key password; with a backup also the backup password twice.
	RunRequest pack_request(const fs::path& packer, const PackRequest& pack) {
		RunRequest request { .packer = packer, .command = Command::pack, .arguments = pack_arguments(pack) };
		request.password_count = pack.backup ? 3 : 1;
		request.replaced_outputs.push_back(pack.target);
		if (pack.backup) {
			request.replaced_outputs.push_back(*pack.backup);
		}
		return request;
	}

	/// Passwords: the backup password.
	RunRequest restore_request(const fs::path& packer, const fs::path& backup, const fs::path& folder) {
		RunRequest request { .packer = packer, .command = Command::restore, .arguments = restore_arguments(backup, folder) };
		request.password_count = 1;
		request.restore_folder = folder;
		return request;
	}

	/// Passwords: the new key password twice.
	RunRequest keygen_request(const fs::path& packer, const fs::path& key_file, const std::wstring_view display_name) {
		return {
			.packer = packer,
			.command = Command::keygen,
			.arguments = keygen_arguments(key_file, display_name),
			.password_count = 2,
			.new_outputs = { key_file },
			.outlives_hivewe = true,
		};
	}

	RunRequest inspect_request(const fs::path& packer, const fs::path& file) {
		return { .packer = packer, .command = Command::inspect, .arguments = inspect_arguments(file) };
	}

	RunRequest fingerprint_request(const fs::path& packer, const fs::path& key_file) {
		return { .packer = packer, .command = Command::fingerprint, .arguments = fingerprint_arguments(key_file) };
	}

	RunRequest project_init_request(const fs::path& packer, const fs::path& project_file) {
		return {
			.packer = packer,
			.command = Command::project_init,
			.arguments = project_init_arguments(project_file),
			.new_outputs = { project_file },
		};
	}

	RunRequest verify_request(const fs::path& packer, const fs::path& file) {
		return { .packer = packer, .command = Command::verify, .arguments = verify_arguments(file) };
	}

	/// Why `start` started nothing. Decided without looking at the disk.
	enum class Refusal { busy, packer, argument, password_count, password };

	struct StartRefusal {
		Refusal reason = Refusal::busy;
		std::optional<PackerProblem> packer;
		std::optional<ArgumentProblem> argument;
		std::optional<PasswordProblem> password;
		/// Which password, from 0, for Refusal::password.
		std::size_t password_index = 0;
	};

	std::wstring refusal_text(const StartRefusal& refusal) {
		switch (refusal.reason) {
			case Refusal::busy:
				return L"wmprotect is already running. Wait until it has finished.";
			case Refusal::packer:
				if (refusal.packer == PackerProblem::not_set) {
					return L"wmprotect not found. Choose wmprotect.exe or set up WarMash first.";
				}
				if (refusal.packer == PackerProblem::command_too_long) {
					return L"The path of wmprotect.exe is too long to start it.";
				}
				if (refusal.packer == PackerProblem::folder_semicolon) {
					return std::wstring(folder_semicolon_text);
				}
				return L"Only a file named wmprotect.exe on a drive letter can be used as wmprotect.";
			case Refusal::argument:
				if (refusal.argument == ArgumentProblem::too_long) {
					return L"The paths are too long for wmprotect.";
				}
				return L"A path contains characters that cannot be passed to wmprotect.";
			case Refusal::password_count:
				return L"Internal error: wrong number of passwords for wmprotect.";
			case Refusal::password:
				switch (refusal.password.value_or(PasswordProblem::empty)) {
					case PasswordProblem::empty:
						return L"The password is empty.";
					case PasswordProblem::line_break_or_nul:
						return L"The password must not contain a line break.";
					case PasswordProblem::lone_surrogate:
						return L"The password contains a character that cannot be sent.";
					case PasswordProblem::too_long:
						return L"The password is longer than 1024 bytes.";
				}
		}
		return {};
	}

	/// Why a started run never reached the packer. Found on the run's thread, because these look at the disk.
	enum class StartFailure { none, packer_not_found, output_exists, cannot_create_pipe, cannot_start, cannot_contain };

	struct RunResult {
		StartFailure start_failure = StartFailure::none;
		/// For output_exists.
		fs::path refused_output;
		/// What the user is told (also for start failures). Empty for success.
		RunEnd end;
		int exit_code = 0;
		/// HiveWE ended the run: cancel(), the timeout, or the Run was destroyed.
		bool cancelled = false;
		bool timed_out = false;
		/// The packer stopped reading stdin before every line arrived (it exited early or was ended).
		bool stdin_incomplete = false;
		std::optional<Message> error;
		std::vector<Message> warnings;
		/// The other stderr lines, at most 8 KiB, for "Details".
		std::wstring details;
		/// stdout, at most max_output_bytes.
		std::string output;
		bool output_cut = false;
		std::optional<Progress> progress;
		/// Temporary files of the outputs removed after HiveWE ended the run, and those that could not be.
		std::vector<fs::path> temp_files_removed;
		std::vector<fs::path> temp_files_left;
	};

	struct RunEvents {
		/// Called on a thread of the run, at most every progress_interval, only when the progress changed.
		std::function<void(const Progress&)> progress;
		/// Called once on the run's thread when everything is over, after the next run may start. Not called when the Run is destroyed
		/// first.
		std::function<void(const RunResult&)> ended;
		/// Set by `queued`: the Run's destructor closes it, so calls queued for another thread are dropped from then on.
		std::shared_ptr<std::atomic<bool>> open;
	};

	/// Events that hand every call to `post`, which runs it later on another thread (the GUI thread). A call that runs after the Run was
	/// destroyed is dropped, also when it was queued before. The Run must be destroyed on the thread that runs the calls, or a call that
	/// has just passed the check can still run while it is destroyed.
	RunEvents queued(RunEvents events, std::function<void(std::function<void()>)> post) {
		auto open = std::make_shared<std::atomic<bool>>(true);
		RunEvents result { .open = open };
		if (events.progress) {
			result.progress = [open, post, progress = std::move(events.progress)](const Progress& value) {
				post([open, progress, value]() {
					if (*open) {
						progress(value);
					}
				});
			};
		}
		if (events.ended) {
			result.ended = [open, post, ended = std::move(events.ended)](const RunResult& end) {
				post([open, ended, end]() {
					if (*open) {
						ended(end);
					}
				});
			};
		}
		return result;
	}

	/// Whether `name` is a temporary file the packer writes next to an output named `output_name`: "<output_name>.wmprotect-<16 hex>.tmp"
	/// (spec "Output files and cancel"). Case of the output name is ignored, as Windows does.
	bool is_output_temp_name(const std::wstring_view output_name, const std::wstring_view name) {
		constexpr std::wstring_view middle = L".wmprotect-";
		constexpr std::wstring_view end = L".tmp";
		if (output_name.empty() || name.size() != output_name.size() + middle.size() + 16 + end.size()) {
			return false;
		}
		const std::wstring_view hex = name.substr(output_name.size() + middle.size(), 16);
		return wmprotect_process_detail::equal_ignoring_case(name.substr(0, output_name.size()), output_name)
			&& wmprotect_process_detail::equal_ignoring_case(name.substr(output_name.size(), middle.size()), middle)
			&& std::ranges::all_of(hex, wmprotect_process_detail::is_hex)
			&& wmprotect_process_detail::equal_ignoring_case(name.substr(name.size() - end.size()), end);
	}

	/// Whether `name` is a temporary file `restore` writes in the folder of the file it restores: "wmprotect-<16 hex>.tmp".
	bool is_restore_temp_name(const std::wstring_view name) {
		constexpr std::wstring_view start = L"wmprotect-";
		constexpr std::wstring_view end = L".tmp";
		return name.size() == start.size() + 16 + end.size()
			&& wmprotect_process_detail::equal_ignoring_case(name.substr(0, start.size()), start)
			&& std::ranges::all_of(name.substr(start.size(), 16), wmprotect_process_detail::is_hex)
			&& wmprotect_process_detail::equal_ignoring_case(name.substr(name.size() - end.size()), end);
	}

	/// Removes one temporary file. True when it is gone, also when it was gone already. Waits at most until `deadline` for whoever still
	/// holds it; any other failure is final at once.
	bool remove_when_free(const fs::path& path, const std::chrono::steady_clock::time_point deadline) {
		while (true) {
			std::error_code ec;
			fs::remove(path, ec);
			if (!ec) {
				return true;
			}
			const bool held =
				ec.value() == ERROR_SHARING_VIOLATION || ec.value() == ERROR_ACCESS_DENIED || ec.value() == ERROR_LOCK_VIOLATION;
			if (!held || std::chrono::steady_clock::now() >= deadline) {
				return false;
			}
			std::this_thread::sleep_for(std::chrono::milliseconds(20));
		}
	}
} // namespace wmprotect

namespace wmprotect_process_detail {
	using wmprotect::Outcome;
	using wmprotect::RunResult;
	using wmprotect::StartFailure;

	struct State {
		wmprotect::RunRequest request;
		wmprotect::RunEvents events;
		SecretBytes stdin_bytes;

		std::mutex mutex;
		std::condition_variable ended;
		// Guarded by `mutex`.
		HANDLE job = nullptr;
		bool cancel_requested = false;
		bool abandoned = false;
		bool finished = false;
	};

	void terminate_job(State& state) {
		const std::lock_guard lock(state.mutex);
		if (state.job) {
			TerminateJobObject(state.job, wmprotect::killed_exit_code);
		}
	}

	void close_job(State& state) {
		const std::lock_guard lock(state.mutex);
		if (state.job) {
			CloseHandle(state.job);
			state.job = nullptr;
		}
	}

	bool is_abandoned(State& state) {
		const std::lock_guard lock(state.mutex);
		return state.abandoned;
	}

	/// Waits, at most `limit`, until no process of the job is left: TerminateJobObject returns before they are gone, and one of them
	/// (the Java runtime below the launcher) can still hold a temporary file. Returns at once when the job is closed already (the Run
	/// was destroyed: then only the packer's own process was waited for).
	void wait_for_job_processes(State& state, const std::chrono::milliseconds limit) {
		const auto deadline = std::chrono::steady_clock::now() + limit;
		while (true) {
			bool empty = true;
			{
				const std::lock_guard lock(state.mutex);
				JOBOBJECT_BASIC_ACCOUNTING_INFORMATION accounting {};
				if (state.job
					&& QueryInformationJobObject(state.job, JobObjectBasicAccountingInformation, &accounting, sizeof(accounting), nullptr)) {
					empty = accounting.ActiveProcesses == 0;
				}
			}
			if (empty || std::chrono::steady_clock::now() >= deadline) {
				return;
			}
			std::this_thread::sleep_for(std::chrono::milliseconds(10));
		}
	}

	/// A thread that reads or writes one pipe until it ends. `finish` waits for it; a call that still blocks after `grace` (a stranger
	/// holds the other end of the pipe) is cancelled.
	class PipeThread {
	  public:
		explicit PipeThread(std::function<void()> body)
			: thread([this, body = std::move(body)]() {
				  body();
				  done = true;
			  }) {}
		~PipeThread() {
			finish(std::chrono::milliseconds(0));
		}
		PipeThread(const PipeThread&) = delete;
		PipeThread& operator=(const PipeThread&) = delete;

		void finish(const std::chrono::milliseconds grace) {
			if (!thread.joinable()) {
				return;
			}
			const auto deadline = std::chrono::steady_clock::now() + grace;
			while (!done && std::chrono::steady_clock::now() < deadline) {
				std::this_thread::sleep_for(std::chrono::milliseconds(5));
			}
			while (!done) {
				CancelSynchronousIo(thread.native_handle());
				std::this_thread::sleep_for(std::chrono::milliseconds(5));
			}
			thread.join();
		}

	  private:
		std::atomic<bool> done { false };
		std::thread thread;
	};

	/// Removes "<output>.wmprotect-<16 hex>.tmp" next to each output: plain files only, no links or other reparse points, no folders,
	/// nothing in subfolders. Called only when no packer of HiveWE runs.
	void remove_temp_files(const std::vector<fs::path>& outputs, RunResult& result) {
		// A job counts a process as ended before Windows has closed its handles, so a file can stay held for a moment longer.
		const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
		for (const fs::path& output : outputs) {
			const std::wstring name = output.filename().native();
			std::error_code ec;
			for (fs::directory_iterator entry(output.parent_path(), ec), end; !ec && entry != end; entry.increment(ec)) {
				const fs::path& path = entry->path();
				if (!wmprotect::is_output_temp_name(name, path.filename().native())) {
					continue;
				}
				std::error_code status_error;
				const DWORD attributes = GetFileAttributesW(path.c_str());
				if (fs::symlink_status(path, status_error).type() != fs::file_type::regular || attributes == INVALID_FILE_ATTRIBUTES
					|| (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
					continue;
				}
				if (wmprotect::remove_when_free(path, deadline)) {
					result.temp_files_removed.push_back(path);
				} else {
					result.temp_files_left.push_back(path);
				}
			}
		}
	}

	/// Removes the restore temporary files below `folder`: plain files only, and never through a link or junction.
	void remove_restore_temp_files(const fs::path& folder, RunResult& result) {
		const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
		std::vector<fs::path> found;
		std::error_code ec;
		for (fs::recursive_directory_iterator entry(folder, ec), end; !ec && entry != end; entry.increment(ec)) {
			const DWORD attributes = GetFileAttributesW(entry->path().c_str());
			if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
				entry.disable_recursion_pending();
			} else if (!(attributes & FILE_ATTRIBUTE_DIRECTORY) && wmprotect::is_restore_temp_name(entry->path().filename().native())) {
				found.push_back(entry->path());
			}
		}
		for (const fs::path& path : found) {
			if (wmprotect::remove_when_free(path, deadline)) {
				result.temp_files_removed.push_back(path);
			} else {
				result.temp_files_left.push_back(path);
			}
		}
	}

	void execute(State& state, RunResult& result) {
		const wmprotect::RunRequest& request = state.request;
		const auto fail = [&](const StartFailure failure, std::wstring text) {
			result.start_failure = failure;
			result.end = { Outcome::did_not_start, std::move(text) };
		};
		// A destroyed Run starts nothing and looks at no disk (a path on an offline share can block for about 21 s). A check that is
		// already running when it is destroyed still blocks its destructor until it returns.
		constexpr std::wstring_view abandoned_text = L"wmprotect was not started.";
		if (is_abandoned(state)) {
			return fail(StartFailure::cannot_start, std::wstring(abandoned_text));
		}

		if (!test_launch::program_exists(request.packer)) {
			return fail(StartFailure::packer_not_found, std::format(L"wmprotect.exe was not found: {}", request.packer.native()));
		}
		for (const fs::path& output : request.replaced_outputs) {
			if (const auto problem = wmprotect::replace_problem(output)) {
				result.refused_output = output;
				return fail(
					StartFailure::output_exists,
					problem == wmprotect::PathProblem::cannot_read
						? std::format(L"{} cannot be read. It may be in use, for example by WarMash. Close it and try again.", output.native())
						: std::format(L"{} is not a protected WarMash file. HiveWE does not replace it: choose another file name.", output.native())
				);
			}
		}
		for (const fs::path& output : request.new_outputs) {
			std::error_code ec;
			if (fs::symlink_status(output, ec).type() != fs::file_type::not_found) {
				result.refused_output = output;
				return fail(StartFailure::output_exists, std::format(L"{} already exists. Choose another file name.", output.native()));
			}
		}

		if (!request.restore_folder.empty()) {
			std::error_code ec;
			const fs::file_status status = fs::status(request.restore_folder, ec);
			const bool usable = status.type() == fs::file_type::not_found
				|| (fs::is_directory(status) && fs::is_empty(request.restore_folder, ec) && !ec);
			if (!usable) {
				result.refused_output = request.restore_folder;
				return fail(StartFailure::output_exists, L"This folder is not empty. Choose a new or empty folder.");
			}
		}

		// Created without inheritance. The three ends the packer gets become inheritable only while process_start_mutex is held, and
		// HiveWE's copies of them are closed before it is released.
		Handle stdin_read;
		Handle stdin_write;
		Handle stdout_read;
		Handle stdout_write;
		Handle stderr_read;
		Handle stderr_write;
		if (!CreatePipe(stdin_read.put(), stdin_write.put(), nullptr, 0) || !CreatePipe(stdout_read.put(), stdout_write.put(), nullptr, 64 * 1024)
			|| !CreatePipe(stderr_read.put(), stderr_write.put(), nullptr, 64 * 1024)) {
			return fail(StartFailure::cannot_create_pipe, L"wmprotect could not be started: " + system_error_text(GetLastError()));
		}

		Handle job(CreateJobObjectW(nullptr, nullptr));
		JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits {};
		// Kill on close: when HiveWE ends, Windows closes the handle and ends the packer. No crash dialog for a packer that crashes.
		limits.BasicLimitInformation.LimitFlags =
			JOB_OBJECT_LIMIT_DIE_ON_UNHANDLED_EXCEPTION | (request.outlives_hivewe ? 0 : JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE);
		if (!job.get() || !SetInformationJobObject(job.get(), JobObjectExtendedLimitInformation, &limits, sizeof(limits))) {
			return fail(StartFailure::cannot_contain, L"wmprotect could not be started: " + system_error_text(GetLastError()));
		}

		SIZE_T list_size = 0;
		InitializeProcThreadAttributeList(nullptr, 1, 0, &list_size);
		std::vector<std::byte> list_storage(list_size);
		auto* const list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(list_storage.data());
		if (!InitializeProcThreadAttributeList(list, 1, 0, &list_size)) {
			return fail(StartFailure::cannot_start, L"wmprotect could not be started: " + system_error_text(GetLastError()));
		}
		std::array<HANDLE, 3> inherited { stdin_read.get(), stdout_write.get(), stderr_write.get() };
		if (!UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherited.data(), sizeof(inherited), nullptr, nullptr)) {
			const DWORD error = GetLastError();
			DeleteProcThreadAttributeList(list);
			return fail(StartFailure::cannot_start, L"wmprotect could not be started: " + system_error_text(error));
		}

		STARTUPINFOEXW startup {};
		startup.StartupInfo.cb = sizeof(startup);
		startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
		startup.StartupInfo.hStdInput = stdin_read.get();
		startup.StartupInfo.hStdOutput = stdout_write.get();
		startup.StartupInfo.hStdError = stderr_write.get();
		startup.lpAttributeList = list;

		// The path holds no quote (is_packer_path_allowed) and ends in "wmprotect.exe", so quoting it is enough.
		std::wstring command_line = std::format(L"\"{}\" {}", request.packer.native(), wmprotect::stdin_args_option);
		std::wstring environment = child_environment();
		const std::wstring directory = request.packer.parent_path().native();
		PROCESS_INFORMATION started {};
		BOOL created = FALSE;
		DWORD error = 0;
		if (is_abandoned(state)) {
			DeleteProcThreadAttributeList(list);
			return fail(StartFailure::cannot_start, std::wstring(abandoned_text));
		}
		{
			const std::lock_guard lock(test_launch::process_start_mutex());
			for (const HANDLE handle : inherited) {
				SetHandleInformation(handle, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
			}
			created = CreateProcessW(
				request.packer.c_str(),
				command_line.data(),
				nullptr,
				nullptr,
				TRUE,
				CREATE_NO_WINDOW | CREATE_SUSPENDED | CREATE_UNICODE_ENVIRONMENT | EXTENDED_STARTUPINFO_PRESENT,
				environment.data(),
				directory.c_str(),
				&startup.StartupInfo,
				&started
			);
			error = GetLastError();
			stdin_read.close();
			stdout_write.close();
			stderr_write.close();
		}
		DeleteProcThreadAttributeList(list);
		if (!created) {
			return fail(StartFailure::cannot_start, L"wmprotect could not be started: " + system_error_text(error));
		}
		Handle process(started.hProcess);
		Handle main_thread(started.hThread);

		if (!AssignProcessToJobObject(job.get(), process.get())) {
			error = GetLastError();
			TerminateProcess(process.get(), wmprotect::killed_exit_code);
			WaitForSingleObject(process.get(), 5000);
			return fail(StartFailure::cannot_contain, L"wmprotect could not be started: " + system_error_text(error));
		}
		{
			const std::lock_guard lock(state.mutex);
			if (state.cancel_requested || (state.abandoned && !request.outlives_hivewe)) {
				TerminateJobObject(job.get(), wmprotect::killed_exit_code);
			}
			state.job = job.release();
		}
		ResumeThread(main_thread.get());
		main_thread.close();

		std::string output;
		bool output_cut = false;
		wmprotect::ProgressReader progress;
		wmprotect::StderrReader errors;
		bool stdin_complete = false;
		PipeThread writer([&]() {
			std::size_t at = 0;
			while (at < state.stdin_bytes.size()) {
				DWORD written = 0;
				const auto chunk = static_cast<DWORD>(std::min<std::size_t>(state.stdin_bytes.size() - at, 64 * 1024));
				if (!WriteFile(stdin_write.get(), state.stdin_bytes.data() + at, chunk, &written, nullptr) || written == 0) {
					break;
				}
				at += written;
			}
			stdin_complete = at == state.stdin_bytes.size();
			state.stdin_bytes.wipe();
			stdin_write.close();
		});
		PipeThread output_reader([&]() {
			std::vector<char> buffer(64 * 1024);
			std::optional<wmprotect::Progress> sent;
			auto sent_at = std::chrono::steady_clock::time_point {};
			DWORD count = 0;
			while (ReadFile(stdout_read.get(), buffer.data(), static_cast<DWORD>(buffer.size()), &count, nullptr) && count != 0) {
				const std::string_view chunk(buffer.data(), count);
				const std::size_t kept = std::min(chunk.size(), wmprotect::max_output_bytes - output.size());
				output.append(chunk.substr(0, kept));
				output_cut = output_cut || kept < chunk.size();
				progress.feed(chunk);
				const auto& latest = progress.latest();
				const auto now = std::chrono::steady_clock::now();
				if (latest && state.events.progress && (!sent || sent->done != latest->done || sent->total != latest->total)
					&& now - sent_at >= wmprotect::progress_interval && !is_abandoned(state)) {
					sent = latest;
					sent_at = now;
					try {
						state.events.progress(*latest);
					} catch (...) {
						std::println("wmprotect: the progress handler threw");
					}
				}
			}
		});
		PipeThread error_reader([&]() {
			std::vector<char> buffer(64 * 1024);
			DWORD count = 0;
			while (ReadFile(stderr_read.get(), buffer.data(), static_cast<DWORD>(buffer.size()), &count, nullptr) && count != 0) {
				errors.feed(std::string_view(buffer.data(), count));
			}
		});

		bool timed_out = false;
		const DWORD limit = request.timeout.count() > 0
			? static_cast<DWORD>(std::min<std::chrono::milliseconds::rep>(request.timeout.count(), INFINITE - 1))
			: INFINITE;
		if (WaitForSingleObject(process.get(), limit) == WAIT_TIMEOUT) {
			timed_out = true;
			terminate_job(state);
			if (WaitForSingleObject(process.get(), 10'000) == WAIT_TIMEOUT) {
				TerminateProcess(process.get(), wmprotect::killed_exit_code);
				WaitForSingleObject(process.get(), INFINITE);
			}
		}
		DWORD exit_code = 0;
		GetExitCodeProcess(process.get(), &exit_code);
		// Whatever the packer left running goes too, so nothing holds the pipes or the temporary files.
		terminate_job(state);
		writer.finish(std::chrono::seconds(2));
		output_reader.finish(std::chrono::seconds(2));
		error_reader.finish(std::chrono::seconds(2));
		errors.finish();

		bool cancel_requested = false;
		bool abandoned = false;
		{
			const std::lock_guard lock(state.mutex);
			cancel_requested = state.cancel_requested;
			abandoned = state.abandoned;
		}
		result.exit_code = static_cast<int>(exit_code);
		result.timed_out = timed_out;
		result.cancelled = !timed_out
			&& ((abandoned && !request.outlives_hivewe) || (cancel_requested && exit_code == wmprotect::killed_exit_code));
		result.stdin_incomplete = !stdin_complete;
		result.error = errors.error();
		result.warnings = errors.warnings();
		result.details = errors.details();
		result.output = std::move(output);
		result.output_cut = output_cut;
		result.progress = progress.latest();
		if (timed_out || result.cancelled) {
			result.end = { Outcome::stopped, timed_out ? L"wmprotect did not finish in time and was stopped." : L"wmprotect was stopped." };
			wait_for_job_processes(state, std::chrono::seconds(5));
			remove_temp_files(request.replaced_outputs, result);
		} else {
			result.end = wmprotect::describe_end(request.command, result.exit_code, result.error ? result.error->code : std::string());
		}
		// A packer that fails by itself removes what it wrote; one that was ended cannot.
		if (!request.restore_folder.empty() && result.end.outcome == Outcome::stopped) {
			wait_for_job_processes(state, std::chrono::seconds(5));
			remove_restore_temp_files(request.restore_folder, result);
		}
		close_job(state);
	}

	void run(const std::shared_ptr<State> shared) {
		State& state = *shared;
		RunResult result;
		try {
			execute(state, result);
		} catch (const std::exception& e) {
			std::println("wmprotect run failed: {}", e.what());
			terminate_job(state);
			close_job(state);
			result.start_failure = StartFailure::cannot_start;
			result.end = { Outcome::did_not_start, L"wmprotect could not be run." };
		}
		state.stdin_bytes.wipe();
		running = false;
		if (!is_abandoned(state) && state.events.ended) {
			try {
				state.events.ended(result);
			} catch (...) {
				std::println("wmprotect: the end handler threw");
			}
		}
		{
			const std::lock_guard lock(state.mutex);
			state.finished = true;
		}
		state.ended.notify_all();
	}
} // namespace wmprotect_process_detail

export namespace wmprotect {
	/// A started run. Destroying it ends the packer the way HiveWE's exit does (the Job object is closed) and waits for the run's threads;
	/// no event is called after that. Never destroy it from inside one of its own events.
	class Run {
	  public:
		/// Use `start`.
		explicit Run(std::shared_ptr<wmprotect_process_detail::State> started) : state(std::move(started)) {
			thread = std::thread(wmprotect_process_detail::run, state);
		}

		~Run() {
			if (state->events.open) {
				*state->events.open = false;
			}
			{
				const std::lock_guard lock(state->mutex);
				state->abandoned = true;
				// Not TerminateJobObject: closing the last handle is what ends the packer when HiveWE exits, and this tests it.
				if (state->job) {
					CloseHandle(state->job);
					state->job = nullptr;
				}
			}
			if (thread.joinable()) {
				if (thread.get_id() == std::this_thread::get_id()) {
					thread.detach();
				} else {
					thread.join();
				}
			}
		}

		Run(const Run&) = delete;
		Run& operator=(const Run&) = delete;

		/// Ends the packer and everything it started. The run then removes the outputs' temporary files and ends with `cancelled`.
		/// Harmless when the run has ended already.
		void cancel() {
			const std::lock_guard lock(state->mutex);
			state->cancel_requested = true;
			if (state->job) {
				TerminateJobObject(state->job, killed_exit_code);
			}
		}

		/// True once the run is over and `ended` was called.
		bool wait_for(const std::chrono::milliseconds time) const {
			std::unique_lock lock(state->mutex);
			return state->ended.wait_for(lock, time, [this]() { return state->finished; });
		}

	  private:
		std::shared_ptr<wmprotect_process_detail::State> state;
		std::thread thread;
	};

	/// Starts the packer as `"<packer>" --stdin-args` with no shell, no console window and no inherited handles except its three pipes.
	/// stdin gets the argument line, then the passwords (LF, UTF-8, no BOM), and is closed. Refuses at once, without a process, when
	/// another run is going on or a value cannot be sent; problems found on disk come back through `ended`.
	std::expected<std::unique_ptr<Run>, StartRefusal>
	start(RunRequest request, const std::span<const std::wstring_view> passwords, RunEvents events) {
		namespace detail = wmprotect_process_detail;
		const auto refuse = [](StartRefusal refusal) { return std::unexpected(std::move(refusal)); };

		if (request.packer.empty()) {
			return refuse({ .reason = Refusal::packer, .packer = PackerProblem::not_set });
		}
		// The command line is "<packer>" --stdin-args.
		if (request.packer.native().size() + 3 + stdin_args_option.size() >= test_launch::command_line_limit) {
			return refuse({ .reason = Refusal::packer, .packer = PackerProblem::command_too_long });
		}
		if (!is_packer_path_allowed(request.packer)) {
			const bool semicolon = request.packer.native().contains(L';');
			return refuse({ .reason = Refusal::packer, .packer = semicolon ? PackerProblem::folder_semicolon : PackerProblem::not_allowed });
		}
		const auto line = argument_line(request.arguments);
		if (!line) {
			return refuse({ .reason = Refusal::argument, .argument = line.error() });
		}
		if (passwords.size() != request.password_count) {
			return refuse({ .reason = Refusal::password_count });
		}
		for (std::size_t i = 0; i < passwords.size(); ++i) {
			if (const auto problem = check_password(passwords[i])) {
				return refuse({ .reason = Refusal::password, .password = *problem, .password_index = i });
			}
		}
		if (bool idle = false; !detail::running.compare_exchange_strong(idle, true)) {
			return refuse({ .reason = Refusal::busy });
		}

		try {
			auto state = std::make_shared<detail::State>();
			std::size_t size = line->size() + 1;
			for (const std::wstring_view password : passwords) {
				size += detail::SecretBytes::utf8_size(password) + 1;
			}
			state->stdin_bytes.reserve(size);
			state->stdin_bytes.append(*line);
			state->stdin_bytes.append("\n");
			for (const std::wstring_view password : passwords) {
				state->stdin_bytes.append_password(password);
			}
			state->request = std::move(request);
			state->events = std::move(events);
			return std::make_unique<Run>(std::move(state));
		} catch (...) {
			detail::running = false;
			throw;
		}
	}
} // namespace wmprotect
