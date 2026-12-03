#include "test_launch_process.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QProcess>
#include <QStringDecoder>
#include <QThread>
#include <QTimer>
#include <qt_windows.h>
#include <winver.h>

#include <memory>
#include <utility>

import std;
import TestLaunch;

namespace {
/// The pipe a program prints into. QProcess's own pipes are not used: they buffer a program that prints without a pause in memory, as
/// fast as it prints. Here only the tail is kept.
class OutputPipe {
  public:
	OutputPipe() {
		SECURITY_ATTRIBUTES inherited { sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE };
		if (CreatePipe(&read_end, &write_end, &inherited, 1024 * 1024)) {
			SetHandleInformation(read_end, HANDLE_FLAG_INHERIT, 0);
		}
	}

	~OutputPipe() {
		close_write_end();
		if (read_end) {
			CloseHandle(read_end);
		}
	}

	OutputPipe(const OutputPipe&) = delete;
	OutputPipe& operator=(const OutputPipe&) = delete;

	/// The end the program gets. Null when no pipe could be made: its output then goes nowhere.
	HANDLE program_end() const {
		return write_end;
	}

	/// Called once the program has its own copy.
	void close_write_end() {
		if (write_end) {
			CloseHandle(write_end);
			write_end = nullptr;
		}
	}

	/// Reads what is there now, without waiting. Stops after about `limit` bytes, so a program that never pauses cannot keep the caller.
	void drain(const std::size_t limit = 32 * 1024 * 1024) {
		char buffer[64 * 1024];
		for (std::size_t total = 0; total < limit;) {
			DWORD available = 0;
			DWORD count = 0;
			if (!read_end || !PeekNamedPipe(read_end, nullptr, 0, nullptr, &available, nullptr) || available == 0
				|| !ReadFile(read_end, buffer, std::min<DWORD>(available, sizeof(buffer)), &count, nullptr) || count == 0) {
				return;
			}
			tail.append(std::string_view(buffer, count));
			total += count;
		}
	}

	test_launch::OutputTail tail;

  private:
	HANDLE read_end = nullptr;
	HANDLE write_end = nullptr;
};

/// The thread every test program is started and read on. It and the QProcess of a running program are deliberately never destroyed
/// when HiveWE quits: destroying a running QProcess kills the program.
QThread* program_thread() {
	static QThread* thread = [] {
		auto* started = new QThread;
		started->setObjectName("TestMapProgram");
		started->start();
		// Quit before the application is torn down, so nothing runs on this thread while it is.
		QObject::connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, QCoreApplication::instance(), [started]() {
			started->quit();
			started->wait();
		});
		return started;
	}();
	return thread;
}

/// Programs print UTF-8 or the system code page.
QString decode_output(const std::string& bytes) {
	const QByteArrayView view(bytes.data(), static_cast<qsizetype>(bytes.size()));
	QStringDecoder utf8(QStringDecoder::Utf8, QStringDecoder::Flag::Stateless);
	const QString text = utf8(view);
	return utf8.hasError() ? QString::fromLocal8Bit(view) : text;
}

/// "Access is denied." from QProcess's "Process failed to start: Access is denied.".
QString system_error_text(QString error, const QString& program) {
	if (const QString prefix = "Process failed to start: "; error.startsWith(prefix)) {
		error.remove(0, prefix.size());
	}
	// Windows leaves the file name open in some of its texts ("%1 is not a valid Win32 application.").
	return error.replace("%1", QFileInfo(program).fileName()).trimmed();
}
}

