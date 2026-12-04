#include "settings_editor.h"

#include <QSettings>
#include <QFile>
#include <QMessageBox>
#include <QPointer>
#include <QTextBlock>
#include <QTextCursor>
#include <QTimer>

#include "main_window/theme.h"
#include "test_launch_dialogs.h"
#include "wmprotect_setup_ui.h"

import std;
import TestLaunch;
import WmProtectSetup;

void setTestArgs(Ui::SettingsEditor &ui) {
	ui.testArgs->setText(ui.userArgs->text() + " -mapdiff " + QString::fromStdString(std::string("") + char(ui.diff->currentIndex() + '0')) +
						(ui.windowmode->currentText() != "Default" ? " -windowmode " + QString([](int x) {
		switch (x) { case 1: return "windowed"; case 2: return "windowedfullscreen"; default: return "fullscreen";} }(ui.windowmode->currentIndex())) : "") +
						(ui.testhd->currentText() != "Default" ? " -hd " + QString([](int x) {
		switch (x) { case 1: return "1"; default: return "0";} }(ui.testhd->currentIndex())) : "") +
						(ui.testteen->currentText() != "Default" ? " -teen " + QString([](int x) {
		switch (x) { case 1: return "1"; default: return "0"; } }(ui.testteen->currentIndex())) : "") +
						" -testmapprofile " + ui.profile->text() + " -fixedseed " + (ui.fixedseed->isChecked() ? "1" : "0") + (ui.nowfpause->isChecked() ? " -nowfpause" : ""));
};

SettingsEditor::SettingsEditor(QWidget* parent)
	: QDialog(parent) {
	ui.setupUi(this);
	if (theme::current_is_flat()) {
		// Flat mockup: combo boxes keep a compact width and the Testing labels sit left of their fields.
		for (auto* combo : findChildren<QComboBox*>()) {
			combo->setMaximumWidth(200);
		}
		ui.formLayout_4->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
		ui.formLayout_4->setVerticalSpacing(8);
		ui.formLayout_2->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
		ui.formLayout_2->setVerticalSpacing(8);
		ui.testingLayout->setSpacing(8);
		ui.programForm->setVerticalSpacing(8);
	}
	setup_program_options();
	setup_packer_row();
	QSettings settings;
	ui.theme->setCurrentText(settings.value("theme", "Dark").toString());
	ui.comments->setChecked(settings.value("comments", "True").toString() != "False");
	ui.flavour->setCurrentText(settings.value("flavour").toString());
	ui.hd->setChecked(settings.value("hd", "True").toString() != "False");
	ui.teen->setChecked(settings.value("teen", "False").toString() != "False");

	ui.userArgs->setText(settings.value("userArgs", "").toString());
	ui.diff->setCurrentText(settings.value("diff", "Normal").toString());
	ui.windowmode->setCurrentText(settings.value("windowmode", "Default").toString());
	ui.testhd->setCurrentText(settings.value("testhd", "Default").toString());
	ui.testteen->setCurrentText(settings.value("testteen", "Default").toString());
	ui.profile->setText(settings.value("profile", "HiveWE").toString());
	ui.fixedseed->setChecked(settings.value("fixedseed", "True").toString() != "False");
	ui.nowfpause->setChecked(settings.value("nowfpause", "True").toString() != "False");

	const bool another_program = settings.value(test_launch::setting::with).toString() == "program";
	(another_program ? ui.testWithProgram : ui.testWithWarcraft)->setChecked(true);
	ui.testProgram->setText(settings.value(test_launch::setting::program).toString());
	ui.testProgram->setCursorPosition(0);
	ui.testProgramArguments->setPlainText(settings.value(test_launch::setting::arguments).toString());
	ui.testProgramArguments->moveCursor(QTextCursor::End);
	ui.testProgramFolder->setText(settings.value(test_launch::setting::folder).toString());
	ui.testProgramFolder->setCursorPosition(0);
	update_program_states();
	packer->setText(settings.value(wmprotect_setting::packer).toString());
	packer->setCursorPosition(0);

	connect(ui.userArgs, &QLineEdit::textChanged, [&]() { setTestArgs(ui); });
	connect(ui.diff, &QComboBox::currentTextChanged, [&]() { setTestArgs(ui); });
	connect(ui.windowmode, &QComboBox::currentTextChanged, [&]() { setTestArgs(ui); });
	connect(ui.testhd, &QComboBox::currentTextChanged, [&]() { setTestArgs(ui); });
	connect(ui.testteen, &QComboBox::currentTextChanged, [&]() { setTestArgs(ui); });
	connect(ui.profile, &QLineEdit::textChanged, [&]() { setTestArgs(ui); });
	connect(ui.fixedseed, &QCheckBox::checkStateChanged, [&]() { setTestArgs(ui); });
	connect(ui.nowfpause, &QCheckBox::checkStateChanged, [&]() { setTestArgs(ui); });
	emit ui.nowfpause->checkStateChanged(Qt::CheckState::Unchecked);


	connect(ui.buttonBox, &QDialogButtonBox::accepted, [&]() {
		// A theme that fails to apply is not saved: it would break the next start.
		const QString previous_theme = QSettings().value("theme", "Dark").toString();
		save();
		if (const QString error = theme::apply_from_settings(); !error.isEmpty()) {
			QSettings().setValue("theme", previous_theme);
			QMessageBox::warning(this, "Theme", error + "\n\nThe theme was not changed.");
		}
		emit accept();
		close();
	});

	connect(ui.buttonBox, &QDialogButtonBox::rejected, [&]() {
		emit reject();
		close();
	});
	show();
}

