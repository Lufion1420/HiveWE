#pragma once

#include <QString>
#include <QStringList>

#include <chrono>
#include <functional>
#include <optional>
#include <string>

/// Starts the program of Test Map, "Another program", and asks Windows what that needs.
namespace test_launch {
/// The version resource of a program.
struct ExeVersion {
	std::wstring product_name;
	int major = 0;
	int minor = 0;
	int patch = 0;
};

/// Reads the version resource of a program given with its full path; the program is not run. Empty when it has none that can be read.
std::optional<ExeVersion> read_exe_version(const std::wstring& program);

/// Whether every character of the text exists in a Windows code page (0, CP_ACP: the one of the system), without look-alikes.
bool fits_code_page(const std::wstring& text, unsigned int code_page);

struct ProgramEnd {
	/// Not empty when Windows could not start the program: its error text. The other members then mean nothing.
	QString start_error;
	int exit_code = 0;
	std::chrono::milliseconds running {};
	/// The last few kilobytes the program printed (output and error output together).
	QString output;
	/// The same as bytes, for a program whose output is known to be UTF-8: `output` is read in the system code page when any byte of it is
	/// not, as after a character cut in two.
	std::string output_bytes {};
};

/// Starts the program and returns at once, without a shell and without a console window. The arguments are passed one by one.
/// The program is independent of HiveWE: nothing here ever stops it, also not when HiveWE quits. Its output is read on a thread of its
/// own, so it is never held up, however busy the user interface is. `ended` is called later on the GUI thread, once; not at all when
/// HiveWE quits first.
void start_program(
	const QString& program, const QStringList& arguments, const QString& directory, std::function<void(const ProgramEnd&)> ended
);
}
