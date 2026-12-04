#include "test_launch_dialogs.h"

#include <QComboBox>
#include <QDateTime>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QStyle>
#include <QVBoxLayout>

#include "main_window/theme.h"

import std;
import TestLaunch;

namespace {
std::filesystem::path field_path(const QString& text) {
	return test_launch::path_from_text(text.toStdWString());
}

QString path_text(const std::filesystem::path& path) {
	return QString::fromStdWString(path.wstring());
}
}

FieldState::FieldState(QWidget* field, const bool keep_height, QWidget* parent)
	: QWidget(parent),
	  field(field),
	  icon(new QLabel(this)),
	  text(new QLabel(this)),
	  keep_height(keep_height) {
	auto* layout = new QHBoxLayout(this);
	layout->setContentsMargins(0, 0, 0, 0);
	layout->setSpacing(6);
	icon->setFixedSize(14, 14);
	text->setTextFormat(Qt::PlainText);
	text->setProperty("stateText", true);
	layout->addWidget(icon, 0, Qt::AlignTop);
	layout->addWidget(text, 1, Qt::AlignTop);
	// One line, as high as the icon or the text.
	setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
	setMinimumHeight(15);
	set(Kind::none);
}

void FieldState::set(const Kind kind, const QString& message) {
	const char* icon_name = nullptr;
	const char* field_state = "";
	switch (kind) {
		case Kind::none:
			break;
		case Kind::ok:
			icon_name = "state-ok";
			break;
		case Kind::warning:
			icon_name = "state-warning";
			field_state = "warning";
			break;
		case Kind::error:
			icon_name = "state-error";
			field_state = "error";
			break;
	}

	current_kind = kind;
	icon->setPixmap(icon_name ? theme::icon(icon_name).pixmap(QSize(14, 14), devicePixelRatioF()) : QPixmap());
	text->setText(message);
	// A neutral message starts where the fields start: no empty icon before it.
	icon->setVisible(icon_name || message.isEmpty());
	if (!keep_height) {
		setVisible(kind != Kind::none);
	}

	field->setProperty("fieldState", field_state);
	field->style()->unpolish(field);
	field->style()->polish(field);
}

QString FieldState::message() const {
	return text->text();
}

