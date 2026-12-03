#include "warmash_build_dialog.h"

#include <QCheckBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QRadioButton>
#include <QScreen>
#include <QScrollArea>
#include <QStyle>
#include <QVBoxLayout>

#include "test_launch_dialogs.h"
#include "main_window/theme.h"

import std;

namespace {
constexpr int window_width = 740;
constexpr int margin = 11;
constexpr int spacing = 6;
constexpr int label_width = 110;
/// Where the fields start, for the lines below them.
constexpr int field_indent = label_width + spacing;

QFrame* separator(QWidget* parent) {
	auto* line = new QFrame(parent);
	line->setObjectName("testSeparator");
	line->setFrameShape(QFrame::HLine);
	return line;
}

QLabel* hint(const QString& text, QWidget* parent) {
	auto* label = new QLabel(text, parent);
	label->setTextFormat(Qt::PlainText);
	label->setProperty("hintLabel", true);
	label->setWordWrap(true);
	return label;
}

QPushButton* button(const QString& text, const QString& name, QWidget* parent) {
	auto* result = new QPushButton(text, parent);
	result->setObjectName(name);
	result->setAutoDefault(false);
	result->setMinimumWidth(88);
	result->setProperty("testButton", true);
	return result;
}

/// A line below a field, in the column of the fields.
void add_indented(QVBoxLayout* layout, QWidget* widget) {
	auto* indented = new QHBoxLayout;
	indented->setContentsMargins(field_indent, 0, 0, 0);
	indented->addWidget(widget);
	layout->addLayout(indented);
}

QHBoxLayout* field_row(QVBoxLayout* layout, const QString& label, QWidget* parent) {
	auto* row = new QHBoxLayout;
	row->setSpacing(spacing);
	auto* name = new QLabel(label, parent);
	name->setFixedWidth(label_width);
	row->addWidget(name);
	layout->addLayout(row);
	return row;
}

QLineEdit* line_edit(const QString& name, QWidget* parent) {
	auto* edit = new QLineEdit(parent);
	edit->setObjectName(name);
	return edit;
}

QLineEdit* password_edit(const QString& name, QWidget* parent) {
	QLineEdit* edit = line_edit(name, parent);
	edit->setEchoMode(QLineEdit::Password);
	return edit;
}

void set_path(QLineEdit* edit, const QString& path) {
	edit->setText(path);
	// A long path shows its start.
	edit->setCursorPosition(0);
}

void clear_layout(QLayout* layout) {
	while (QLayoutItem* item = layout->takeAt(0)) {
		delete item->widget();
		delete item;
	}
}
}

