#pragma once

#include <QDialog>
#include <QString>
#include <QWidget>

#include <functional>

class QComboBox;
class QLabel;
class QLineEdit;
class QMessageBox;
class QPushButton;

/// The QSettings keys of "Test with: Another program" (Settings, Testing).
namespace test_launch::setting {
/// "program" for another program, anything else (also missing) for Warcraft III.
inline constexpr const char* with = "testWith";
/// Hidden, no Settings field: when set, the main.js that runs a VS Code project instead of the installed WarMash extension's.
inline constexpr const char* vscode_cli = "testVscodeCli";
inline constexpr const char* program = "testProgram";
/// One argument per line.
inline constexpr const char* arguments = "testProgramArguments";
inline constexpr const char* folder = "testProgramFolder";
}

/// The line below a field of the Test Map windows: a 14 px state icon and a short text. It also marks the field's border (property
/// "fieldState", styled by Flat.qss.in).
class FieldState : public QWidget {
  public:
	enum class Kind { none, ok, warning, error };

	/// keep_height: the empty line stays in the layout instead of being hidden.
	FieldState(QWidget* field, bool keep_height, QWidget* parent = nullptr);
	void set(Kind kind, const QString& message = {});
	Kind kind() const {
		return current_kind;
	}
	QString message() const;

  private:
	QWidget* field;
	QLabel* icon;
	QLabel* text;
	bool keep_height;
	Kind current_kind = Kind::none;
};

/// The three fields of "Another program" as text.
struct TestProgramFields {
	QString program;
	/// One argument per line.
	QString arguments;
	QString folder;
};

/// "Set Up WarMash", opened from Settings, Testing. Lists the installed Javas, checks the chosen Java and WarMash folder (Java is not
/// run) and offers "Fill In" when both can be used.
class WarMashSetupDialog : public QDialog {
  public:
	explicit WarMashSetupDialog(QWidget* parent = nullptr);

	/// What "Fill In" puts into Settings, Testing.
	TestProgramFields fields() const;

	/// QA captures only: the sample content of the mockup states "a5", "a6" and "a7".
	void qa_show_state(const QString& state);

  private:
	void update_states();

	QLineEdit* folder;
	QComboBox* java;
	FieldState* folder_state;
	FieldState* java_state;
	QPushButton* fill_in;
	QPushButton* cancel;
	/// A Java install was found by the search.
	bool any_java_found = false;
};

namespace test_launch {
/// Set by --qa-test-map-check only: answers the file and folder pickers below instead of the system's windows. Gets the window title and
/// the current value; an empty answer is a cancel.
inline std::function<QString(const QString& title, const QString& current)> qa_picker;

/// A picked path with native separators, empty when cancelled. `current` is preselected.
QString pick_file(QWidget* parent, const QString& title, const QString& current, const QString& filter);
QString pick_folder(QWidget* parent, const QString& title, const QString& current);

/// The "Test Map" windows for a test program that did not start. The caller shows the box; the button that should open Settings has the
/// objectName "testMapOpenSettings".
/// An empty program reads "No program is chosen."
QMessageBox* program_not_found_box(QWidget* parent, const QString& program);
QMessageBox* folder_not_found_box(QWidget* parent, const QString& folder);
QMessageBox* start_failed_box(QWidget* parent, const QString& program, const QString& system_error);
QMessageBox* stopped_early_box(QWidget* parent, const QString& program_name, int seconds, int exit_code, const QString& output);

/// A path or a line of program output as the project boxes below show it: without control characters, a word longer than a line broken,
/// and shortened with "..." (a path in the middle, a message at its end), so no outside text makes a box larger than the screen.
QString shown_path(const QString& path);
QString shown_message(const QString& message);

/// The "Test Map" windows of a VS Code project. Only warmash_path_box has "Open Settings"; every other one has "Close" as its default.
/// The run ended with an error. `location` ("file:line:column") may be empty. No details button when `output` is empty.
QMessageBox* project_failed_box(QWidget* parent, const QString& location, const QString& message, const QString& output);
/// Exit code 2: the extension did not understand the command.
QMessageBox* project_refused_box(QWidget* parent, const QString& cli, const QString& output);
QMessageBox* project_running_box(QWidget* parent);
/// `reason`: the sentence below the path of the project file.
QMessageBox* project_file_box(QWidget* parent, const QString& file, const QString& reason);
QMessageBox* node_not_found_box(QWidget* parent);
QMessageBox* node_too_old_box(QWidget* parent, const QString& version, const QString& node);
QMessageBox* extension_not_found_box(QWidget* parent);
QMessageBox* no_command_line_box(QWidget* parent, const QString& cli);
QMessageBox* project_path_box(QWidget* parent, const QString& folder);
QMessageBox* warmash_path_box(QWidget* parent, const QString& folder);

/// QA captures only: shows the box of the mockup state "f1", "f1-empty", "f2", "f3" or "f4" (details open) with sample values.
QMessageBox* qa_show_failure_box(QWidget* parent, const QString& state);
}