void SettingsEditor::setup_program_options() {
	// Both option groups and "Test with" share one label column, as wide as its widest label.
	ui.label_7->ensurePolished();
	const int label_width = ui.label_7->sizeHint().width();
	for (QLabel* label : { ui.testWithLabel, ui.label, ui.programLabel }) {
		label->setMinimumWidth(label_width);
	}

	for (QPushButton* button : { ui.setupWarmash, ui.testProgramBrowse, ui.testInsertMap, ui.testProgramFolderBrowse }) {
		button->setMinimumWidth(88);
		button->setProperty("testButton", true);
	}

	const auto add_state = [this](QWidget* field, QLayout* row_layout, QWidget* row_widget) {
		auto* state = new FieldState(field, false, ui.programOptions);
		int row = -1;
		QFormLayout::ItemRole role {};
		if (row_layout) {
			ui.programForm->getLayoutPosition(row_layout, &row, &role);
		} else {
			ui.programForm->getWidgetPosition(row_widget, &row, &role);
		}
		ui.programForm->insertRow(row + 1, QString(), state);
		return state;
	};
	program_state = add_state(ui.testProgram, ui.programRow, nullptr);
	arguments_state = add_state(ui.testProgramArguments, nullptr, ui.testProgramArguments);
	folder_state = add_state(ui.testProgramFolder, ui.folderRow, nullptr);
	program_state->setObjectName("testProgramState");
	arguments_state->setObjectName("testProgramArgumentsState");
	folder_state->setObjectName("testProgramFolderState");

	connect(ui.testProgram, &QLineEdit::textChanged, this, [this]() { update_program_states(); });
	connect(ui.testProgramArguments, &QPlainTextEdit::textChanged, this, [this]() { update_program_states(); });
	connect(ui.testProgramFolder, &QLineEdit::textChanged, this, [this]() { update_program_states(); });
	connect(ui.testInsertMap, &QPushButton::clicked, this, [this]() { insert_map_placeholder(); });
	connect(ui.testProgramBrowse, &QPushButton::clicked, this, [this]() {
		const QString picked
			= test_launch::pick_file(this, "Choose the Test Program", ui.testProgram->text(), "Programs (*.exe)");
		if (!picked.isEmpty()) {
			ui.testProgram->setText(picked);
			ui.testProgram->setCursorPosition(0);
		}
	});
	connect(ui.testProgramFolderBrowse, &QPushButton::clicked, this, [this]() {
		if (const QString picked = test_launch::pick_folder(this, "Working Folder", ui.testProgramFolder->text()); !picked.isEmpty()) {
			ui.testProgramFolder->setText(picked);
			ui.testProgramFolder->setCursorPosition(0);
		}
	});

	const auto show_program_options = [this](const bool another_program) {
		ui.warcraftOptions->setVisible(!another_program);
		ui.programOptions->setVisible(another_program);
		ui.programNote->setVisible(another_program);
	};
	connect(ui.testWithProgram, &QRadioButton::toggled, this, show_program_options);
	show_program_options(ui.testWithProgram->isChecked());

	connect(ui.setupWarmash, &QPushButton::clicked, this, [this]() {
		auto* dialog = new WarMashSetupDialog(this);
		dialog->setAttribute(Qt::WA_DeleteOnClose);
		connect(dialog, &QDialog::accepted, this, [this, dialog]() {
			const TestProgramFields fields = dialog->fields();
			ui.testProgram->setText(fields.program);
			ui.testProgram->setCursorPosition(0);
			ui.testProgramArguments->setPlainText(fields.arguments);
			ui.testProgramArguments->moveCursor(QTextCursor::End);
			ui.testProgramFolder->setText(fields.folder);
			ui.testProgramFolder->setCursorPosition(0);
			if (packer->text().isEmpty()) {
				packer_autofill = true;
				packer_debounce->start();
			}
		});
		dialog->open();
	});
}