WarMashBuildDialog::WarMashBuildDialog(QWidget* parent)
	: QDialog(parent) {
	setWindowTitle("Build Protected WarMash Map");
	setObjectName("warmashBuild");
	setWindowModality(Qt::WindowModal);

	auto* layout = new QVBoxLayout(this);
	layout->setContentsMargins(0, 0, 0, 0);
	layout->setSpacing(spacing);

	scroll = new QScrollArea(this);
	scroll->setObjectName("warmashBuildScroll");
	scroll->setFrameShape(QFrame::NoFrame);
	scroll->setWidgetResizable(true);
	scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	layout->addWidget(scroll, 1);

	content = new QWidget;
	auto* content_layout = new QVBoxLayout(content);
	content_layout->setContentsMargins(margin, margin, margin, 0);
	content_layout->setSpacing(spacing);

	// Summary
	auto* summary = new QHBoxLayout;
	summary->setSpacing(10);
	map_name = new QLabel(content);
	map_name->setTextFormat(Qt::PlainText);
	map_name->setProperty("strongLabel", true);
	map_path = hint({}, content);
	summary->addWidget(map_name, 0, Qt::AlignTop);
	summary->addWidget(map_path, 1);
	content_layout->addLayout(summary);
	content_layout->addWidget(hint(
		"Builds what is open now, including unsaved changes. Your map folder is not changed.\n"
		"Hidden items (names starting with a dot) and HiveWE temporary files are left out.",
		content
	));
	content_layout->addWidget(separator(content));

	form = new QWidget(content);
	auto* fields = new QVBoxLayout(form);
	fields->setContentsMargins(0, 0, 0, 0);
	fields->setSpacing(spacing);
	content_layout->addWidget(form);
	content_layout->addStretch(1);

	packer = line_edit("warmashBuildPacker", form);
	packer->setReadOnly(true);
	packer->setPlaceholderText("Path to wmprotect.exe");
	packer_browse = button("Browse...", "warmashBuildPackerBrowse", form);
	QHBoxLayout* row = field_row(fields, "wmprotect", form);
	row->addWidget(packer, 1);
	row->addWidget(packer_browse);
	packer_state = new FieldState(packer, true, form);
	add_indented(fields, packer_state);

	project = line_edit("warmashBuildProject", form);
	project->setReadOnly(true);
	create_project_id = button("Create Project Id", "warmashBuildCreateProjectId", form);
	create_project_id->hide();
	row = field_row(fields, "Project id", form);
	row->addWidget(project, 1);
	row->addWidget(create_project_id);
	project_state = new FieldState(project, true, form);
	add_indented(fields, project_state);

	key = line_edit("warmashBuildKey", form);
	key->setPlaceholderText("No developer key chosen");
	key_browse = button("Browse...", "warmashBuildKeyBrowse", form);
	new_key = button("New Key...", "warmashBuildNewKey", form);
	row = field_row(fields, "Developer key", form);
	row->addWidget(key, 1);
	row->addWidget(key_browse);
	row->addWidget(new_key);
	key_state = new FieldState(key, true, form);
	add_indented(fields, key_state);

	key_password = password_edit("warmashBuildKeyPassword", form);
	field_row(fields, "Key password", form)->addWidget(key_password, 1);
	key_password_state = new FieldState(key_password, false, form);
	add_indented(fields, key_password_state);

	release_key = new QRadioButton("Release (official WarMash builds)", form);
	release_key->setObjectName("warmashBuildReleaseKey");
	test_key = new QRadioButton("Test (WarMash development builds only)", form);
	test_key->setObjectName("warmashBuildTestKey");
	release_key->setMinimumHeight(24);
	row = field_row(fields, "Engine key", form);
	row->addWidget(release_key);
	row->addSpacing(14);
	row->addWidget(test_key);
	row->addStretch(1);
	engine_hint = hint({}, form);
	add_indented(fields, engine_hint);

	output = line_edit("warmashBuildOutput", form);
	output_browse = button("Browse...", "warmashBuildOutputBrowse", form);
	row = field_row(fields, "Output file", form);
	row->addWidget(output, 1);
	row->addWidget(output_browse);
	output_state = new FieldState(output, true, form);
	add_indented(fields, output_state);

	fields->addWidget(separator(form));

	backup = new QCheckBox("Also write a password-protected source backup", form);
	backup->setObjectName("warmashBuildBackup");
	backup->setChecked(true);
	fields->addWidget(backup);
	backup_file = line_edit("warmashBuildBackupFile", form);
	backup_browse = button("Browse...", "warmashBuildBackupBrowse", form);
	row = field_row(fields, "Backup file", form);
	row->addWidget(backup_file, 1);
	row->addWidget(backup_browse);
	backup_password = password_edit("warmashBuildBackupPassword", form);
	field_row(fields, "Backup password", form)->addWidget(backup_password, 1);
	backup_repeat = password_edit("warmashBuildBackupRepeat", form);
	field_row(fields, "Repeat password", form)->addWidget(backup_repeat, 1);
	backup_state = new FieldState(backup_repeat, false, form);
	add_indented(fields, backup_state);
	add_indented(fields, hint("Without the backup and its password, the protected file cannot be turned back into a map.", form));

	scroll->setWidget(content);

	// Status area and buttons, always visible
	bottom = new QWidget(this);
	auto* bottom_layout = new QVBoxLayout(bottom);
	bottom_layout->setContentsMargins(margin, 0, margin, margin);
	bottom_layout->setSpacing(spacing);
	bottom_layout->addWidget(separator(bottom));

	auto* status_area = new QWidget(bottom);
	status_area->setObjectName("warmashBuildStatus");
	status_area->setMinimumHeight(92);
	status = new QVBoxLayout(status_area);
	status->setContentsMargins(0, 0, 0, 0);
	status->setSpacing(4);
	status->setAlignment(Qt::AlignTop);
	bottom_layout->addWidget(status_area);

	build = button("Build", "warmashBuildStart", bottom);
	cancel = button("Cancel", "warmashBuildCancel", bottom);
	cancel->hide();
	show_in_explorer = button("Show in Explorer", "warmashBuildShowInExplorer", bottom);
	show_in_explorer->hide();
	close_button = button("Close", "warmashBuildClose", bottom);
	auto* buttons = new QHBoxLayout;
	buttons->setSpacing(spacing);
	buttons->addStretch(1);
	buttons->addWidget(build);
	buttons->addWidget(cancel);
	buttons->addWidget(show_in_explorer);
	buttons->addWidget(close_button);
	bottom_layout->addLayout(buttons);
	layout->addWidget(bottom);

	build->setDefault(true);
	connect(close_button, &QPushButton::clicked, this, &QDialog::reject);

	setMinimumSize(640, 320);
	fit_height();
}

void WarMashBuildDialog::fit_height(int max_height) {
	if (max_height <= 0) {
		// Room for the title bar and the frame.
		max_height = screen()->availableGeometry().height() - 48;
	}
	content->layout()->activate();
	bottom->layout()->activate();
	// Height for the window width where a layout has it: sizeHint() takes word-wrapped lines as narrower, and so higher, than they are.
	// A layout without it (the status area can lack a wrapped line, depending on state and theme) returns -1 there.
	const auto height_of = [](QLayout* part) {
		return part->hasHeightForWidth() ? part->totalHeightForWidth(window_width) : part->totalSizeHint().height();
	};
	const int wanted = height_of(content->layout()) + layout()->spacing() + height_of(bottom->layout());
	const int current = testAttribute(Qt::WA_Resized) ? height() : 0;
	resize(testAttribute(Qt::WA_Resized) ? width() : window_width, std::min(std::max(current, wanted), max_height));
}

