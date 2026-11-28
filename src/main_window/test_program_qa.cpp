#include "test_program_qa.h"

#include <QAbstractButton>
#include <QApplication>
#include <QComboBox>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QLineEdit>
#include <QList>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QRadioButton>
#include <QRegularExpression>
#include <QScreen>
#include <QSettings>
#include <QTabWidget>
#include <QTextEdit>
#include <QThread>
#define NOMINMAX
#include <qt_windows.h>
#include <psapi.h>

#include "menus/settings_editor.h"
#include "menus/test_launch_dialogs.h"
#include "hivewe.h"

import std;
import TestLaunch;

namespace fs = std::filesystem;

namespace {
QString path_text(const fs::path& path) {
	return QString::fromStdWString(fs::path(path).make_preferred().wstring());
}

fs::path to_path(const QString& text) {
	return fs::path(text.toStdWString());
}

void write_file(const fs::path& path, const std::string_view content) {
	std::error_code ec;
	fs::create_directories(path.parent_path(), ec);
	std::ofstream(path, std::ios::binary) << content;
}

QString read_file(const fs::path& path) {
	QFile file(path_text(path));
	return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
}

bool file_exists(const fs::path& path) {
	std::error_code ec;
	return fs::exists(path, ec);
}

void pump() {
	QApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
	QApplication::processEvents();
	QApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
}

/// Runs the event loop until the condition holds. False after `milliseconds`.
bool wait_until(const std::function<bool()>& condition, const int milliseconds) {
	QElapsedTimer timer;
	timer.start();
	while (!condition()) {
		if (timer.elapsed() > milliseconds) {
			return false;
		}
		pump();
		QThread::msleep(10);
	}
	return true;
}

void pump_for(const int milliseconds) {
	wait_until([]() { return false; }, milliseconds);
}

std::size_t private_bytes() {
	PROCESS_MEMORY_COUNTERS_EX counters {};
	GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters), sizeof(counters));
	return counters.PrivateUsage;
}

bool off_screen(const QWidget* widget) {
	return std::ranges::none_of(QGuiApplication::screens(), [&](const QScreen* screen) {
		return screen->geometry().intersects(widget->frameGeometry());
	});
}

/// The open Test Map failure windows.
QList<QMessageBox*> failure_boxes() {
	QList<QMessageBox*> boxes;
	for (QWidget* widget : QApplication::topLevelWidgets()) {
		if (auto* box = qobject_cast<QMessageBox*>(widget); box && box->isVisible() && box->windowTitle() == "Test Map") {
			boxes << box;
		}
	}
	return boxes;
}

QAbstractButton* button_with_text(const QMessageBox* box, const QString& text) {
	for (QAbstractButton* button : box->buttons()) {
		if (button->text() == text) {
			return button;
		}
	}
	return nullptr;
}

/// The widgets of an open Settings window.
struct Editor {
	QPointer<SettingsEditor> dialog;

	template<typename T>
	T* child(const char* name) const {
		return dialog->findChild<T*>(name);
	}
	QLineEdit* program() const {
		return child<QLineEdit>("testProgram");
	}
	QPlainTextEdit* arguments() const {
		return child<QPlainTextEdit>("testProgramArguments");
	}
	QLineEdit* folder() const {
		return child<QLineEdit>("testProgramFolder");
	}
	QRadioButton* warcraft() const {
		return child<QRadioButton>("testWithWarcraft");
	}
	QRadioButton* another() const {
		return child<QRadioButton>("testWithProgram");
	}
	bool shows(const char* name) const {
		return child<QWidget>(name)->isVisibleTo(dialog);
	}
	bool on_testing_tab() const {
		const auto* tabs = child<QTabWidget>("tabs");
		return tabs->currentWidget() && tabs->currentWidget()->objectName() == "tab_1";
	}
	bool state(const char* name, const FieldState::Kind kind, const QString& message = {}) const {
		const auto* line = dynamic_cast<FieldState*>(child<QWidget>(name));
		return line && line->kind() == kind
			&& (kind == FieldState::Kind::none ? line->isHidden() : !line->isHidden() && line->message() == message);
	}
	bool no_states() const {
		return state("testProgramState", FieldState::Kind::none) && state("testProgramArgumentsState", FieldState::Kind::none)
			&& state("testProgramFolderState", FieldState::Kind::none);
	}
	void click(const char* name) const {
		child<QPushButton>(name)->click();
	}
	/// OK or Cancel; the window is deleted afterwards.
	void close(const QDialogButtonBox::StandardButton button) const {
		child<QDialogButtonBox>("buttonBox")->button(button)->click();
		dialog->deleteLater();
		pump();
	}
};

QList<SettingsEditor*> open_editors(const HiveWE& window) {
	QList<SettingsEditor*> editors;
	for (SettingsEditor* editor : window.findChildren<SettingsEditor*>(Qt::FindDirectChildrenOnly)) {
		if (editor->isVisible()) {
			editors << editor;
		}
	}
	return editors;
}
}

