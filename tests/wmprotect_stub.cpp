// A stand-in for wmprotect.exe in tests/wmprotect_process_test.cpp. The tests copy it as "wmprotect.exe" into a temporary folder. Its
// script is "<own path>.script" (UTF-8, one command per line, run in order); it appends what it saw to "<own path>.report". It opens no
// window, makes no sound and writes only next to itself or to paths its script names.
//   cmdline            report "cmdline=<the command line>"
//   env=<NAME>         report "env NAME=<value>" or "env NAME absent"
//   pid                report "pid=<process id>"
//   stdin              read stdin to its end into "<own path>.stdin", report "stdin_eof"
//   out=<text>         print a line to stdout; err=<text> the same to stderr
//   flood_out=<MiB>    print that much without any line end to stdout; flood_err=<MiB> to stderr
//   progress=<n>       print "progress i n" for i = 1..n
//   peek               look at every pipe handle this process has and append what can be read from it without reading to
//                      "<own path>.peek"; report "pipes=<count>"
//   sleep=<ms>         wait
//   waitfile=<path>    wait until the file exists, 60 s at most
//   mark=<path>        create the file
//   holdchild=<path>   start a copy of this program that creates the file, keeps it open without sharing and waits 60 s; returns
//                      once the copy holds it (it writes "<path>.held")
//   exit=<code>        stop with that exit code (the default is 0)
// For tests/wmprotect_build_test.cpp, whose runs are `pack` and then `inspect` of the same program:
//   oninspect=<text>   read stdin to its end; for `inspect` create "<own path>.inspected", print the text and stop with 0, otherwise
//                      keep stdin as "stdin" does
//   liststage          write the files of the folder `pack` was given to "<own path>.stage", one relative UTF-8 path per line
//   holdstage=<name>   "holdchild" for the file <name> in that folder
//   copy=<from>|<to>   copy a file
//   mkdir=<path>       create the folder (its parent must exist)
// For the setup checks, which run several commands of the same program: when "<own path>.commands" exists, the argument line is read from
// stdin first, and "<own path>.script.<command>" (for example ".script.--version"), when there, is run instead of "<own path>.script".
// "stdin" and "oninspect" still keep the whole stdin, and "<own path>.started.<command>" is appended to for every such run.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace {
	std::wstring own_path() {
		std::wstring path(32768, L'\0');
		path.resize(GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size())));
		return path;
	}

	std::string to_utf8(const std::wstring& text) {
		if (text.empty()) {
			return {};
		}
		std::string out(WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr), '\0');
		WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), static_cast<int>(out.size()), nullptr, nullptr);
		return out;
	}

	std::wstring from_utf8(const std::string& text) {
		if (text.empty()) {
			return {};
		}
		std::wstring out(MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0), L'\0');
		MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), static_cast<int>(out.size()));
		return out;
	}

	void report(const std::wstring& self, const std::string& line) {
		std::ofstream file(self + L".report", std::ios::binary | std::ios::app);
		file << line << '\n';
	}

	void write_all(const HANDLE handle, const std::string& bytes) {
		std::size_t at = 0;
		while (at < bytes.size()) {
			DWORD written = 0;
			if (!WriteFile(handle, bytes.data() + at, static_cast<DWORD>(bytes.size() - at), &written, nullptr) || written == 0) {
				return;
			}
			at += written;
		}
	}

	void flood(const HANDLE handle, const unsigned long long mebibytes) {
		const std::string chunk(1024 * 1024, 'x');
		for (unsigned long long i = 0; i < mebibytes; ++i) {
			write_all(handle, chunk);
		}
	}

	void peek(const std::wstring& self) {
		int pipes = 0;
		std::ofstream file(self + L".peek", std::ios::binary | std::ios::trunc);
		for (std::uintptr_t value = 4; value < 0x10000; value += 4) {
			const auto handle = reinterpret_cast<HANDLE>(value);
			DWORD flags = 0;
			if (!GetHandleInformation(handle, &flags) || GetFileType(handle) != FILE_TYPE_PIPE) {
				continue;
			}
			++pipes;
			char buffer[4096];
			DWORD read = 0;
			DWORD available = 0;
			if (PeekNamedPipe(handle, buffer, sizeof(buffer), &read, &available, nullptr) && read > 0) {
				file.write(buffer, read);
			}
		}
		report(self, "pipes=" + std::to_string(pipes));
	}

	/// The second string of the argument line in "<own path>.stdin": ["pack","<staging folder>",...
	std::wstring staging_folder(const std::wstring& self) {
		std::ifstream file(self + L".stdin", std::ios::binary);
		std::string line;
		std::getline(file, line);
		const std::string start = "[\"pack\",\"";
		std::string folder;
		for (std::size_t at = start.size(); line.compare(0, start.size(), start) == 0 && at < line.size() && line[at] != '"'; ++at) {
			if (line[at] == '\\') {
				++at;
			}
			folder += line[at];
		}
		return from_utf8(folder);
	}

	void hold_in_child(const std::wstring& self, const std::wstring& path) {
		std::wstring child = L"\"" + self + L"\" --hold " + path;
		STARTUPINFOW startup { .cb = sizeof(STARTUPINFOW) };
		PROCESS_INFORMATION started {};
		if (CreateProcessW(self.c_str(), child.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &startup, &started)) {
			CloseHandle(started.hThread);
			CloseHandle(started.hProcess);
		}
		const std::wstring held = path + L".held";
		for (int i = 0; i < 1000 && GetFileAttributesW(held.c_str()) == INVALID_FILE_ATTRIBUTES; ++i) {
			Sleep(10);
		}
	}
}

