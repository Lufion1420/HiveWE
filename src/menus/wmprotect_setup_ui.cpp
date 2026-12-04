#include "wmprotect_setup_ui.h"

#include <QDir>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPointer>
#include <QPushButton>
#include <QStandardPaths>
#include <QVBoxLayout>

#include "test_launch_dialogs.h"
#include "warmash_build_dialog.h"

import std;
import TestLaunch;
import WmProtectSetup;

namespace fs = std::filesystem;

namespace {
constexpr int spacing = 6;
constexpr int label_width = 110;

fs::path to_path(const QString& text) {
	return test_launch::path_from_text(text.toStdWString());
}

/// The characters of `text` without another copy of them (passwords).
std::wstring_view view_of(const QString& text) {
	return { reinterpret_cast<const wchar_t*>(text.utf16()), static_cast<std::size_t>(text.size()) };
}

QLabel* label(const QString& text, const bool muted, QWidget* parent) {
	auto* result = new QLabel(text, parent);
	result->setTextFormat(Qt::PlainText);
	result->setWordWrap(true);
	if (muted) {
		result->setProperty("hintLabel", true);
	}
	return result;
}

QPushButton* button(const QString& text, const QString& name, QWidget* parent) {
	auto* result = new QPushButton(text, parent);
	result->setObjectName(name);
	result->setAutoDefault(false);
	result->setMinimumWidth(88);
	result->setProperty("testButton", true);
	return result;
}

QHBoxLayout* row(QVBoxLayout* layout, const QString& name, QWidget* parent) {
	auto* result = new QHBoxLayout;
	result->setSpacing(spacing);
	auto* text = new QLabel(name, parent);
	text->setFixedWidth(label_width);
	result->addWidget(text);
	layout->addLayout(result);
	return result;
}

void add_indented(QVBoxLayout* layout, QWidget* widget) {
	auto* indented = new QHBoxLayout;
	indented->setContentsMargins(label_width + spacing, 0, 0, 0);
	indented->addWidget(widget);
	layout->addLayout(indented);
}

void show_problem(FieldState* state, const std::wstring& problem) {
	if (problem.empty()) {
		state->set(FieldState::Kind::none);
	} else {
		state->set(FieldState::Kind::error, QString::fromStdWString(problem));
	}
}
}

QString NewDevKeyDialog::suggested_key_file() {
	const QString documents = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
	return documents.isEmpty() ? QString() : QDir::toNativeSeparators(documents + "/WarMash Keys/developer.wmdevkey");
}

