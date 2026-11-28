#pragma once

#include <QString>
#include <QStringList>

#include <chrono>
#include <functional>

/// Starts the program of Test Map, "Another program".
namespace test_launch {
struct ProgramEnd {
	/// Not empty when Windows could not start the program: its error text. The other members then mean nothing.
	QString start_error;
	int exit_code = 0;
	std::chrono::milliseconds running {};
	/// The last few kilobytes the program printed (output and error output together).
	QString output;
};

/// Starts the program and returns at once, without a shell and without a console window. The arguments are passed one by one.
/// The program is independent of HiveWE: nothing here ever stops it, also not when HiveWE quits. Its output is read on a thread of its
/// own, so it is never held up, however busy the user interface is. `ended` is called later on the GUI thread, once; not at all when
/// HiveWE quits first.
void start_program(
	const QString& program, const QStringList& arguments, const QString& directory, std::function<void(const ProgramEnd&)> ended
);
}