void qa_test_program_checks(
	HiveWE& window, const fs::path& root, const fs::path& map_folder, const std::function<bool(bool, const QString&)>& check,
	const std::function<void(const fs::path&)>& open_map
) {
	if (!HiveWE::qa_offscreen) {
		return;
	}
	using Kind = FieldState::Kind;
	namespace setting = test_launch::setting;

	// A stand-in that cannot load must fail silently, never with a system window. Children inherit this.
	SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);

	const auto value = [](const char* key) { return QSettings().value(key).toString(); };
	if (!check(
			QSettings().format() == QSettings::IniFormat
				&& QDir::fromNativeSeparators(QSettings().fileName()).startsWith(QDir::fromNativeSeparators(path_text(root))),
			"program: the settings of this run are a file in the sandbox, not the registry"
		)) {
		return;
	}
	for (const char* key : { setting::with, setting::program, setting::arguments, setting::folder }) {
		QSettings().remove(key);
	}

	// --- The stand-in: a copy of HiveWE and its libraries under another name, in a folder with spaces and non-ASCII text ----------------
	std::error_code ec;
	const fs::path script_out = to_path(HiveWE::qa_script_out);
	// Beside the result file when there is one, because the last stand-in outlives this run and its temporary folder.
	const fs::path stub_folder = (script_out.empty() ? root : fs::absolute(script_out).parent_path()) / L"qa stub Übung 地图";
	const fs::path stub = (stub_folder / L"hivewe qa stub.exe").make_preferred();
	const fs::path work = (stub_folder / L"work Ünicode 地图 folder").make_preferred();
	fs::create_directories(work, ec);
	bool copied = !ec;
	for (const auto& entry : fs::directory_iterator(to_path(QCoreApplication::applicationDirPath()), ec)) {
		if (entry.path().extension() == L".dll") {
			std::error_code copy_ec;
			fs::copy_file(entry.path(), stub_folder / entry.path().filename(), fs::copy_options::overwrite_existing, copy_ec);
			copied = copied && !copy_ec;
		}
	}
	std::error_code copy_ec;
	fs::copy_file(to_path(QCoreApplication::applicationFilePath()), stub, fs::copy_options::overwrite_existing, copy_ec);
	if (!check(copied && !ec && !copy_ec, "program: the stand-in program was copied to " + path_text(stub_folder))) {
		return;
	}

	// --- Settings, Testing -------------------------------------------------------------------------------------------------------------
	const auto open_editor = [&]() {
		Editor editor { new SettingsEditor(&window) };
		editor.dialog->show_testing_tab();
		pump();
		return editor;
	};
	{
		Editor editor = open_editor();
		check(editor.warcraft()->isChecked() && editor.shows("warcraftOptions") && !editor.shows("programOptions")
				  && editor.program()->text().isEmpty() && editor.arguments()->toPlainText().isEmpty() && editor.folder()->text().isEmpty(),
			  "settings: without saved settings Warcraft III is chosen and the program fields are empty");
		check(off_screen(editor.dialog), "settings: the window is off screen");
		editor.another()->click();
		check(!editor.shows("warcraftOptions") && editor.shows("programOptions") && editor.shows("programNote") && editor.no_states(),
			  "settings: Another program shows its fields, nothing is marked while they are empty");

		editor.program()->setText(path_text(root / "missing.exe"));
		check(editor.state("testProgramState", Kind::error, "Program not found."), "field: a missing program");
		check(editor.state("testProgramArgumentsState", Kind::warning,
						   "No {map} in the arguments, so the program is not told which map to open."),
			  "field: a program without {map} in the arguments is warned about");
		editor.program()->setText("java");
		check(editor.state("testProgramState", Kind::error, "Program not found."), "field: bare java counts as not found");
		editor.program()->setText("  \"" + path_text(stub) + "\"  ");
		check(editor.state("testProgramState", Kind::none), "field: a quoted path with spaces around it is found");
		editor.arguments()->setPlainText("-window\n-loadfile");
		check(editor.state("testProgramArgumentsState", Kind::warning,
						   "No {map} in the arguments, so the program is not told which map to open."),
			  "field: arguments without {map}");
		editor.arguments()->setPlainText("-loadfile\n{map}");
		check(editor.state("testProgramArgumentsState", Kind::none), "field: {map} clears the warning");
		editor.folder()->setText(path_text(root / "missing folder"));
		check(editor.state("testProgramFolderState", Kind::error, "Folder not found."), "field: a missing working folder");
		editor.folder()->setText(".");
		check(editor.state("testProgramFolderState", Kind::error, "Folder not found."), "field: a relative working folder");
		editor.folder()->setText(path_text(stub));
		check(editor.state("testProgramFolderState", Kind::error, "Folder not found."), "field: a file as the working folder");
		editor.folder()->setText(" \"" + path_text(work) + "\" ");
		check(editor.state("testProgramFolderState", Kind::none) && editor.no_states(), "field: a quoted working folder is found");
		check(editor.child<QDialogButtonBox>("buttonBox")->button(QDialogButtonBox::Ok)->isEnabled(), "settings: OK stays enabled");

		// Insert {map}
		const auto inserted = [&](const QString& before, const int position) {
			editor.arguments()->setPlainText(before);
			QTextCursor cursor = editor.arguments()->textCursor();
			cursor.setPosition(position < 0 ? before.size() : position);
			editor.arguments()->setTextCursor(cursor);
			editor.click("testInsertMap");
			return editor.arguments()->toPlainText();
		};
		check(inserted("", -1) == "{map}", "insert: into empty arguments");
		check(inserted("-window\n-loadfile", -1) == "-window\n-loadfile\n{map}", "insert: behind an argument it becomes a new line");
		check(inserted("--map=", -1) == "--map={map}", "insert: behind = it continues the argument");
		check(inserted("-loadfile\n", -1) == "-loadfile\n{map}", "insert: on an empty line");
		check(inserted("ab", 1) == "a{map}b", "insert: inside a line, at the cursor");

		// Browse
		QStringList asked;
		QString answer;
		test_launch::qa_picker = [&](const QString& title, const QString& current) {
			asked = { title, current };
			return answer;
		};
		editor.program()->setText("\"" + path_text(stub) + "\"");
		answer = QDir::fromNativeSeparators(path_text(stub_folder / "other.exe"));
		editor.click("testProgramBrowse");
		check(asked == QStringList { "Choose the Test Program", path_text(stub) }
				  && editor.program()->text() == path_text(stub_folder / "other.exe"),
			  "browse program: starts at the current value and fills in the picked file");
		answer.clear();
		editor.click("testProgramBrowse");
		check(editor.program()->text() == path_text(stub_folder / "other.exe"), "browse program: cancel keeps the value");
		editor.folder()->setText(path_text(work));
		answer = QDir::fromNativeSeparators(path_text(stub_folder));
		editor.click("testProgramFolderBrowse");
		check(asked == QStringList { "Working Folder", path_text(work) } && editor.folder()->text() == path_text(stub_folder),
			  "browse folder: starts at the current value and fills in the picked folder");
		answer.clear();
		editor.click("testProgramFolderBrowse");
		check(editor.folder()->text() == path_text(stub_folder), "browse folder: cancel keeps the value");
		test_launch::qa_picker = nullptr;

		editor.close(QDialogButtonBox::Cancel);
		check(!QSettings().contains(setting::with) && !QSettings().contains(setting::program), "settings: Cancel saves nothing");
	}

	const QString typed_arguments = "-title\ntwo words  here\n--map={map}\nÜber 地图\n";
	{
		Editor editor = open_editor();
		editor.another()->click();
		editor.program()->setText(" \"" + path_text(stub) + "\" ");
		editor.arguments()->setPlainText(typed_arguments);
		editor.folder()->setText("\"" + path_text(work) + "\"");
		editor.close(QDialogButtonBox::Ok);
		check(value(setting::with) == "program" && value(setting::program) == path_text(stub)
				  && value(setting::arguments) == typed_arguments && value(setting::folder) == path_text(work),
			  "settings: OK saves the choice, the arguments as typed and the paths without quotes");

		editor = open_editor();
		check(editor.another()->isChecked() && editor.shows("programOptions") && editor.program()->text() == path_text(stub)
				  && editor.arguments()->toPlainText() == typed_arguments && editor.folder()->text() == path_text(work) && editor.no_states(),
			  "settings: reopened, the fields are restored");
		editor.warcraft()->click();
		editor.close(QDialogButtonBox::Ok);
		check(value(setting::with) == "warcraft" && value(setting::program) == path_text(stub),
			  "settings: back to Warcraft III, the program fields are kept");
		editor = open_editor();
		check(editor.warcraft()->isChecked() && editor.program()->text() == path_text(stub), "settings: reopened with Warcraft III");
		editor.close(QDialogButtonBox::Cancel);
	}

	// --- Set Up WarMash ----------------------------------------------------------------------------------------------------------------
	{
		const fs::path program_files = root / L"program files 地图";
		const fs::path empty_program_files = root / "no program files";
		const auto make_java = [](const fs::path& home, const std::string& version) {
			write_file(home / "bin" / "javaw.exe", "x");
			if (!version.empty()) {
				write_file(home / "release", "JAVA_VERSION=\"" + version + "\"\n");
			}
			return fs::path(home / "bin" / "javaw.exe").make_preferred();
		};
		const fs::path java17 = make_java(program_files / "Eclipse Adoptium" / "jdk-17", "17.0.20");
		const fs::path java21 = make_java(program_files / "Eclipse Adoptium" / L"jdk-21 地图", "21.0.12.1");
		const fs::path java21_console = fs::path(java21).replace_filename("java.exe");
		write_file(java21_console, "x");
		const fs::path java_unknown = make_java(root / "plain java", "");
		const fs::path warmash = (root / L"War Mash 地图").make_preferred();
		const fs::path jar = warmash / "desktop" / "build" / "install" / "warsmash" / "lib" / "desktop-1.0.jar";
		write_file(jar, "x");
		fs::create_directories(warmash / "core" / "assets", ec);
		fs::create_directories(empty_program_files, ec);
		const QString built = QFileInfo(path_text(jar)).lastModified().toString("yyyy-MM-dd HH:mm");
		const QString no_build = "No installed build. Run .\\gradlew.bat desktop:installDist in this folder.";

		const std::wstring java_home_before = qEnvironmentVariable("JAVA_HOME").toStdWString();
		const std::wstring program_files_before = qEnvironmentVariable("ProgramW6432").toStdWString();
		_wputenv_s(L"JAVA_HOME", L"");

		Editor editor = open_editor();
		editor.another()->click();
		editor.program()->setText("C:\\before.exe");
		editor.arguments()->setPlainText("before");
		editor.folder()->setText("C:\\before");
		const auto unchanged = [&]() {
			return editor.program()->text() == "C:\\before.exe" && editor.arguments()->toPlainText() == "before"
				&& editor.folder()->text() == "C:\\before";
		};

		struct Setup {
			QPointer<QDialog> dialog;
			QLineEdit* folder;
			QComboBox* java;
			QPushButton* fill_in;
			QPushButton* cancel;
			bool folder_state(const FieldState::Kind kind, const QString& message = {}) const {
				return line(0, kind, message);
			}
			bool java_state(const FieldState::Kind kind, const QString& message = {}) const {
				return line(1, kind, message);
			}
			/// The two state lines in the order they were created.
			bool line(const int index, const FieldState::Kind kind, const QString& message) const {
				QList<FieldState*> lines;
				for (QObject* child : dialog->children()) {
					if (auto* state = dynamic_cast<FieldState*>(child)) {
						lines << state;
					}
				}
				return lines.size() == 2 && lines[index]->kind() == kind && lines[index]->message() == message;
			}
		};
		const auto open_setup = [&]() {
			editor.click("setupWarmash");
			pump();
			QDialog* dialog = editor.dialog->findChild<QDialog*>("warmashSetup");
			if (!check(dialog && dialog->isVisible() && QApplication::activeModalWidget() == dialog && off_screen(dialog),
					   "setup: the button opens Set Up WarMash, off screen")) {
				return Setup {};
			}
			return Setup { dialog, dialog->findChild<QLineEdit*>("warmashFolder"), dialog->findChild<QComboBox*>("warmashJava"),
						   dialog->findChild<QPushButton*>("warmashFillIn"), dialog->findChild<QPushButton*>("warmashCancel") };
		};

		_wputenv_s(L"ProgramW6432", empty_program_files.wstring().c_str());
		if (Setup setup = open_setup(); setup.dialog) {
			check(setup.java->count() == 0 && setup.java_state(Kind::warning, "No Java found. Choose javaw.exe with Browse...")
					  && !setup.fill_in->isEnabled(),
				  "setup: no Java installed: said so, Fill In disabled");
			setup.cancel->click();
			pump();
			check(!setup.dialog && unchanged(), "setup: Cancel closes it and changes no field");
		}

		_wputenv_s(L"ProgramW6432", program_files.wstring().c_str());
		if (Setup setup = open_setup(); setup.dialog) {
			check(setup.java->count() == 2 && setup.java->currentText() == path_text(java21) && setup.java_state(Kind::ok, "Java 21.0.12.1"),
				  "setup: the newest installed Java is preselected, with its full version");
			check(setup.folder->text().isEmpty() && setup.folder_state(Kind::none) && !setup.fill_in->isEnabled()
					  && setup.dialog->focusWidget() == setup.folder,
				  "setup: opened, the folder is empty and focused, Fill In disabled");
			setup.folder->setText(path_text(root / "missing warmash"));
			check(setup.folder_state(Kind::error, no_build) && !setup.fill_in->isEnabled() && setup.cancel->isDefault(),
				  "setup: a missing folder: no installed build, Fill In disabled, Cancel is the default");
			setup.folder->setText(path_text(program_files));
			check(setup.folder_state(Kind::error, no_build) && !setup.fill_in->isEnabled(), "setup: a folder that is not WarMash");
			setup.folder->setText(" \"" + path_text(warmash) + "\" ");
			check(setup.folder_state(Kind::ok, "Installed build found, from " + built + ".") && setup.fill_in->isEnabled()
					  && setup.fill_in->isDefault(),
				  "setup: an installed build: its date, Fill In enabled and default");
			setup.java->setCurrentIndex(1);
			check(setup.java->currentText() == path_text(java17)
					  && setup.java_state(Kind::error, "Java 17.0.20 found. WarMash needs Java 21 or newer.") && !setup.fill_in->isEnabled()
					  && setup.cancel->isDefault(),
				  "setup: Java 17 chosen: refused, Fill In disabled");
			setup.java->setEditText("java");
			check(setup.java_state(Kind::error, "Program not found.") && !setup.fill_in->isEnabled(), "setup: bare java is not found");
			setup.java->setEditText(path_text(java_unknown));
			check(setup.java_state(Kind::warning, "Java version unknown.") && setup.fill_in->isEnabled(),
				  "setup: no readable version: warned, Fill In stays enabled");
			setup.java->setEditText("");
			check(setup.java_state(Kind::none) && !setup.fill_in->isEnabled(), "setup: no Java entered: Fill In disabled");

			QString answer;
			test_launch::qa_picker = [&](const QString&, const QString&) { return answer; };
			setup.dialog->findChild<QPushButton*>("warmashFolderBrowse")->click();
			check(setup.folder->text() == " \"" + path_text(warmash) + "\" ", "setup: folder Browse, cancel keeps the value");
			answer = QDir::fromNativeSeparators(path_text(program_files));
			setup.dialog->findChild<QPushButton*>("warmashFolderBrowse")->click();
			check(setup.folder->text() == path_text(program_files), "setup: folder Browse fills in the picked folder");
			answer = QDir::fromNativeSeparators(path_text(java21_console));
			setup.dialog->findChild<QPushButton*>("warmashJavaBrowse")->click();
			check(setup.java->currentText() == path_text(java21_console) && setup.java_state(Kind::ok, "Java 21.0.12.1"),
				  "setup: Java Browse fills in and checks the picked file");
			answer.clear();
			setup.dialog->findChild<QPushButton*>("warmashJavaBrowse")->click();
			check(setup.java->currentText() == path_text(java21_console), "setup: Java Browse, cancel keeps the value");
			setup.folder->setText(path_text(warmash));
			check(setup.fill_in->isEnabled(), "setup: ready again");
			setup.dialog->reject();
			pump();
			check(!setup.dialog && unchanged(), "setup: closed with Escape, no field changed although it was ready");
		}

		if (Setup setup = open_setup(); setup.dialog) {
			test_launch::qa_picker = [&](const QString&, const QString&) { return path_text(java21_console); };
			setup.dialog->findChild<QPushButton*>("warmashJavaBrowse")->click();
			setup.folder->setText("\"" + path_text(warmash) + "\"");
			setup.fill_in->click();
			pump();
			const QString expected = "-Xmx6g\n-cp\n" + path_text(warmash / "desktop" / "build" / "install" / "warsmash" / "lib" / "*")
				+ "\ncom.etheller.warsmash.desktop.DesktopLauncher\n-window\n-loadfile\n{map}";
			check(!setup.dialog && editor.program()->text() == path_text(java21) && editor.arguments()->toPlainText() == expected
					  && editor.folder()->text() == path_text(warmash / "core" / "assets") && editor.no_states(),
				  "setup: Fill In fills javaw.exe, the arguments and the working folder, nothing is marked");
			editor.close(QDialogButtonBox::Ok);
			check(value(setting::with) == "program" && value(setting::program) == path_text(java21) && value(setting::arguments) == expected,
				  "setup: the filled in fields are saved with OK");
		} else {
			editor.close(QDialogButtonBox::Cancel);
		}
		test_launch::qa_picker = nullptr;
		_wputenv_s(L"JAVA_HOME", java_home_before.c_str());
		_wputenv_s(L"ProgramW6432", program_files_before.c_str());
	}

	// --- The launch --------------------------------------------------------------------------------------------------------------------
	const auto configure = [](const fs::path& program, const QStringList& arguments, const fs::path& folder) {
		QSettings settings;
		settings.setValue(setting::with, "program");
		settings.setValue(setting::program, program.empty() ? QString() : path_text(program));
		settings.setValue(setting::arguments, arguments.join('\n'));
		settings.setValue(setting::folder, folder.empty() ? QString() : path_text(folder));
	};
	const auto configure_stub = [&](const QStringList& commands) {
		configure(stub, QStringList { "--qa-test-stub" } + commands, work);
	};
	const auto test_map = [&]() {
		HiveWE::qa_program_launches.clear();
		HiveWE::qa_program_ends.clear();
		HiveWE::qa_game_launches.clear();
		window.play_test();
	};
	const auto ended = [](const int count) {
		return wait_until([count]() { return HiveWE::qa_program_ends.size() >= count; }, 60'000);
	};
	const auto no_box_after_end = []() {
		pump_for(300);
		return failure_boxes().isEmpty();
	};
	const QString map_text = path_text(map_folder);
	{
		const fs::path report = root / L"report Ü 地图.txt";
		const QStringList written { "report=" + path_text(report), "--map={map}", "{map}", "", "   two words   ", "Über 地图",
									"\"quoted\"", "a \"quote\" inside", "ends with backslash\\", "C:\\with space\\", "*", "%PATH% & | > x" };
		const QStringList expected { "--qa-test-stub", "report=" + path_text(report), "--map=" + map_text, map_text, "two words",
									 "Über 地图", "\"quoted\"", "a \"quote\" inside", "ends with backslash\\", "C:\\with space\\", "*",
									 "%PATH% & | > x" };
		configure_stub(written);

		HiveWE::qa_runnable_program.clear();
		test_map();
		pump_for(1500);
		check(HiveWE::qa_program_launches == QList<QStringList> { QStringList { path_text(stub), path_text(work) } + expected }
				  && HiveWE::qa_game_launches.isEmpty(),
			  "launch: recorded with the program, the folder and each argument; Warcraft III is not started");
		check(!file_exists(report) && HiveWE::qa_program_ends.isEmpty() && failure_boxes().isEmpty(),
			  "launch: a QA run starts no program but the stand-in it names");

		HiveWE::qa_runnable_program = path_text(stub);
		test_map();
		check(ended(1) && HiveWE::qa_program_ends == QStringList { "exit 0" }, "launch: the program ran and ended with 0");
		const QStringList lines = read_file(report).split('\n', Qt::SkipEmptyParts);
		QStringList received;
		for (const QString& line : lines) {
			if (line.startsWith("arg=")) {
				received << line.mid(4);
			}
		}
		check(received == expected, "launch: the program got exactly these arguments (spaces, quotes, non-ASCII, map path): "
				  + received.join(" | "));
		check(lines.contains("cwd=" + path_text(work)), "launch: it ran in the working folder");
		check(lines.contains("console_visible=0") && lines.contains("console_processes=1"),
			  "launch: no console window, and the console is not shared with HiveWE");
		check(no_box_after_end(), "launch: exit code 0 shows nothing");

		fs::remove(report, ec);
		configure(stub, QStringList { "--qa-test-stub", "report=" + path_text(report), "{map}" }, {});
		test_map();
		check(ended(1) && read_file(report).split('\n').contains("cwd=" + path_text(stub_folder)),
			  "launch: an empty working folder means the folder of the program");
	}

	// --- The failure windows -----------------------------------------------------------------------------------------------------------
	const auto next_box = [&]() {
		wait_until([]() { return !failure_boxes().isEmpty(); }, 30'000);
		const auto boxes = failure_boxes();
		return QPointer<QMessageBox>(boxes.size() == 1 ? boxes.front() : nullptr);
	};
	const auto usual = [](const QPointer<QMessageBox>& box, const QMessageBox::Icon icon, const int alerts_before) {
		return box && box->icon() == icon && box->textFormat() == Qt::PlainText && box->defaultButton()
			&& box->defaultButton()->objectName() == "testMapOpenSettings" && box->escapeButton() && box->escapeButton()->text() == "Close"
			&& off_screen(box) && HiveWE::qa_silenced_alerts > alerts_before;
	};
	const auto press = [](const QPointer<QMessageBox>& box, const QString& text) {
		if (box) {
			if (QAbstractButton* button = button_with_text(box, text)) {
				button->click();
			}
		}
		pump();
		return !box || !box->isVisible();
	};
	const auto cancel_editors = [&]() {
		for (SettingsEditor* editor : open_editors(window)) {
			Editor { editor }.close(QDialogButtonBox::Cancel);
		}
		pump();
	};
	const QString not_started = "The map was saved, but the test program was not started.\n\n";
	{
		configure({}, { "{map}" }, {});
		int alerts = HiveWE::qa_silenced_alerts;
		test_map();
		auto box = next_box();
		check(usual(box, QMessageBox::Critical, alerts) && box->text() == not_started + "No program is chosen."
				  && HiveWE::qa_program_launches.isEmpty() && box->buttons().size() == 2,
			  "box: no program chosen (silent, off screen)");
		check(open_editors(window).isEmpty() && press(box, "Open Settings"), "box: Open Settings closes it");
		const auto editors = open_editors(window);
		check(editors.size() == 1 && Editor { editors.value(0) }.on_testing_tab(), "box: Open Settings lands on the Testing tab");
		cancel_editors();

		configure(root / L"gone 地图.exe", { "{map}" }, {});
		alerts = HiveWE::qa_silenced_alerts;
		test_map();
		box = next_box();
		check(usual(box, QMessageBox::Critical, alerts)
				  && box->text() == not_started + "Program not found:\n" + path_text(root / L"gone 地图.exe")
				  && HiveWE::qa_program_launches.isEmpty(),
			  "box: program not found");
		check(press(box, "Close") && open_editors(window).isEmpty(), "box: Close opens nothing");

		configure("java", { "{map}" }, {});
		test_map();
		box = next_box();
		check(box && box->text() == not_started + "Program not found:\njava" && HiveWE::qa_program_launches.isEmpty(),
			  "box: bare java is not found");
		press(box, "Close");

		configure(stub, { "{map}" }, root / "gone folder");
		alerts = HiveWE::qa_silenced_alerts;
		test_map();
		box = next_box();
		check(usual(box, QMessageBox::Critical, alerts)
				  && box->text() == not_started + "Working folder not found:\n" + path_text(root / "gone folder")
				  && HiveWE::qa_program_launches.isEmpty(),
			  "box: working folder not found, nothing started");
		auto* general = new SettingsEditor(&window);
		pump();
		press(box, "Open Settings");
		check(open_editors(window) == QList<SettingsEditor*> { general } && Editor { general }.on_testing_tab(),
			  "box: with Settings already open, that window switches to the Testing tab");
		cancel_editors();

		// A file another process holds without sharing: Windows cannot start it, and shows nothing itself.
		const fs::path locked = (root / "locked program.exe").make_preferred();
		write_file(locked, "x");
		const HANDLE hold = CreateFileW(locked.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
		configure(locked, { "{map}" }, {});
		HiveWE::qa_runnable_program = path_text(locked);
		alerts = HiveWE::qa_silenced_alerts;
		test_map();
		box = next_box();
		const QString start = "The map was saved, but the test program could not be started.\n\n" + path_text(locked) + "\n";
		check(hold != INVALID_HANDLE_VALUE && usual(box, QMessageBox::Critical, alerts) && box->text().startsWith(start)
				  && box->text().size() > start.size() && !box->text().contains("Process failed to start")
				  && HiveWE::qa_program_ends.size() == 1 && HiveWE::qa_program_ends.value(0).startsWith("failed "),
			  "box: Windows could not start the program: " + (box ? box->text().mid(start.size()) : QString("no box")));
		check(press(box, "Close"), "box: closed");
		CloseHandle(hold);
		HiveWE::qa_runnable_program = path_text(stub);

		configure_stub({ "print=Error: Could not find the main class", "print=Über 地图", "exit=7" });
		alerts = HiveWE::qa_silenced_alerts;
		test_map();
		box = next_box();
		const QRegularExpression stopped(
			"^hivewe qa stub\\.exe stopped \\d+ seconds? after it started \\(exit code 7\\)\\.\n"
			"Check the arguments and the working folder\\.$"
		);
		check(usual(box, QMessageBox::Warning, alerts) && stopped.match(box->text()).hasMatch()
				  && box->detailedText() == "Error: Could not find the main class\nÜber 地图",
			  "box: stopped early, with its output (no {map}, still started): " + (box ? box->text() : QString("no box")));
		if (box) {
			QAbstractButton* details = button_with_text(box, "Show Details...");
			if (check(details, "box: it has Show Details...")) {
				details->click();
				pump();
				const auto* text = box->findChild<QTextEdit*>();
				check(box->isVisible() && text && text->isVisibleTo(box) && text->toPlainText() == box->detailedText() && off_screen(box),
					  "box: Show Details... shows the output and keeps the box open");
			}
		}
		check(press(box, "Close") && open_editors(window).isEmpty(), "box: closed");

		configure_stub({ "exit=3221225477" });
		test_map();
		box = next_box();
		check(box && box->text().contains("(exit code -1073741819)") && box->detailedText().isEmpty() && box->buttons().size() == 2,
			  "box: a crash without output: no details button");
		if (box) {
			box->escapeButton()->click();
		}
		pump();
		check(failure_boxes().isEmpty(), "box: the Escape button closes it");

		configure_stub({ "exit=-1" });
		test_map();
		check(ended(1) && HiveWE::qa_program_ends == QStringList { "exit -1" } && no_box_after_end(), "exit code -1 shows nothing");

		configure_stub({ "sleep=10600", "exit=3" });
		test_map();
		check(ended(1) && HiveWE::qa_program_ends == QStringList { "exit 3" } && no_box_after_end(),
			  "exit code 3 after more than 10 seconds shows nothing");
	}

	// --- Output ------------------------------------------------------------------------------------------------------------------------
	// Far less than what is printed.
	constexpr std::size_t allowed_growth = 32 * 1024 * 1024;
	const auto megabytes = [](const std::size_t bytes) { return QString::number(bytes / (1024 * 1024)) + " MB"; };
	{
		configure_stub({ "print=START-OF-OUTPUT", "flood=100", "print=END-OF-OUTPUT", "exit=5" });
		const std::size_t before = private_bytes();
		std::size_t peak = before;
		test_map();
		const bool shown = wait_until(
			[&]() {
				peak = std::max(peak, private_bytes());
				return !failure_boxes().isEmpty();
			},
			60'000
		);
		auto box = next_box();
		const QString details = box ? box->detailedText() : QString();
		check(shown && details.endsWith("END-OF-OUTPUT") && !details.contains("START-OF-OUTPUT")
				  && details.size() <= static_cast<qsizetype>(test_launch::max_output_tail_bytes) && details.size() > 4000,
			  "output: 100 MB of binary data on one line: only the last " + QString::number(details.size()) + " characters are kept");
		check(peak - before < allowed_growth, "output: memory grew by at most " + megabytes(peak - before) + " meanwhile");
		press(box, "Close");
	}
	{
		const fs::path mark = root / "busy.mark";
		configure_stub({ "flood=200", "mark=" + path_text(mark), "exit=0" });
		const std::size_t before = private_bytes();
		std::size_t peak = before;
		test_map();
		// No event is handled here: the user interface is busy.
		QElapsedTimer timer;
		timer.start();
		while (!file_exists(mark) && timer.elapsed() < 60'000) {
			peak = std::max(peak, private_bytes());
			QThread::msleep(5);
		}
		check(read_file(mark) == "done failed_prints=0\n",
			  "output: the program printed 200 MB and went on while HiveWE's window was busy (" + QString::number(timer.elapsed()) + " ms)");
		check(peak - before < allowed_growth, "output: memory grew by at most " + megabytes(peak - before) + " while busy");
		check(ended(1) && no_box_after_end(), "output: its end arrives afterwards");
	}

	// --- A running program -------------------------------------------------------------------------------------------------------------
	{
		const fs::path first = root / "first.txt";
		const fs::path second = root / "second.txt";
		const fs::path release = root / "release";
		const fs::path mark = root / "first.mark";
		configure_stub({ "report=" + path_text(first), "waitfile=" + path_text(release), "mark=" + path_text(mark), "exit=0" });
		QElapsedTimer timer;
		timer.start();
		test_map();
		const qint64 returned_after = timer.elapsed();
		check(wait_until([&]() { return file_exists(first); }, 30'000) && HiveWE::qa_program_ends.isEmpty() && returned_after < 20'000,
			  "running: Test Map returns while the program runs (" + QString::number(returned_after) + " ms)");

		configure_stub({ "report=" + path_text(second), "exit=0" });
		HiveWE::qa_program_ends.clear();
		window.play_test();
		check(ended(1) && file_exists(second) && !file_exists(mark) && HiveWE::qa_program_ends.size() == 1,
			  "running: Test Map again starts a second one beside it");

		Editor editor = open_editor();
		editor.program()->setText(path_text(root / "another.exe"));
		editor.warcraft()->click();
		editor.close(QDialogButtonBox::Ok);
		pump_for(500);
		check(value(setting::with) == "warcraft" && !file_exists(mark) && HiveWE::qa_program_ends.size() == 1,
			  "running: changing the settings leaves it running");
		write_file(release, "go");
		check(ended(2) && HiveWE::qa_program_ends.value(1) == "exit 0" && read_file(mark) == "done failed_prints=0\n" && no_box_after_end(),
			  "running: the first program then finishes by itself with exit code 0");
	}

	// --- A command line longer than Windows allows ---------------------------------------------------------------------------------------
	{
		configure_stub({ QString(40'000, 'a'), "{map}" });
		const int alerts = HiveWE::qa_silenced_alerts;
		QElapsedTimer timer;
		timer.start();
		test_map();
		auto box = next_box();
		const QString start = "The map was saved, but the test program could not be started.\n\n" + path_text(stub) + "\n";
		const QString reason = box ? box->text().mid(start.size()) : QString("no box");
		check(usual(box, QMessageBox::Critical, alerts) && box->text().startsWith(start) && !reason.isEmpty() && reason.size() < 500
				  && HiveWE::qa_program_ends.size() == 1 && HiveWE::qa_program_ends.value(0).startsWith("failed ") && timer.elapsed() < 20'000,
			  "long command line (over 32767 characters): could not be started: " + reason);
		check(press(box, "Close"), "long command line: closed");
	}

	const auto copy_map = [&](const fs::path& folder) {
		std::error_code copy_ec;
		fs::create_directories(folder.parent_path(), copy_ec);
		fs::copy(fs::path("data") / "test map", folder, fs::copy_options::recursive, copy_ec);
		if (!copy_ec) {
			open_map(folder);
		}
		return check(!copy_ec, "a map copy was made and opened: " + path_text(folder));
	};

	// --- A map folder named like a map file: one argument, whatever its characters --------------------------------------------------------
	if (const fs::path folder = root / L"My Ü maps" / L"My map & more 100% ^.w3x"; copy_map(folder)) {
		const fs::path report = root / "w3x.txt";
		configure_stub({ "report=" + path_text(report), "{map}", "after" });
		test_map();
		check(ended(1) && HiveWE::qa_program_ends == QStringList { "exit 0" } && no_box_after_end(), "w3x map: the program ran");
		QStringList received;
		for (const QString& line : read_file(report).split('\n', Qt::SkipEmptyParts)) {
			if (line.startsWith("arg=")) {
				received << line.mid(4);
			}
		}
		check(received == QStringList { "--qa-test-stub", "report=" + path_text(report), path_text(folder), "after" },
			  "w3x map: it arrives as one intact argument: " + received.join(" | "));
	}

	// --- Only .exe programs: Windows runs a batch file through cmd.exe, which reads the command line as commands ---------------------------
	{
		// Every script only leaves "<its own name>.ran" beside itself. The planted ones are what cmd.exe would run if it ever took a part of
		// a path or an argument as a command. Each row names the program as the one this QA run may start, so a launch would really happen.
		const fs::path batch_work = root / "batch work";
		const std::string leave_a_mark = "@echo off\r\n> \"%~f0.ran\" echo ran\r\n";
		std::vector<fs::path> scripts;
		const auto script = [&](const fs::path& relative) {
			const fs::path file = (root / relative).make_preferred();
			write_file(file, leave_a_mark);
			scripts.push_back(file);
			return file;
		};
		script(fs::path("batch work") / "hurt" / "map.bat");
		script(fs::path("batch work") / "hurt" / "record.bat");
		const fs::path batch = script(fs::path("batch") / "record.bat");
		const fs::path batch_upper = script(fs::path("batch") / "record upper.CMD");
		const fs::path batch_ampersand = script(fs::path("bat&hurt") / "record.bat");
		const fs::path batch_spaced = script(fs::path("spaced batch") / "record.bat");
		const fs::path batch_comma = script(fs::path("a,b") / "record.bat");
		const fs::path batch_semicolon = script(fs::path("c;d") / "record.bat");
		const fs::path batch_equals = script(fs::path("e=f") / "record.bat");
		const fs::path batch_caret = script(fs::path("g^h") / "record.bat");
		// The path prefixes.
		for (const char* prefix : { "bat.bat", "spaced.bat", "a.bat", "c.bat", "e.bat", "gh/record.bat" }) {
			script(prefix);
		}

		// Real programs under names that are not allowed: copies of the stand-in beside its libraries, which would write the report.
		const fs::path report = root / "refused report.txt";
		const QStringList stub_arguments { "--qa-test-stub", "report=" + path_text(report), "{map}" };
		const fs::path com = (stub_folder / L"hivewe qa stub.com").make_preferred();
		const fs::path bare = (stub_folder / L"hivewe qa stub bare").make_preferred();
		const fs::path upper = (stub_folder / L"HIVEWE QA STUB UPPER.EXE").make_preferred();
		bool copies = true;
		for (const fs::path& copy : { com, bare, upper }) {
			std::error_code stub_ec;
			fs::copy_file(stub, copy, fs::copy_options::overwrite_existing, stub_ec);
			copies = copies && !stub_ec;
		}
		check(copies, "only .exe: the stand-in was copied under other names");

		const auto nothing_ran = [&]() {
			return !file_exists(report) && !file_exists(batch_work / "made.txt")
				&& std::ranges::none_of(scripts, [](const fs::path& file) { return file_exists(fs::path(file.native() + L".ran")); });
		};
		const auto refused = [&](const QString& name, const fs::path& program, const QStringList& arguments) {
			configure(program, arguments, batch_work);
			HiveWE::qa_runnable_program = path_text(program);
			test_map();
			wait_until([]() { return !HiveWE::qa_program_ends.isEmpty() || !failure_boxes().isEmpty(); }, 30'000);
			pump_for(500);
			const auto boxes = failure_boxes();
			const QString text = boxes.size() == 1 ? boxes.front()->text() : QString("no box");
			check(nothing_ran(), "only .exe, " + name + ": no program and no part of a path or an argument ran");
			check(HiveWE::qa_program_launches.isEmpty() && HiveWE::qa_program_ends.isEmpty()
					  && text == "The map was saved, but the test program could not be started.\n\n" + path_text(program)
						  + "\nOnly .exe programs can be started.",
				  "only .exe, " + name + ": refused in the could not be started box: " + text);
			for (QMessageBox* open : boxes) {
				press(open, "Close");
			}
		};

		if (const fs::path folder = root / "plain maps (1)" / "map one"; copy_map(folder)) {
			refused(".bat, harmless path and arguments", batch, { "{map}", "second" });
			refused(".CMD in capitals", batch_upper, { "{map}" });
			refused("a dot behind .bat", fs::path(batch.native() + L"."), { "{map}" });
			refused(".com", com, stub_arguments);
			refused("no extension", bare, stub_arguments);
			refused("a stream name behind .exe", fs::path(stub.native() + L"::$DATA"), stub_arguments);
			refused("a dot behind .exe", fs::path(stub.native() + L"."), stub_arguments);
			refused("& in an argument", batch, { "x&hurt\\map", "{map}" });
			refused("| in an argument", batch, { "x|hurt\\map" });
			refused("< and > in arguments", batch, { "x<y", "x>made.txt" });
			refused("quotes in an argument", batch, { "a\"b", "c d\"&hurt\\map" });
			refused("& in its own path", batch_ampersand, { "{map}" });
			refused("a path with spaces and a quoted argument", batch_spaced, { "two words" });
			refused(", in its own path", batch_comma, {});
			refused("; in its own path", batch_semicolon, {});
			refused("= in its own path", batch_equals, {});
			refused("^ in its own path", batch_caret, {});

			// The same stand-in under a name in capitals is started.
			configure(upper, stub_arguments, work);
			HiveWE::qa_runnable_program = path_text(upper);
			test_map();
			check(ended(1) && HiveWE::qa_program_ends == QStringList { "exit 0" } && no_box_after_end()
					  && read_file(report).split('\n').contains("arg=" + path_text(folder)),
				  "only .exe: .EXE in capitals is started and gets the map");
			fs::remove(report, ec);
		}
		if (const fs::path folder = root / "x&hurt" / "map"; copy_map(folder)) {
			refused("& in a map path without spaces", batch, { "{map}" });
			refused("& behind --map=", batch, { "--map={map}" });
		}
		if (const fs::path folder = root / "x & hurt" / "map one"; copy_map(folder)) {
			refused("& in a map path with spaces", batch, { "{map}" });
		}
		if (const fs::path folder = root / "p%OS%q" / "map"; copy_map(folder)) {
			refused("% in the map path", batch, { "{map}" });
		}
		HiveWE::qa_runnable_program = path_text(stub);
	}

	// --- HiveWE quits while the program runs: checked by whoever started this run --------------------------------------------------------
	if (script_out.empty()) {
		check(true, "SKIPPED: a program that outlives HiveWE needs --qa-script-out");
	} else {
		const fs::path survivor = to_path(HiveWE::qa_script_out + ".survivor");
		const fs::path started = to_path(HiveWE::qa_script_out + ".survivor-started");
		fs::remove(survivor, ec);
		fs::remove(started, ec);
		configure(stub,
				  { "--qa-test-stub", "report=" + path_text(fs::absolute(started)),
					"waitparent=" + QString::number(GetCurrentProcessId()), "flood=8", "mark=" + path_text(fs::absolute(survivor)) },
				  {});
		test_map();
		check(wait_until([&]() { return file_exists(started); }, 30'000) && !file_exists(survivor),
			  "quit: a program is running; after HiveWE has quit it must write " + path_text(survivor));
	}
}