void WarMashBuildDialog::clear_status() {
	progress = nullptr;
	clear_layout(status);
}

QLabel* WarMashBuildDialog::add_status_line(const QString& text, const Icon icon, const bool muted) {
	QWidget* parent = status->parentWidget();
	auto* line = new QWidget(parent);
	auto* row = new QHBoxLayout(line);
	row->setContentsMargins(0, 0, 0, 0);
	row->setSpacing(spacing);
	if (icon != Icon::none) {
		const char* name = icon == Icon::ok ? "state-ok" : icon == Icon::warning ? "state-warning" : "state-error";
		auto* picture = new QLabel(line);
		picture->setFixedSize(14, 14);
		picture->setPixmap(theme::icon(name).pixmap(QSize(14, 14), devicePixelRatioF()));
		row->addWidget(picture, 0, Qt::AlignTop);
	}
	auto* label = muted ? hint(text, line) : new QLabel(text, line);
	label->setTextFormat(Qt::PlainText);
	label->setWordWrap(true);
	row->addWidget(label, 1, Qt::AlignTop);
	status->addWidget(line);
	return label;
}

void WarMashBuildDialog::qa_show_state(const QString& state) {
	const QString map_folder = "D:\\Maps\\NCOW-Arena\\NCOW_Spell_Dev.w3x";
	const QString output_path = "D:\\Maps\\NCOW-Arena\\NCOW_Spell_Dev.wmmap";
	const QString backup_path = "D:\\Maps\\NCOW-Arena\\NCOW_Spell_Dev.wmbak";
	const QString fingerprint = "ABCD-EFGH-IJKL-MNOP-QRST-UVWX-YZ23-4567";
	const bool no_project = state == "b4";
	const bool packing = state == "b8";
	const bool done = state == "b10";

	map_name->setText("NCOW_Spell_Dev.w3x");
	map_path->setText(map_folder);
	set_path(packer, "D:\\Games\\WarMash\\wmprotect\\build\\jpackage\\wmprotect\\wmprotect.exe");
	packer_state->set(FieldState::Kind::ok, "wmprotect 0.0.0, interface 1");
	set_path(project, map_folder + ".wmproject.json");
	set_path(key, "C:\\Users\\Lufion\\Documents\\WarMash Keys\\Lufion.wmdevkey");
	key_state->set(FieldState::Kind::ok, "Fingerprint " + fingerprint);
	test_key->setChecked(true);
	engine_hint->setText("A file built with the test key opens only in WarMash development builds.");
	set_path(output, output_path);
	set_path(backup_file, backup_path);
	// Every run empties the password fields.
	for (QLineEdit* password : { key_password, backup_password, backup_repeat }) {
		password->setText(done ? QString() : QString(12, 'x'));
	}

	create_project_id->setVisible(no_project);
	if (no_project) {
		project_state->set(FieldState::Kind::warning, "No project id yet. One is created once and kept next to your map folder.");
		// A missing project id is not an error of the path: the field keeps its normal border.
		project->setProperty("fieldState", "");
		project->style()->unpolish(project);
		project->style()->polish(project);
	} else {
		project_state->set(FieldState::Kind::ok, "Project id 3f2a9c1e5b7d4a0f8e6c2b1a9d7f5e3c");
	}

	form->setEnabled(!packing);
	build->setVisible(!packing && !done);
	build->setEnabled(!no_project);
	cancel->setVisible(packing);
	show_in_explorer->setVisible(done);
	close_button->setEnabled(!packing);
	(packing ? cancel : done ? show_in_explorer : build)->setDefault(true);

	clear_status();
	if (no_project) {
		add_status_line("Create the project id to build.", Icon::none, true);
	} else if (packing) {
		add_status_line("Building the protected map...");
		progress = new QProgressBar(status->parentWidget());
		progress->setObjectName("warmashBuildProgress");
		progress->setRange(0, 100);
		progress->setValue(42);
		progress->setFormat("%p%");
		progress->setAlignment(Qt::AlignCenter);
		status->addWidget(progress);
		add_status_line("Test key: only WarMash development builds will open this file.", Icon::warning);
	} else if (done) {
		add_status_line("Protected map built.", Icon::ok)->setProperty("strongLabel", true);
		add_status_line(test_launch::shown_path(output_path) + " (412.6 MB)");
		add_status_line("Backup: " + test_launch::shown_path(backup_path));
		add_status_line("Signed by Lufion (fingerprint " + fingerprint + ")");
		add_status_line("Test key: only WarMash development builds open this file.", Icon::warning);
	} else {
		add_status_line("Ready to build.", Icon::none, true);
	}
}