void SettingsEditor::setup_packer_row() {
	int at = ui.testingLayout->indexOf(ui.programOptions) + 1;

	auto* separator = new QFrame(ui.tab_1);
	separator->setObjectName("testSeparator");
	separator->setFrameShape(QFrame::HLine);
	ui.testingLayout->insertWidget(at++, separator);

	auto* row = new QHBoxLayout;
	auto* name = new QLabel("wmprotect", ui.tab_1);
	name->setMinimumWidth(ui.testWithLabel->minimumWidth());
	packer = new QLineEdit(ui.tab_1);
	packer->setObjectName("wmprotectPath");
	packer->setPlaceholderText("Path to wmprotect.exe");
	auto* browse = new QPushButton("Browse...", ui.tab_1);
	browse->setObjectName("wmprotectBrowse");
	browse->setAutoDefault(false);
	browse->setMinimumWidth(88);
	browse->setProperty("testButton", true);
	row->addWidget(name);
	row->addWidget(packer, 1);
	row->addWidget(browse);
	ui.testingLayout->insertLayout(at++, row);

	// The state and the hint stand below the field.
	const int indent = ui.testWithLabel->minimumWidth() + row->spacing();
	packer_state = new FieldState(packer, true, ui.tab_1);
	packer_state->setObjectName("wmprotectState");
	auto* hint = new QLabel("Used by Build Protected WarMash Map and Restore Source Backup.", ui.tab_1);
	hint->setProperty("hintLabel", true);
	hint->setWordWrap(true);
	for (QWidget* widget : std::initializer_list<QWidget*> { packer_state, hint }) {
		auto* indented = new QHBoxLayout;
		indented->setContentsMargins(indent, 0, 0, 0);
		indented->addWidget(widget);
		ui.testingLayout->insertLayout(at++, indented);
	}

	packer_gate = std::make_shared<PostGate>();
	packer_gate->target = this;
	// Also delays the first check until the fields hold the saved settings.
	packer_debounce = new QTimer(this);
	packer_debounce->setSingleShot(true);
	packer_debounce->setInterval(300);
	connect(packer_debounce, &QTimer::timeout, this, [this]() { check_packer_row(); });
	connect(packer, &QLineEdit::textChanged, this, [this]() {
		// An answer about another path must not stand below the new one.
		if (packer_cancel) {
			*packer_cancel = true;
		}
		++packer_check;
		packer_state->set(FieldState::Kind::none);
		packer_debounce->start();
	});
	connect(packer, &QLineEdit::textEdited, this, [this]() { packer_autofill = false; });
	connect(browse, &QPushButton::clicked, this, [this]() {
		const QPointer<SettingsEditor> alive(this);
		const QString picked = test_launch::pick_file(this, "Choose wmprotect.exe", packer->text(), "wmprotect (wmprotect.exe)");
		if (alive && !picked.isEmpty()) {
			packer->setText(picked);
			packer->setCursorPosition(0);
		}
	});
	packer_debounce->start();
}