WarMashSetupDialog::WarMashSetupDialog(QWidget* parent)
	: QDialog(parent),
	  folder(new QLineEdit(this)),
	  java(new QComboBox(this)) {
	setWindowTitle("Set Up WarMash");
	setObjectName("warmashSetup");

	auto* layout = new QVBoxLayout(this);
	layout->setContentsMargins(11, 11, 11, 11);
	layout->setSpacing(6);

	folder->setObjectName("warmashFolder");
	folder->setPlaceholderText("The folder that contains gradlew.bat");

	java->setObjectName("warmashJava");
	java->setEditable(true);
	java->setInsertPolicy(QComboBox::NoInsert);
	java->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
	java->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

	folder_state = new FieldState(folder, true, this);
	java_state = new FieldState(java, true, this);

	const auto browse_button = [this](const QString& name) {
		auto* button = new QPushButton("Browse...", this);
		button->setObjectName(name);
		button->setAutoDefault(false);
		button->setMinimumWidth(88);
		button->setProperty("testButton", true);
		return button;
	};
	QPushButton* folder_browse = browse_button("warmashFolderBrowse");
	QPushButton* java_browse = browse_button("warmashJavaBrowse");

	auto* grid = new QGridLayout;
	grid->setContentsMargins(0, 0, 0, 0);
	grid->setHorizontalSpacing(6);
	grid->setVerticalSpacing(6);
	grid->addWidget(new QLabel("WarMash folder", this), 0, 0);
	grid->addWidget(folder, 0, 1);
	grid->addWidget(folder_browse, 0, 2);
	grid->addWidget(folder_state, 1, 1, 1, 2);
	grid->addWidget(new QLabel("Java", this), 2, 0);
	grid->addWidget(java, 2, 1);
	grid->addWidget(java_browse, 2, 2);
	grid->addWidget(java_state, 3, 1, 1, 2);
	grid->setColumnStretch(1, 1);
	layout->addLayout(grid);
	layout->addStretch(1);

	auto* reminder = new QLabel("After changing WarMash, run .\\gradlew.bat desktop:installDist in its folder. Otherwise the old build starts.", this);
	reminder->setWordWrap(true);
	reminder->setProperty("hintLabel", true);
	layout->addWidget(reminder);
	layout->addSpacing(6);

	auto* buttons = new QDialogButtonBox(this);
	fill_in = buttons->addButton("Fill In", QDialogButtonBox::AcceptRole);
	fill_in->setObjectName("warmashFillIn");
	cancel = buttons->addButton(QDialogButtonBox::Cancel);
	cancel->setObjectName("warmashCancel");
	layout->addWidget(buttons);

	connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

	// The installed Javas, newest first, so the newest one is preselected.
	const auto variable = [](const char* name) { return field_path(qEnvironmentVariable(name)); };
	std::filesystem::path program_files = variable("ProgramW6432");
	if (program_files.empty()) {
		program_files = variable("ProgramFiles");
	}
	for (const auto& install : test_launch::find_java_installs(test_launch::java_search_folders(variable("JAVA_HOME"), program_files))) {
		java->addItem(path_text(install.home / L"bin" / L"javaw.exe"));
	}
	any_java_found = java->count() > 0;
	java->lineEdit()->setCursorPosition(0);

	connect(folder, &QLineEdit::textChanged, this, [this]() { update_states(); });
	connect(java, &QComboBox::editTextChanged, this, [this]() { update_states(); });
	connect(java, &QComboBox::activated, this, [this]() { java->lineEdit()->setCursorPosition(0); });
	connect(folder_browse, &QPushButton::clicked, this, [this]() {
		if (const QString picked = test_launch::pick_folder(this, "WarMash Folder", folder->text()); !picked.isEmpty()) {
			folder->setText(picked);
		}
	});
	connect(java_browse, &QPushButton::clicked, this, [this]() {
		const QString picked = test_launch::pick_file(
			this, "Choose Java", java->currentText(), "Java (javaw.exe java.exe);;Programs (*.exe)"
		);
		if (!picked.isEmpty()) {
			java->setEditText(picked);
			java->lineEdit()->setCursorPosition(0);
		}
	});

	folder->setFocus();
	update_states();
	resize(700, 232);
}

void WarMashSetupDialog::update_states() {
	const std::filesystem::path warmash = field_path(folder->text());
	bool folder_ok = false;
	if (warmash.empty()) {
		folder_state->set(FieldState::Kind::none);
	} else if (const auto jar = test_launch::warmash_installed_jar(warmash)) {
		const QString built = QFileInfo(path_text(*jar)).lastModified().toString("yyyy-MM-dd HH:mm");
		folder_state->set(FieldState::Kind::ok, "Installed build found, from " + built + ".");
		folder_ok = true;
	} else {
		folder_state->set(FieldState::Kind::error, "No installed build. Run .\\gradlew.bat desktop:installDist in this folder.");
	}

	const std::filesystem::path program = field_path(java->currentText());
	bool java_ok = false;
	if (program.empty()) {
		if (any_java_found) {
			java_state->set(FieldState::Kind::none);
		} else {
			java_state->set(FieldState::Kind::warning, "No Java found. Choose javaw.exe with Browse...");
		}
	} else if (!test_launch::program_exists(program)) {
		java_state->set(FieldState::Kind::error, "Program not found.");
	} else if (const auto version = test_launch::read_java_version(test_launch::java_home_of(program)); !version) {
		java_state->set(FieldState::Kind::warning, "Java version unknown.");
		java_ok = true;
	} else if (version->major() < test_launch::warmash_java_major) {
		java_state->set(
			FieldState::Kind::error,
			QString("Java %1 found. WarMash needs Java %2 or newer.")
				.arg(QString::fromStdString(version->text), QString::number(test_launch::warmash_java_major))
		);
	} else {
		java_state->set(FieldState::Kind::ok, "Java " + QString::fromStdString(version->text));
		java_ok = true;
	}

	fill_in->setEnabled(folder_ok && java_ok);
	const bool any_error = folder_state->kind() == FieldState::Kind::error || java_state->kind() == FieldState::Kind::error;
	(any_error ? cancel : fill_in)->setDefault(true);
}

