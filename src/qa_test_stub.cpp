#include "qa_test_stub.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

namespace {
constexpr DWORD longest_wait_ms = 30'000;

std::string utf8(const std::wstring_view text) {
	if (text.empty()) {
		return {};
	}
	const int size = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
	std::string result(static_cast<size_t>(size), '\0');
	WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(), size, nullptr, nullptr);
	return result;
}

bool print(const std::string_view bytes) {
	DWORD written = 0;
	return WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr)
		&& written == bytes.size();
}

/// Written beside the target first, so a reader never sees half a file.
void write_file(const std::wstring& path, const std::string& content) {
	const std::wstring part = path + L".part";
	const HANDLE file = CreateFileW(part.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (file == INVALID_HANDLE_VALUE) {
		return;
	}
	DWORD written = 0;
	WriteFile(file, content.data(), static_cast<DWORD>(content.size()), &written, nullptr);
	CloseHandle(file);
	MoveFileExW(part.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING);
}

std::string report(const std::vector<std::wstring>& arguments) {
	std::string text;
	for (const std::wstring& argument : arguments) {
		text += "arg=" + utf8(argument) + "\n";
	}
	std::wstring directory(32'768, L'\0');
	directory.resize(GetCurrentDirectoryW(static_cast<DWORD>(directory.size()), directory.data()));
	text += "cwd=" + utf8(directory) + "\n";

	const HWND console = GetConsoleWindow();
	text += std::string("console_visible=") + (console && IsWindowVisible(console) ? "1" : "0") + "\n";
	DWORD processes[64] {};
	const DWORD count = GetConsoleProcessList(processes, 64);
	text += "console_processes=" + std::to_string(count) + "\n";
	text += "pid=" + std::to_string(GetCurrentProcessId()) + "\n";
	return text;
}
}

int run_qa_test_stub() {
	int count = 0;
	wchar_t** values = CommandLineToArgvW(GetCommandLineW(), &count);
	if (!values) {
		return 2;
	}
	const std::vector<std::wstring> arguments(values + std::min(count, 1), values + count);
	LocalFree(values);

	int failed_prints = 0;
	int exit_code = 0;
	for (const std::wstring& argument : arguments) {
		const size_t equals = argument.find(L'=');
		if (equals == std::wstring::npos) {
			continue;
		}
		const std::wstring command = argument.substr(0, equals);
		const std::wstring value = argument.substr(equals + 1);
		const auto number = [&]() { return wcstoull(value.c_str(), nullptr, 10); };

		if (command == L"report") {
			write_file(value, report(arguments));
		} else if (command == L"print") {
			failed_prints += !print(utf8(value) + "\r\n");
		} else if (command == L"flood") {
			// Every byte value but the two line ends: one very long line of binary data.
			std::string chunk(64 * 1024, '\0');
			for (size_t i = 0; i < chunk.size(); ++i) {
				const char byte = static_cast<char>(i % 256);
				chunk[i] = byte == '\n' || byte == '\r' ? 'n' : byte;
			}
			const unsigned long long chunks = std::min(number(), 1024ull) * 16;
			for (unsigned long long i = 0; i < chunks; ++i) {
				failed_prints += !print(chunk);
			}
		} else if (command == L"sleep") {
			Sleep(static_cast<DWORD>(std::min<unsigned long long>(number(), longest_wait_ms)));
		} else if (command == L"waitfile") {
			for (DWORD waited = 0; waited < longest_wait_ms && GetFileAttributesW(value.c_str()) == INVALID_FILE_ATTRIBUTES; waited += 20) {
				Sleep(20);
			}
		} else if (command == L"waitparent") {
			// Opening fails when the process is gone already.
			if (const HANDLE parent = OpenProcess(SYNCHRONIZE, FALSE, static_cast<DWORD>(number()))) {
				WaitForSingleObject(parent, longest_wait_ms);
				CloseHandle(parent);
			}
		} else if (command == L"mark") {
			write_file(value, "done failed_prints=" + std::to_string(failed_prints) + "\n");
		} else if (command == L"exit") {
			exit_code = static_cast<int>(static_cast<unsigned int>(wcstoll(value.c_str(), nullptr, 10)));
		}
	}
	return exit_code;
}