NewDevKeyDialog::NewDevKeyDialog(const QString& packer, const QString& map_folder, const QString& suggested, QWidget* parent)
	: QDialog(parent),
	  packer(packer),
	  map_folder(map_folder) {
	setWindowTitle("New Developer Key");
	setObjectName("warmashNewKey");
	setWindowModality(Qt::WindowModal);
	setAttribute(Qt::WA_DeleteOnClose);
	gate->target = this;

	auto* layout = new QVBoxLayout(this);
	layout->setContentsMargins(11, 11, 11, 11);
	layout->setSpacing(spacing);

	form = new QWidget(this);
	auto* fields = new QVBoxLayout(form);
	fields->setContentsMargins(0, 0, 0, 0);
	fields->setSpacing(spacing);
	layout->addWidget(form);

	fields->addWidget(label("The developer key marks your maps as yours. You need the file and its password for every build.", true, form));
	key_file = new QLineEdit(suggested, form);
	key_file->setObjectName("warmashNewKeyFile");
	key_file->setCursorPosition(0);
	browse = button("Browse...", "warmashNewKeyBrowse", form);
	QHBoxLayout* line = row(fields, "Key file", form);
	line->addWidget(key_file, 1);
	line->addWidget(browse);
	add_indented(fields, label("Keep it outside your map and project folders.", true, form));
	key_file_state = new FieldState(key_file, false, form);
	key_file_state->setObjectName("warmashNewKeyFileState");
	add_indented(fields, key_file_state);

	name = new QLineEdit(form);
	name->setObjectName("warmashNewKeyName");
	name->setPlaceholderText("Optional, for example your author name");
	row(fields, "Name shown", form)->addWidget(name, 1);
	name_state = new FieldState(name, false, form);
	name_state->setObjectName("warmashNewKeyNameState");
	add_indented(fields, name_state);

	password = new QLineEdit(form);
	password->setObjectName("warmashNewKeyPassword");
	password->setEchoMode(QLineEdit::Password);
	row(fields, "Password", form)->addWidget(password, 1);
	repeat = new QLineEdit(form);
	repeat->setObjectName("warmashNewKeyRepeat");
	repeat->setEchoMode(QLineEdit::Password);
	row(fields, "Repeat password", form)->addWidget(repeat, 1);
	password_state = new FieldState(repeat, false, form);
	password_state->setObjectName("warmashNewKeyPasswordState");
	add_indented(fields, password_state);
	fields->addWidget(label("HiveWE cannot recover a lost key or password. Keep two copies of the key file offline.", true, form));

	done = new QWidget(this);
	auto* result = new QVBoxLayout(done);
	result->setContentsMargins(0, 0, 0, 0);
	result->setSpacing(spacing);
	layout->addWidget(done);
	done->hide();
	auto* heading = new QHBoxLayout;
	auto* heading_state = new FieldState(done, true, done);
	heading_state->set(FieldState::Kind::ok, "Developer key created.");
	heading->addWidget(heading_state);
	result->addLayout(heading);
	done_path = new ElidedLabel(done);
	done_path->setObjectName("warmashNewKeyDonePath");
	done_path->setProperty("hintLabel", true);
	result->addWidget(done_path);
	auto* separator = new QFrame(done);
	separator->setObjectName("testSeparator");
	separator->setFrameShape(QFrame::HLine);
	result->addWidget(separator);
	result->addWidget(label("Fingerprint", false, done));
	fingerprint = label({}, false, done);
	fingerprint->setObjectName("warmashNewKeyFingerprint");
	fingerprint->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
	result->addWidget(fingerprint);
	result->addWidget(label("Write this down, keep two offline copies of the key file, and remember the password.", false, done));
	result->addWidget(label("The fingerprint lets you check later that a file was built with your key.", true, done));

	layout->addStretch(1);
	status = label({}, false, this);
	status->setObjectName("warmashNewKeyStatus");
	status->hide();
	layout->addWidget(status);

	create = button("Create Key", "warmashNewKeyCreate", this);
	cancel = button("Cancel", "warmashNewKeyCancel", this);
	close_button = button("Close", "warmashNewKeyClose", this);
	close_button->hide();
	create->setDefault(true);
	auto* buttons = new QHBoxLayout;
	buttons->setSpacing(spacing);
	buttons->addStretch(1);
	buttons->addWidget(create);
	buttons->addWidget(cancel);
	buttons->addWidget(close_button);
	layout->addLayout(buttons);

	for (QLineEdit* edit : { key_file, name, password, repeat }) {
		connect(edit, &QLineEdit::textChanged, this, [this](const QString& text) {
			// Emptying the password fields after a run must not take its message away.
			if (!text.isEmpty()) {
				status->hide();
			}
			update_states();
		});
	}
	connect(browse, &QPushButton::clicked, this, [this]() {
		const QPointer<NewDevKeyDialog> alive(this);
		const QString title = "New Developer Key";
		const QString picked = test_launch::qa_picker
			? test_launch::qa_picker(title, key_file->text())
			: QFileDialog::getSaveFileName(this, title, key_file->text(), "Developer key (*.wmdevkey)");
		if (alive && !picked.isEmpty()) {
			key_file->setText(QDir::toNativeSeparators(picked));
			key_file->setCursorPosition(0);
		}
	});
	connect(create, &QPushButton::clicked, this, [this]() { create_key(); });
	connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
	connect(close_button, &QPushButton::clicked, this, &QDialog::accept);

	setMinimumWidth(560);
	update_states();
	password->setFocus();
}

NewDevKeyDialog::~NewDevKeyDialog() {
	*prepare_cancel = true;
	gate->close();
}