TestProgramFields WarMashSetupDialog::fields() const {
	std::filesystem::path program = field_path(java->currentText());
	program.make_preferred();
	const auto preset = test_launch::warmash_preset(test_launch::java_window_program(program), field_path(folder->text()));
	return { path_text(preset.program), QString::fromStdWString(preset.arguments), path_text(preset.folder) };
}

void WarMashSetupDialog::qa_show_state(const QString& state) {
	const bool too_old = state == "a7";
	// The sample content replaces what was found on this computer.
	java->clear();
	any_java_found = true;
	java->addItem(too_old ? "C:\\Program Files\\Eclipse Adoptium\\jdk-17.0.11.9-hotspot\\bin\\javaw.exe"
						  : "C:\\Program Files\\Eclipse Adoptium\\jdk-21.0.12.101-hotspot\\bin\\javaw.exe");
	java->lineEdit()->setCursorPosition(0);
	folder->setText(state == "a5" ? "" : "D:\\Games\\WarMash");
	folder->setCursorPosition(0);

	// Set last: the sample paths do not exist, so the checks above found errors.
	if (state == "a5") {
		folder->setFocus();
		folder_state->set(FieldState::Kind::none);
		java_state->set(FieldState::Kind::ok, "Java 21.0.12");
	} else if (too_old) {
		folder_state->set(FieldState::Kind::error, "No installed build. Run .\\gradlew.bat desktop:installDist in this folder.");
		java_state->set(FieldState::Kind::error, "Java 17.0.11 found. WarMash needs Java 21 or newer.");
	} else {
		folder_state->set(FieldState::Kind::ok, "Installed build found, from 2026-11-27 18:40.");
		java_state->set(FieldState::Kind::ok, "Java 21.0.12");
	}
	fill_in->setEnabled(state == "a6");
	(too_old ? cancel : fill_in)->setDefault(true);
}

namespace {
QMessageBox* failure_box(
	QWidget* parent, const QMessageBox::Icon icon, const QString& text, const QString& details = {}, const bool with_settings = true
) {
	auto* box = new QMessageBox(parent);
	box->setWindowTitle("Test Map");
	box->setIcon(icon);
	// Paths and program output are never read as rich text.
	box->setTextFormat(Qt::PlainText);
	box->setText(text);
	// Added before the other buttons, so "Show Details..." stands left of "Open Settings".
	if (!details.isEmpty()) {
		box->setDetailedText(details);
	}
	QPushButton* open_settings = nullptr;
	if (with_settings) {
		open_settings = box->addButton("Open Settings", QMessageBox::ActionRole);
		open_settings->setObjectName("testMapOpenSettings");
		box->setDefaultButton(open_settings);
	}
	QPushButton* close = box->addButton("Close", QMessageBox::RejectRole);
	box->setEscapeButton(close);
	if (!open_settings) {
		box->setDefaultButton(close);
	}
	return box;
}

/// A box that says why a project was not run.
QMessageBox* not_run_box(QWidget* parent, const QString& reason, const QString& details = {}, const bool with_settings = false) {
	return failure_box(
		parent, QMessageBox::Critical, "The map was saved, but the project was not run.\n\n" + reason, details, with_settings
	);
}

/// Short enough that even a line of the widest letters fits the widest label of a message box, which would otherwise cut text off.
constexpr qsizetype max_shown_word = 80;
constexpr qsizetype max_shown_path = 400;
constexpr qsizetype max_shown_message = 500;

/// Line ends and other control characters become spaces: outside text must not lay out the box.
QString without_controls(QString text) {
	for (QChar& c : text) {
		const QChar::Category category = c.category();
		if (category == QChar::Other_Control || category == QChar::Separator_Line || category == QChar::Separator_Paragraph) {
			c = ' ';
		}
	}
	return text;
}

/// The label of a message box wraps at spaces only, so a longer word is broken here, behind a path separator where there is one.
QString break_long_words(const QString& text) {
	QStringList words = text.split(' ');
	for (QString& word : words) {
		QString broken;
		qsizetype start = 0;
		while (word.size() - start > max_shown_word) {
			const QStringView line = QStringView(word).mid(start, max_shown_word);
			qsizetype length = std::max(line.lastIndexOf(u'\\'), line.lastIndexOf(u'/')) + 1;
			if (length < max_shown_word / 2) {
				// Never between the two halves of one character.
				length = line.back().isHighSurrogate() ? max_shown_word - 1 : max_shown_word;
			}
			broken += QStringView(word).mid(start, length);
			broken += '\n';
			start += length;
		}
		word = broken + word.mid(start);
	}
	return words.join(' ');
}
}