void SettingsEditor::check_packer_row() {
	if (packer_cancel) {
		*packer_cancel = true;
	}
	packer_cancel = std::make_shared<std::atomic<bool>>(false);
	const int number = ++packer_check;
	const test_launch::Program program {
		.program = test_launch::path_from_text(ui.testProgram->text().toStdWString()),
		.arguments = ui.testProgramArguments->toPlainText().toStdWString(),
		.folder = {},
	};
	// Detached: a network path or a slow program must not hold the window. `this` is used only by the posted task.
	std::thread([this, number, program, path = test_launch::path_from_text(packer->text().toStdWString()), autofill = packer_autofill,
				 cancel = packer_cancel, to = packer_gate]() mutable {
		std::optional<std::filesystem::path> found;
		std::optional<wmprotect::PackerCheck> answer;
		try {
			if (path.empty() && autofill) {
				found = wmprotect::find_warmash_packer(program);
				path = found.value_or(path);
			}
			answer = wmprotect::check_packer_version(path, *cancel);
		} catch (const std::exception& e) {
			std::println("Settings: the wmprotect check failed: {}", e.what());
			answer = wmprotect::PackerCheck { .text = L"wmprotect could not be checked." };
		}
		if (!answer) {
			return;
		}
		to->post([this, number, answer = *answer, found]() {
			if (number != packer_check) {
				return;
			}
			if (found && packer->text().isEmpty()) {
				const QSignalBlocker blocker(packer);
				packer->setText(QString::fromStdWString(found->wstring()));
				packer->setCursorPosition(0);
			}
			packer_state->set(
				answer.usable ? FieldState::Kind::ok : FieldState::Kind::error,
				test_launch::shown_message(QString::fromStdWString(answer.text))
			);
		});
	}).detach();
}

SettingsEditor::~SettingsEditor() {
	if (packer_cancel) {
		*packer_cancel = true;
	}
	if (packer_gate) {
		packer_gate->close();
	}
}

void SettingsEditor::qa_show_packer_sample(const bool found) {
	{
		const QSignalBlocker blocker(packer);
		packer->setText(found ? "D:\\Games\\WarMash\\wmprotect\\build\\jpackage\\wmprotect\\wmprotect.exe" : "");
		packer->setCursorPosition(0);
	}
	packer_debounce->stop();
	if (packer_cancel) {
		*packer_cancel = true;
	}
	++packer_check;
	packer_state->set(
		found ? FieldState::Kind::ok : FieldState::Kind::error,
		found ? "wmprotect 0.0.0, interface 1" : "wmprotect not found. Choose wmprotect.exe or set up WarMash first."
	);
}

void SettingsEditor::update_program_states() {
	const auto program = test_launch::path_from_text(ui.testProgram->text().toStdWString());
	const std::wstring arguments = ui.testProgramArguments->toPlainText().toStdWString();
	const auto folder = test_launch::path_from_text(ui.testProgramFolder->text().toStdWString());

	const auto show = [](FieldState* state, const bool wrong, const FieldState::Kind kind, const char* message) {
		if (wrong) {
			state->set(kind, message);
		} else {
			state->set(FieldState::Kind::none);
		}
	};
	show(program_state, !program.empty() && !test_launch::program_exists(program), FieldState::Kind::error, "Program not found.");
	// Nothing to warn about while nothing is chosen.
	const bool anything_chosen = !program.empty() || !test_launch::argument_lines(arguments).empty();
	show(
		arguments_state, anything_chosen && !test_launch::has_map_placeholder(arguments), FieldState::Kind::warning,
		"No {map} in the arguments, so the program is not told which map to open."
	);
	show(folder_state, !test_launch::working_folder_usable(folder), FieldState::Kind::error, "Folder not found.");
}

void SettingsEditor::insert_map_placeholder() {
	QTextCursor cursor = ui.testProgramArguments->textCursor();
	// Behind a finished argument such as "-loadfile", the map is an argument of its own. "--map=" is continued.
	const QString line = cursor.block().text().trimmed();
	if (!cursor.hasSelection() && cursor.atBlockEnd() && !line.isEmpty() && !line.endsWith('=')) {
		cursor.insertText("\n");
	}
	cursor.insertText("{map}");
	ui.testProgramArguments->setTextCursor(cursor);
	ui.testProgramArguments->setFocus();
}