void NewDevKeyDialog::reject() {
	if (running) {
		return;
	}
	clear_passwords();
	QDialog::reject();
}

void NewDevKeyDialog::update_states() {
	const fs::path path = to_path(key_file->text());
	show_problem(key_file_state, path.empty() ? std::wstring() : wmprotect::key_file_problem(path));
	const QString shown_name = name->text();
	show_problem(name_state, wmprotect::display_name_problem(view_of(shown_name)));

	const QString first = password->text();
	const QString second = repeat->text();
	QString problem;
	if (!first.isEmpty()) {
		if (const auto bad = wmprotect::check_password(view_of(first))) {
			problem = *bad == wmprotect::PasswordProblem::too_long ? "The password is longer than 1024 bytes."
																   : "The password holds a character that cannot be sent.";
		} else if (!second.isEmpty() && first != second) {
			problem = "The passwords are not the same.";
		}
	}
	if (problem.isEmpty()) {
		password_state->set(FieldState::Kind::none);
	} else {
		password_state->set(FieldState::Kind::error, problem);
	}

	create->setEnabled(
		!preparing && !running && !path.empty() && !first.isEmpty() && !second.isEmpty() && problem.isEmpty()
		&& key_file_state->kind() != FieldState::Kind::error && name_state->kind() != FieldState::Kind::error
	);
}

void NewDevKeyDialog::set_busy(const bool busy) {
	form->setEnabled(!busy);
	cancel->setEnabled(!running);
	if (busy) {
		status->setText("Creating the key...");
		status->show();
	}
	update_states();
}

void NewDevKeyDialog::create_key() {
	if (preparing || running || !create->isEnabled()) {
		return;
	}
	preparing = true;
	creating_path = QString::fromStdWString(to_path(key_file->text()).wstring());
	set_busy(true);
	// The disk checks can block on a network path.
	std::thread([this, to = gate, stop = prepare_cancel, program = to_path(packer), path = to_path(creating_path),
				 folder = to_path(map_folder)]() {
		std::wstring problem;
		try {
			problem = wmprotect::prepare_keygen(program, path, folder, *stop);
		} catch (const std::exception& e) {
			std::println("New developer key: the checks failed: {}", e.what());
			problem = L"HiveWE could not check the key file.";
		}
		// `this` is used only by the posted task, which the gate drops once the window is going away.
		to->post([this, problem]() {
			preparing = false;
			if (!problem.empty()) {
				failed(QString::fromStdWString(problem));
			} else {
				start_keygen();
			}
		});
	}).detach();
}

void NewDevKeyDialog::start_keygen() {
	const QString shown_name = name->text();
	const QString first = password->text();
	const QString second = repeat->text();
	const auto started = wmprotect::start_keygen(
		to_path(packer), to_path(creating_path), view_of(shown_name), view_of(first), view_of(second),
		[this, to = gate](const wmprotect::KeygenResult& result) {
			to->post([this, made = result.created, print = QString::fromStdWString(result.fingerprint),
					  text = QString::fromStdWString(result.text)]() {
				running = false;
				if (made) {
					succeeded(print);
				} else {
					failed(text);
				}
			});
		}
	);
	if (!started) {
		return failed(QString::fromStdWString(started.error()));
	}
	running = true;
	set_busy(true);
}

void NewDevKeyDialog::failed(const QString& text) {
	clear_passwords();
	set_busy(false);
	status->setText(test_launch::shown_message(text));
	status->show();
	password->setFocus();
}

void NewDevKeyDialog::succeeded(const QString& print) {
	clear_passwords();
	form->hide();
	status->hide();
	create->hide();
	cancel->hide();
	done_path->set_full_text(creating_path);
	fingerprint->setText(print.isEmpty() ? "wmprotect did not tell it." : print);
	done->show();
	close_button->show();
	close_button->setDefault(true);
	if (created) {
		created(creating_path);
	}
}

void NewDevKeyDialog::clear_passwords() {
	for (QLineEdit* edit : { password, repeat }) {
		if (!edit->text().isEmpty()) {
			// setText also drops the field's undo history, unlike clear().
			edit->setText(QString());
		}
	}
}