namespace test_launch {
QString pick_file(QWidget* parent, const QString& title, const QString& current, const QString& filter) {
	const QString start = path_text(field_path(current));
	const QString picked = qa_picker ? qa_picker(title, start) : QFileDialog::getOpenFileName(parent, title, start, filter);
	return QDir::toNativeSeparators(picked);
}

QString pick_folder(QWidget* parent, const QString& title, const QString& current) {
	const QString start = path_text(field_path(current));
	const QString picked = qa_picker ? qa_picker(title, start) : QFileDialog::getExistingDirectory(parent, title, start);
	return QDir::toNativeSeparators(picked);
}

QMessageBox* program_not_found_box(QWidget* parent, const QString& program) {
	const QString reason = program.isEmpty() ? QString("No program is chosen.") : "Program not found:\n" + program;
	return failure_box(parent, QMessageBox::Critical, "The map was saved, but the test program was not started.\n\n" + reason);
}

QMessageBox* folder_not_found_box(QWidget* parent, const QString& folder) {
	return failure_box(
		parent, QMessageBox::Critical, "The map was saved, but the test program was not started.\n\nWorking folder not found:\n" + folder
	);
}

QMessageBox* start_failed_box(QWidget* parent, const QString& program, const QString& system_error) {
	return failure_box(
		parent, QMessageBox::Critical, "The map was saved, but the test program could not be started.\n\n" + program + "\n" + system_error
	);
}

QMessageBox* stopped_early_box(QWidget* parent, const QString& program_name, const int seconds, const int exit_code, const QString& output) {
	const QString text = QString("%1 stopped %2 %3 after it started (exit code %4).\nCheck the arguments and the working folder.")
							 .arg(program_name, QString::number(seconds), seconds == 1 ? "second" : "seconds", QString::number(exit_code));
	return failure_box(parent, QMessageBox::Warning, text, output);
}

QString shown_path(const QString& path) {
	QString text = without_controls(path);
	if (text.size() > max_shown_path) {
		QString head = text.left(max_shown_path / 2);
		if (head.back().isHighSurrogate()) {
			head.chop(1);
		}
		QString tail = text.right(max_shown_path / 2);
		if (tail.front().isLowSurrogate()) {
			tail.remove(0, 1);
		}
		text = head + "..." + tail;
	}
	return break_long_words(text);
}

QString shown_message(const QString& message) {
	QString text = without_controls(message);
	if (text.size() > max_shown_message) {
		text.truncate(max_shown_message);
		if (text.back().isHighSurrogate()) {
			text.chop(1);
		}
		text += "...";
	}
	return break_long_words(text);
}

QMessageBox* project_failed_box(QWidget* parent, const QString& location, const QString& message, const QString& output) {
	QString text = "The map was saved, but the project run failed.\n\n";
	if (!location.isEmpty()) {
		text += shown_path(location) + "\n";
	}
	return failure_box(parent, QMessageBox::Warning, text + shown_message(message), output, false);
}

QMessageBox* project_refused_box(QWidget* parent, const QString& cli, const QString& output) {
	return not_run_box(
		parent,
		"The WarMash extension did not accept the command (exit code 2).\nIt may be too old:\n" + shown_path(cli)
			+ "\n\nInstall the newest WarMash extension in VS Code, then use Test Map again.",
		output
	);
}

QMessageBox* project_running_box(QWidget* parent) {
	return failure_box(
		parent, QMessageBox::Warning,
		"WarMash is still running this project's map.\n\nClose the game, then use Test Map again.\nNothing was saved and nothing was started.",
		{}, false
	);
}

QMessageBox* project_file_box(QWidget* parent, const QString& file, const QString& reason) {
	return not_run_box(parent, "This project file cannot be used:\n" + shown_path(file) + "\n" + shown_message(reason));
}

QMessageBox* node_not_found_box(QWidget* parent) {
	return not_run_box(parent, "Node.js was not found.\nInstall Node.js 22 or newer, then restart HiveWE.");
}

QMessageBox* node_too_old_box(QWidget* parent, const QString& version, const QString& node) {
	return not_run_box(
		parent, "Node.js " + version + " is too old:\n" + shown_path(node) + "\nInstall Node.js 22 or newer, then restart HiveWE."
	);
}

QMessageBox* extension_not_found_box(QWidget* parent) {
	return not_run_box(parent, "WarMash extension not found in VS Code.\nInstall the newest WarMash extension in VS Code.");
}

QMessageBox* no_command_line_box(QWidget* parent, const QString& cli) {
	return not_run_box(
		parent,
		"The installed WarMash extension has no command line:\n" + shown_path(cli) + "\nInstall the newest WarMash extension in VS Code."
	);
}

QMessageBox* project_path_box(QWidget* parent, const QString& folder) {
	return not_run_box(
		parent,
		"Java cannot receive some characters in the project folder path:\n" + shown_path(folder)
			+ "\nMove the project to a path without these characters."
	);
}

QMessageBox* warmash_path_box(QWidget* parent, const QString& folder) {
	return not_run_box(
		parent,
		"Java cannot receive some characters in the WarMash folder path:\n" + shown_path(folder)
			+ "\nMove WarMash to a path without these characters,\nthen choose that folder in Settings.",
		{}, true
	);
}

QMessageBox* qa_show_failure_box(QWidget* parent, const QString& state) {
	QMessageBox* box = nullptr;
	if (state == "f1") {
		box = program_not_found_box(parent, "C:\\Program Files\\Eclipse Adoptium\\jdk-21.0.11.10-hotspot\\bin\\javaw.exe");
	} else if (state == "f1-empty") {
		box = program_not_found_box(parent, {});
	} else if (state == "f2") {
		box = folder_not_found_box(parent, "D:\\Games\\WarMash-old\\core\\assets");
	} else if (state == "f3") {
		box = start_failed_box(parent, "D:\\Tools\\launcher.exe", "Access is denied.");
	} else {
		box = stopped_early_box(
			parent, "javaw.exe", 1, 1,
			"Error: Could not find or load main class\ncom.etheller.warsmash.desktop.DesktopLauncher\n"
			"Caused by: java.lang.ClassNotFoundException:\ncom.etheller.warsmash.desktop.DesktopLauncher"
		);
	}
	if (state == "f4") {
		// The only other button with this role is the box's own "Show Details..." button. Clicked before the box is shown, so it opens at
		// its final size.
		for (QAbstractButton* button : box->buttons()) {
			if (box->buttonRole(button) == QMessageBox::ActionRole && button->objectName() != "testMapOpenSettings") {
				button->click();
				break;
			}
		}
	}
	box->show();
	return box;
}
}