void SettingsEditor::show_testing_tab() {
	ui.tabs->setCurrentWidget(ui.tab_1);
}

void SettingsEditor::qa_show_test_state(const QString& state) {
	show_testing_tab();
	qa_show_packer_sample(true);

	// The Warcraft III values of the mockup, in place of the user's saved ones.
	ui.userArgs->clear();
	ui.diff->setCurrentText("Hard");
	ui.windowmode->setCurrentText("Default");
	ui.testhd->setCurrentText("SD");
	ui.testteen->setCurrentText("Default");
	ui.profile->setText("HiveWE");
	ui.fixedseed->setChecked(true);
	ui.nowfpause->setChecked(true);

	const bool errors = state == "a4";
	const bool filled = state == "a3" || errors;
	(state == "a1" ? ui.testWithWarcraft : ui.testWithProgram)->setChecked(true);

	QString program;
	QString arguments;
	QString folder;
	if (filled) {
		program = errors ? "C:\\Program Files\\Eclipse Adoptium\\jdk-21.0.11.10-hotspot\\bin\\javaw.exe"
						 : "C:\\Program Files\\Eclipse Adoptium\\jdk-21.0.12.101-hotspot\\bin\\javaw.exe";
		arguments = "-Xmx6g\n-cp\nD:\\Games\\WarMash\\desktop\\build\\install\\warsmash\\lib\\*\n"
					"com.etheller.warsmash.desktop.DesktopLauncher\n-window";
		if (!errors) {
			arguments += "\n-loadfile\n{map}";
		}
		folder = errors ? "D:\\Games\\WarMash-old\\core\\assets" : "D:\\Games\\WarMash\\core\\assets";
	}
	ui.testProgram->setText(program);
	ui.testProgram->setCursorPosition(0);
	ui.testProgramArguments->setPlainText(arguments);
	ui.testProgramFolder->setText(folder);
	ui.testProgramFolder->setCursorPosition(0);

	// Set last: the sample paths do not exist, so the checks above found errors.
	if (errors) {
		program_state->set(FieldState::Kind::error, "Program not found.");
		arguments_state->set(FieldState::Kind::warning, "No {map} in the arguments, so the program is not told which map to open.");
		folder_state->set(FieldState::Kind::error, "Folder not found.");
	} else {
		for (FieldState* line : { program_state, arguments_state, folder_state }) {
			line->set(FieldState::Kind::none);
		}
	}
}

void SettingsEditor::save() const {
	QSettings settings;
	settings.setValue("theme", ui.theme->currentText());
	settings.setValue("flavour", ui.flavour->currentText());
	settings.setValue("comments", ui.comments->isChecked() ? "True" : "False");
	settings.setValue("hd", ui.hd->isChecked() ? "True" : "False");
	settings.setValue("teen", ui.teen->isChecked() ? "True" : "False");
	settings.setValue("userArgs", ui.userArgs->text());
	settings.setValue("diff", ui.diff->currentText());
	settings.setValue("windowmode", ui.windowmode->currentText());
	settings.setValue("testhd", ui.testhd->currentText());
	settings.setValue("testteen", ui.testteen->currentText());
	settings.setValue("profile", ui.profile->text());
	settings.setValue("fixedseed", ui.fixedseed->isChecked() ? "True" : "False");
	settings.setValue("nowfpause", ui.nowfpause->isChecked() ? "True" : "False");
	settings.setValue("testArgs", ui.testArgs->text());

	const auto path = [](const QLineEdit* field) {
		return QString::fromStdWString(test_launch::path_from_text(field->text().toStdWString()).wstring());
	};
	settings.setValue(test_launch::setting::with, ui.testWithProgram->isChecked() ? "program" : "warcraft");
	settings.setValue(test_launch::setting::program, path(ui.testProgram));
	settings.setValue(test_launch::setting::arguments, ui.testProgramArguments->toPlainText());
	settings.setValue(test_launch::setting::folder, path(ui.testProgramFolder));
	settings.setValue(wmprotect_setting::packer, path(packer));
}