namespace test_launch {
std::optional<ExeVersion> read_exe_version(const std::wstring& program) {
	// A bare name would be looked up in the system folders.
	constexpr DWORD max_resource_bytes = 4 * 1024 * 1024;
	if (!std::filesystem::path(program).is_absolute()) {
		return std::nullopt;
	}
	DWORD ignored = 0;
	const DWORD size = GetFileVersionInfoSizeW(program.c_str(), &ignored);
	if (size == 0 || size > max_resource_bytes) {
		return std::nullopt;
	}
	std::vector<std::byte> data(size);
	if (!GetFileVersionInfoW(program.c_str(), 0, size, data.data())) {
		return std::nullopt;
	}
	void* value = nullptr;
	UINT length = 0;
	if (!VerQueryValueW(data.data(), L"\\", &value, &length) || length < sizeof(VS_FIXEDFILEINFO)) {
		return std::nullopt;
	}
	const VS_FIXEDFILEINFO fixed = *static_cast<const VS_FIXEDFILEINFO*>(value);
	if (fixed.dwSignature != VS_FFI_SIGNATURE) {
		return std::nullopt;
	}
	ExeVersion version {
		.product_name = {},
		.major = HIWORD(fixed.dwProductVersionMS),
		.minor = LOWORD(fixed.dwProductVersionMS),
		.patch = HIWORD(fixed.dwProductVersionLS),
	};

	// The name is stored per language; the first language that has one counts.
	struct Translation {
		WORD language;
		WORD code_page;
	};
	if (VerQueryValueW(data.data(), L"\\VarFileInfo\\Translation", &value, &length)) {
		const auto* translations = static_cast<const Translation*>(value);
		for (UINT i = 0; i < length / sizeof(Translation) && version.product_name.empty(); ++i) {
			const std::wstring key
				= std::format(L"\\StringFileInfo\\{:04x}{:04x}\\ProductName", translations[i].language, translations[i].code_page);
			void* text = nullptr;
			UINT characters = 0;
			if (VerQueryValueW(data.data(), key.c_str(), &text, &characters) && characters > 0) {
				const auto* start = static_cast<const wchar_t*>(text);
				version.product_name.assign(start, std::find(start, start + characters, L'\0'));
			}
		}
	}
	return version;
}

bool fits_code_page(const std::wstring& text, unsigned int code_page) {
	if (text.empty()) {
		return true;
	}
	if (text.size() > static_cast<std::size_t>(std::numeric_limits<int>::max() / 4)) {
		return false;
	}
	if (code_page == CP_ACP) {
		code_page = GetACP();
	}
	// UTF-8 takes neither the flag nor the "used a default character" answer; it only fails for a lone surrogate.
	const bool utf8 = code_page == CP_UTF8;
	const DWORD flags = utf8 ? WC_ERR_INVALID_CHARS : WC_NO_BEST_FIT_CHARS;
	const int length = static_cast<int>(text.size());
	std::string bytes(text.size() * 4, '\0');
	BOOL used_default = FALSE;
	const int written = WideCharToMultiByte(
		code_page, flags, text.data(), length, bytes.data(), static_cast<int>(bytes.size()), nullptr, utf8 ? nullptr : &used_default
	);
	return written > 0 && !used_default;
}

void start_program(
	const QString& program, const QStringList& arguments, const QString& directory, std::function<void(const ProgramEnd&)> ended
) {
	const auto pipe = std::make_shared<OutputPipe>();
	const auto clock = std::make_shared<QElapsedTimer>();

	auto* process = new QProcess;
	process->setProgram(program);
	process->setArguments(arguments);
	process->setWorkingDirectory(directory);
	// No pipes of QProcess: output and error output both go into ours.
	process->setProcessChannelMode(QProcess::ForwardedChannels);
	process->setStandardInputFile(QProcess::nullDevice());
	process->setCreateProcessArgumentsModifier([pipe](QProcess::CreateProcessArguments* create) {
		// Qt only does this when HiveWE has no console. A shared console would show the program's output in it, and closing that window
		// would end both.
		create->flags |= CREATE_NO_WINDOW;
		create->startupInfo->hStdOutput = pipe->program_end();
		create->startupInfo->hStdError = pipe->program_end();
	});

	const auto report = [ended = std::move(ended)](const ProgramEnd& end) {
		QMetaObject::invokeMethod(QCoreApplication::instance(), [ended, end]() { ended(end); }, Qt::QueuedConnection);
	};
	auto* reader = new QTimer(process);
	reader->setInterval(15);

	// All with the process as context: they run on the program thread and go with the process.
	QObject::connect(reader, &QTimer::timeout, process, [pipe]() { pipe->drain(); });
	QObject::connect(process, &QProcess::finished, process, [process, reader, pipe, clock, report](const int exit_code) {
		const std::chrono::milliseconds running(clock->elapsed());
		reader->stop();
		pipe->drain();
		const std::string tail = pipe->tail.text();
		report(ProgramEnd {
			.start_error = {}, .exit_code = exit_code, .running = running, .output = decode_output(tail), .output_bytes = tail
		});
		process->deleteLater();
	});
	QObject::connect(process, &QProcess::errorOccurred, process, [process, reader, program, report](const QProcess::ProcessError error) {
		// Every other error is followed by finished, or the program is still running.
		if (error == QProcess::FailedToStart) {
			reader->stop();
			report(ProgramEnd { .start_error = system_error_text(process->errorString(), program), .output = {} });
			process->deleteLater();
		}
	});

	process->moveToThread(program_thread());
	QMetaObject::invokeMethod(
		process,
		[process, reader, pipe, clock]() {
			reader->start();
			clock->start();
			{
				const std::lock_guard lock(process_start_mutex());
				process->start();
			}
			pipe->close_write_end();
		},
		Qt::QueuedConnection
	);
}
}