int main() {
	const std::wstring self = own_path();
	// The copy started by "holdchild".
	const std::wstring command_line = GetCommandLineW();
	if (const std::size_t at = command_line.find(L" --hold "); at != std::wstring::npos) {
		const std::wstring path = command_line.substr(at + 8);
		const HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
		if (file == INVALID_HANDLE_VALUE) {
			return 98;
		}
		std::ofstream(path + L".held", std::ios::binary) << "x";
		Sleep(60'000);
		CloseHandle(file);
		return 0;
	}
	std::wstring script_path = self + L".script";
	std::string first_line;
	if (GetFileAttributesW((self + L".commands").c_str()) != INVALID_FILE_ATTRIBUTES) {
		const HANDLE in = GetStdHandle(STD_INPUT_HANDLE);
		char byte = 0;
		DWORD read = 0;
		while (ReadFile(in, &byte, 1, &read, nullptr) && read == 1) {
			first_line += byte;
			if (byte == '\n') {
				break;
			}
		}
		// The line starts with ["<command>".
		const std::size_t end = first_line.find('"', 2);
		if (first_line.rfind("[\"", 0) == 0 && end != std::string::npos) {
			const std::wstring command = from_utf8(first_line.substr(2, end - 2));
			std::ofstream(self + L".started." + command, std::ios::binary | std::ios::app) << first_line;
			const std::wstring own = script_path + L"." + command;
			if (GetFileAttributesW(own.c_str()) != INVALID_FILE_ATTRIBUTES) {
				script_path = own;
			}
		}
	}
	std::ifstream script(script_path, std::ios::binary);
	if (!script) {
		return 99;
	}
	const HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
	const HANDLE err = GetStdHandle(STD_ERROR_HANDLE);
	std::string line;
	while (std::getline(script, line)) {
		if (!line.empty() && line.back() == '\r') {
			line.pop_back();
		}
		const std::size_t equals = line.find('=');
		const std::string command = line.substr(0, equals);
		const std::string value = equals == std::string::npos ? std::string() : line.substr(equals + 1);
		if (command == "cmdline") {
			report(self, "cmdline=" + to_utf8(GetCommandLineW()));
		} else if (command == "env") {
			const std::wstring name = from_utf8(value);
			const DWORD size = GetEnvironmentVariableW(name.c_str(), nullptr, 0);
			if (size == 0) {
				report(self, "env " + value + " absent");
			} else {
				std::wstring text(size, L'\0');
				text.resize(GetEnvironmentVariableW(name.c_str(), text.data(), size));
				report(self, "env " + value + "=" + to_utf8(text));
			}
		} else if (command == "pid") {
			report(self, "pid=" + std::to_string(GetCurrentProcessId()));
		} else if (command == "stdin") {
			const HANDLE in = GetStdHandle(STD_INPUT_HANDLE);
			std::ofstream file(self + L".stdin", std::ios::binary | std::ios::trunc);
			file << first_line;
			char buffer[4096];
			DWORD read = 0;
			while (ReadFile(in, buffer, sizeof(buffer), &read, nullptr) && read > 0) {
				file.write(buffer, read);
			}
			file.close();
			report(self, "stdin_eof");
		} else if (command == "out") {
			write_all(out, value + "\n");
		} else if (command == "err") {
			write_all(err, value + "\n");
		} else if (command == "flood_out") {
			flood(out, std::stoull(value));
		} else if (command == "flood_err") {
			flood(err, std::stoull(value));
		} else if (command == "progress") {
			const unsigned long long total = std::stoull(value);
			std::string text;
			for (unsigned long long i = 1; i <= total; ++i) {
				text += "progress " + std::to_string(i) + " " + std::to_string(total) + "\n";
				if (text.size() > 60000) {
					write_all(out, text);
					text.clear();
				}
			}
			write_all(out, text);
		} else if (command == "peek") {
			peek(self);
		} else if (command == "sleep") {
			Sleep(static_cast<DWORD>(std::stoul(value)));
		} else if (command == "waitfile") {
			const std::wstring path = from_utf8(value);
			for (int i = 0; i < 6000 && GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES; ++i) {
				Sleep(10);
			}
		} else if (command == "mark") {
			std::ofstream(from_utf8(value), std::ios::binary) << "x";
		} else if (command == "holdchild") {
			hold_in_child(self, from_utf8(value));
		} else if (command == "holdstage") {
			hold_in_child(self, staging_folder(self) + L"\\" + from_utf8(value));
		} else if (command == "oninspect") {
			const HANDLE in = GetStdHandle(STD_INPUT_HANDLE);
			std::string received = first_line;
			char buffer[4096];
			DWORD read = 0;
			while (ReadFile(in, buffer, sizeof(buffer), &read, nullptr) && read > 0) {
				received.append(buffer, read);
			}
			if (received.rfind("[\"inspect\",", 0) == 0) {
				std::ofstream(self + L".inspected", std::ios::binary) << received;
				write_all(out, value + "\n");
				return 0;
			}
			std::ofstream(self + L".stdin", std::ios::binary | std::ios::trunc) << received;
			report(self, "stdin_eof");
		} else if (command == "liststage") {
			const std::filesystem::path folder = staging_folder(self);
			std::ofstream file(self + L".stage", std::ios::binary | std::ios::trunc);
			std::error_code ec;
			for (std::filesystem::recursive_directory_iterator entry(folder, ec), end; !ec && entry != end; entry.increment(ec)) {
				if (!entry->is_directory()) {
					file << to_utf8(entry->path().lexically_relative(folder).generic_wstring()) << '\n';
				}
			}
		} else if (command == "copy") {
			const std::size_t bar = value.find('|');
			CopyFileW(from_utf8(value.substr(0, bar)).c_str(), from_utf8(value.substr(bar + 1)).c_str(), FALSE);
		} else if (command == "mkdir") {
			CreateDirectoryW(from_utf8(value).c_str(), nullptr);
		} else if (command == "exit") {
			return std::stoi(value);
		}
	}
	return 0;
}
