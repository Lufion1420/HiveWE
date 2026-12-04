#include "warmash_restore_dialog.h"

#include <QDir>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QSettings>
#include <QTimer>
#include <QVBoxLayout>

#include "test_launch_dialogs.h"
#include "wmprotect_setup_ui.h"
#include "main_window/theme.h"

import std;
import TestLaunch;
import WmProtectClient;
import WmProtectProcess;
import WmProtectSetup;

namespace fs = std::filesystem;

namespace {
constexpr int window_width = 620;
constexpr int margin = 11;
constexpr int spacing = 6;
constexpr int label_width = 110;

QPushButton* button(const QString& text, const QString& name, QWidget* parent) {
	auto* result = new QPushButton(text, parent);
	result->setObjectName(name);
	result->setAutoDefault(false);
	result->setMinimumWidth(88);
	result->setProperty("testButton", true);
	return result;
}

QLineEdit* field_row(QVBoxLayout* layout, const QString& label, const QString& object_name, QPushButton* browse, QWidget* parent) {
	auto* row = new QHBoxLayout;
	row->setSpacing(spacing);
	auto* name = new QLabel(label, parent);
	name->setFixedWidth(label_width);
	row->addWidget(name);
	auto* edit = new QLineEdit(parent);
	edit->setObjectName(object_name);
	row->addWidget(edit, 1);
	if (browse) {
		row->addWidget(browse);
	}
	layout->addLayout(row);
	return edit;
}

/// The line below a field, in the column of the fields. It keeps its height while empty.
FieldState* state_line(QVBoxLayout* layout, QLineEdit* field, QWidget* parent) {
	auto* state = new FieldState(field, true, parent);
	auto* indented = new QHBoxLayout;
	indented->setContentsMargins(label_width + spacing, 0, 0, 0);
	indented->addWidget(state);
	layout->addLayout(indented);
	return state;
}

void set_path(QLineEdit* edit, const QString& path) {
	edit->setText(path);
	// A long path shows its start.
	edit->setCursorPosition(0);
	edit->setToolTip(path);
}

fs::path to_path(const QString& text) {
	return fs::path(text.toStdWString());
}

/// The characters of `text` without another copy of them (passwords).
std::wstring_view view_of(const QString& text) {
	return { reinterpret_cast<const wchar_t*>(text.utf16()), static_cast<std::size_t>(text.size()) };
}
}

struct WarMashRestoreDialog::Flow {
	WarMashRestoreDialog& d;
	Context context;
	std::shared_ptr<PostGate> gate = std::make_shared<PostGate>();
	test_launch::Program warmash;

	/// One check of a field: only the answer to the newest question counts.
	struct Check {
		QTimer* debounce = nullptr;
		std::shared_ptr<std::atomic<bool>> cancel;
		std::uint64_t number = 0;
		bool pending = false;

		/// Stops the running question and returns the cancel flag of a new one.
		std::shared_ptr<std::atomic<bool>> next() {
			debounce->stop();
			if (cancel) {
				*cancel = true;
			}
			cancel = std::make_shared<std::atomic<bool>>(false);
			pending = true;
			++number;
			return cancel;
		}
	};
	Check backup_check;
	Check folder_check;
	std::optional<wmprotect::BackupCheck> backup_answer;
	/// The program the backup was asked about with: the one that restores it.
	fs::path packer;
	std::optional<std::wstring> folder_problem;

	std::unique_ptr<wmprotect::Run> run;
	bool cancelling = false;
	bool done = false;
	bool has_map = false;
	bool wrong_password = false;
	QString restored_folder;
	/// What the last run left to say, until something is changed.
	QString note;
	const char* note_icon = nullptr;

	Flow(WarMashRestoreDialog& dialog, Context given)
		: d(dialog),
		  context(std::move(given)) {
		gate->target = &dialog;
		const QSettings settings;
		warmash = {
			.program = test_launch::path_from_text(settings.value(test_launch::setting::program).toString().toStdWString()),
			.arguments = settings.value(test_launch::setting::arguments).toString().toStdWString(),
			.folder = {},
		};
		for (Check* check : { &backup_check, &folder_check }) {
			check->debounce = new QTimer(&dialog);
			check->debounce->setSingleShot(true);
			check->debounce->setInterval(300);
		}
		QObject::connect(backup_check.debounce, &QTimer::timeout, &d, [this]() { check_backup(); });
		QObject::connect(folder_check.debounce, &QTimer::timeout, &d, [this]() { check_folder(); });
	}

	/// Before the widgets go. The run first: destroying it ends the packer and removes its temporary files.
	void close() {
		for (const Check* check : { &backup_check, &folder_check }) {
			if (check->cancel) {
				*check->cancel = true;
			}
		}
		run.reset();
		gate->close();
	}

	void forget_result() {
		note.clear();
		note_icon = nullptr;
		wrong_password = false;
	}

	void field_changed(Check& check, const QLineEdit* field) {
		if (run || done) {
			return;
		}
		forget_result();
		if (check.cancel) {
			*check.cancel = true;
		}
		++check.number;
		check.pending = !field->text().isEmpty();
		if (&check == &backup_check) {
			backup_answer.reset();
		} else {
			folder_problem.reset();
		}
		if (check.pending) {
			check.debounce->start();
		} else {
			check.debounce->stop();
		}
		present();
	}

	void check_backup() {
		const auto cancel = backup_check.next();
		// Detached: a network path can block for long, and closing the window must not wait for it. `this` is used only by the posted task,
		// which the gate drops once the window is going away.
		std::thread([this, number = backup_check.number, cancel, to = gate, saved = to_path(context.packer), program = warmash,
					 file = to_path(d.backup_file->text())]() {
			fs::path used = saved;
			std::optional<wmprotect::BackupCheck> answer;
			try {
				if (used.empty()) {
					used = wmprotect::find_warmash_packer(program).value_or(fs::path());
				}
				answer = wmprotect::check_restore_backup(used, file, *cancel);
			} catch (const std::exception& e) {
				std::println("Restore: checking the backup failed: {}", e.what());
				answer = wmprotect::BackupCheck { .text = L"HiveWE could not check the backup file." };
			}
			to->post([this, number, used, answer]() {
				if (number != backup_check.number || run || !answer) {
					return;
				}
				backup_check.pending = false;
				packer = used;
				backup_answer = answer;
				present();
			});
		}).detach();
	}

	void check_folder() {
		folder_check.next();
		std::thread([this, number = folder_check.number, to = gate, folder = to_path(d.folder->text()),
					 open_map = to_path(context.open_map_folder)]() {
			std::wstring problem;
			try {
				problem = wmprotect::restore_folder_problem(folder, open_map);
			} catch (const std::exception& e) {
				std::println("Restore: checking the folder failed: {}", e.what());
				problem = L"HiveWE cannot read this folder.";
			}
			to->post([this, number, problem]() {
				if (number != folder_check.number || run) {
					return;
				}
				folder_check.pending = false;
				folder_problem = problem;
				present();
			});
		}).detach();
	}

	bool source() const {
		return backup_answer && backup_answer->source;
	}

	void present() {
		const bool running = run != nullptr;

		if (done || running) {
			// The checks stand as they were when the run started.
		} else if (d.backup_file->text().isEmpty()) {
			d.backup_state->set(FieldState::Kind::none);
		} else if (!backup_answer) {
			d.backup_state->set(FieldState::Kind::none, "Checking...");
		} else {
			d.backup_state->set(
				backup_answer->source ? FieldState::Kind::ok : FieldState::Kind::error,
				test_launch::shown_message(QString::fromStdWString(backup_answer->text))
			);
		}
		if (folder_problem && !folder_problem->empty()) {
			d.folder_state->set(FieldState::Kind::error, QString::fromStdWString(*folder_problem));
		} else {
			d.folder_state->set(FieldState::Kind::none, "A new or empty folder.");
		}

		// No password is taken before the file is known to be a source backup.
		d.password->setEnabled(source());
		if (!source() && !d.password->text().isEmpty()) {
			clear_password();
		}
		const QString typed = d.password->text();
		const auto password_problem = wmprotect::check_password(view_of(typed));
		if (!typed.isEmpty() && password_problem) {
			d.password_state->set(
				FieldState::Kind::error,
				*password_problem == wmprotect::PasswordProblem::too_long ? "The password is longer than 1024 bytes."
																		  : "The password holds a character that cannot be sent."
			);
		} else if (wrong_password && typed.isEmpty()) {
			d.password_state->set(FieldState::Kind::error, "The backup password is wrong.");
		} else {
			d.password_state->set(FieldState::Kind::none);
		}

		d.form->setEnabled(!running && !done);
		d.restore->setVisible(!running && !done);
		d.restore->setEnabled(source() && folder_problem && folder_problem->empty() && !password_problem);
		d.cancel->setVisible(running);
		d.cancel->setEnabled(!cancelling);
		d.open_map->setVisible(done && has_map);
		d.close_button->setEnabled(!running);
		(running ? d.cancel : !done ? d.restore : has_map ? d.open_map : d.close_button)->setDefault(true);

		d.progress->setVisible(running);
		const char* icon = running ? nullptr : note_icon;
		d.status_icon->setVisible(icon);
		if (icon) {
			d.status_icon->setPixmap(theme::icon(icon).pixmap(QSize(14, 14), d.devicePixelRatioF()));
		}
		d.status_text->setText(running ? (cancelling ? "Stopping wmprotect..." : "Restoring...") : note);
		d.fit_height();
	}

	void clear_password() {
		const QSignalBlocker blocker(d.password);
		// setText also drops the field's undo history, unlike clear().
		d.password->setText(QString());
	}

	void start() {
		if (run || done || !d.restore->isEnabled()) {
			return;
		}
		const fs::path backup = to_path(d.backup_file->text());
		const fs::path folder = to_path(d.folder->text());
		forget_result();
		cancelling = false;
		restored_folder = d.folder->text();

		wmprotect::RunEvents events;
		// On the run's thread: the restored files are counted there, and the result goes to the window.
		events.ended = [this, to = gate, folder](const wmprotect::RunResult& end) {
			to->post([this, result = wmprotect::restore_result(end, folder)]() { finished(result); });
		};
		const QString typed = d.password->text();
		const std::array<std::wstring_view, 1> passwords { view_of(typed) };
		auto started = wmprotect::start(wmprotect::restore_request(packer, backup, folder), passwords, std::move(events));
		// Every run empties the password field.
		clear_password();
		if (!started) {
			note = "Not restored. " + QString::fromStdWString(wmprotect::refusal_text(started.error()));
			note_icon = "state-error";
		} else {
			run = std::move(*started);
		}
		present();
	}

	void cancel() {
		if (!run || cancelling) {
			return;
		}
		cancelling = true;
		run->cancel();
		present();
	}

	void finished(const wmprotect::RestoreResult& result) {
		using wmprotect::RestoreStatus;
		run.reset();
		cancelling = false;
		forget_result();

		const QString said = test_launch::shown_message(QString::fromStdWString(result.text));
		switch (result.status) {
			case RestoreStatus::success:
				done = true;
				has_map = result.has_map_info;
				note = result.files == 1 ? QString("Restored 1 file.") : QString("Restored %1 files.").arg(result.files);
				note_icon = "state-ok";
				break;
			case RestoreStatus::wrong_password:
				wrong_password = true;
				note = "Not restored. Nothing was written.";
				note_icon = "state-error";
				break;
			case RestoreStatus::cancelled:
				note = said + " Files already restored stay in the folder.";
				break;
			case RestoreStatus::failed:
				note = "Not restored. " + said;
				note_icon = "state-error";
				break;
		}
		for (const std::wstring& left : result.left_behind) {
			note += "\nA temporary file or folder was left behind:\n" + test_launch::shown_path(QString::fromStdWString(left));
		}
		if (!done) {
			// The run may have left files behind, or someone else wrote into the folder: asked again.
			folder_problem.reset();
		}
		present();
		if (!done) {
			check_folder();
		}
		if (wrong_password) {
			d.password->setFocus();
		}
	}
};

WarMashRestoreDialog::WarMashRestoreDialog(QWidget* parent)
	: QDialog(parent) {
	setWindowTitle("Restore Source Backup");
	setObjectName("warmashRestore");
	setWindowModality(Qt::WindowModal);
	setAttribute(Qt::WA_DeleteOnClose);

	auto* layout = new QVBoxLayout(this);
	layout->setContentsMargins(margin, margin, margin, margin);
	layout->setSpacing(spacing);

	form = new QWidget(this);
	auto* fields = new QVBoxLayout(form);
	fields->setContentsMargins(0, 0, 0, 0);
	fields->setSpacing(spacing);
	layout->addWidget(form);

	backup_browse = button("Browse...", "warmashRestoreBackupBrowse", form);
	backup_file = field_row(fields, "Backup file", "warmashRestoreBackup", backup_browse, form);
	backup_state = state_line(fields, backup_file, form);

	folder_browse = button("Browse...", "warmashRestoreFolderBrowse", form);
	folder = field_row(fields, "Restore into", "warmashRestoreFolder", folder_browse, form);
	folder_state = state_line(fields, folder, form);
	folder_state->set(FieldState::Kind::none, "A new or empty folder.");

	password = field_row(fields, "Backup password", "warmashRestorePassword", nullptr, form);
	password->setEchoMode(QLineEdit::Password);
	password_state = state_line(fields, password, form);

	auto* confirmation = new QLabel("This writes the map's source files into the folder. Only your own backups can be restored.", this);
	confirmation->setProperty("hintLabel", true);
	confirmation->setWordWrap(true);
	layout->addWidget(confirmation);

	auto* separator = new QFrame(this);
	separator->setObjectName("testSeparator");
	separator->setFrameShape(QFrame::HLine);
	layout->addWidget(separator);

	// A fixed minimum height, so the window does not jump between states.
	auto* status_area = new QWidget(this);
	status_area->setObjectName("warmashRestoreStatus");
	status_area->setMinimumHeight(44);
	auto* status = new QVBoxLayout(status_area);
	status->setContentsMargins(0, 0, 0, 0);
	status->setSpacing(4);
	status->setAlignment(Qt::AlignTop);
	auto* line = new QHBoxLayout;
	line->setSpacing(spacing);
	status_icon = new QLabel(status_area);
	status_icon->setFixedSize(14, 14);
	status_icon->hide();
	line->addWidget(status_icon, 0, Qt::AlignTop);
	status_text = new QLabel(status_area);
	status_text->setObjectName("warmashRestoreStatusText");
	status_text->setTextFormat(Qt::PlainText);
	status_text->setWordWrap(true);
	line->addWidget(status_text, 1, Qt::AlignTop);
	status->addLayout(line);
	progress = new QProgressBar(status_area);
	progress->setObjectName("warmashRestoreProgress");
	// Busy: wmprotect reports no progress while restoring.
	progress->setRange(0, 0);
	progress->setTextVisible(false);
	progress->hide();
	status->addWidget(progress);
	layout->addWidget(status_area);
	layout->addStretch(1);

	restore = button("Restore", "warmashRestoreStart", this);
	restore->setEnabled(false);
	cancel = button("Cancel", "warmashRestoreCancel", this);
	cancel->hide();
	open_map = button("Open Restored Map", "warmashRestoreOpenMap", this);
	open_map->hide();
	close_button = button("Close", "warmashRestoreClose", this);
	auto* buttons = new QHBoxLayout;
	buttons->setSpacing(spacing);
	buttons->addStretch(1);
	buttons->addWidget(restore);
	buttons->addWidget(cancel);
	buttons->addWidget(open_map);
	buttons->addWidget(close_button);
	layout->addLayout(buttons);

	restore->setDefault(true);
	connect(close_button, &QPushButton::clicked, this, &QDialog::reject);
	connect(restore, &QPushButton::clicked, this, [this]() {
		if (flow) {
			flow->start();
		}
	});
	connect(cancel, &QPushButton::clicked, this, [this]() {
		if (flow) {
			flow->cancel();
		}
	});

	setMinimumWidth(window_width);
	// Height for the window width: sizeHint() takes the word-wrapped lines as narrower, and so higher, than they are.
	layout->activate();
	resize(window_width, layout->hasHeightForWidth() ? layout->totalHeightForWidth(window_width) : sizeHint().height());
}

WarMashRestoreDialog::~WarMashRestoreDialog() {
	if (flow) {
		flow->close();
	}
}

void WarMashRestoreDialog::start_with(Context context) {
	flow = std::make_unique<Flow>(*this, std::move(context));
	connect(backup_file, &QLineEdit::textChanged, this, [this](const QString& text) {
		backup_file->setToolTip(text);
		flow->field_changed(flow->backup_check, backup_file);
	});
	connect(folder, &QLineEdit::textChanged, this, [this](const QString& text) {
		folder->setToolTip(text);
		flow->field_changed(flow->folder_check, folder);
	});
	connect(password, &QLineEdit::textChanged, this, [this](const QString& text) {
		if (!text.isEmpty()) {
			flow->forget_result();
		}
		flow->present();
	});
	connect(backup_browse, &QPushButton::clicked, this, [this]() {
		const QPointer<WarMashRestoreDialog> alive(this);
		const QString picked = test_launch::pick_file(this, "Source Backup", backup_file->text(), "WarMash source backup (*.wmbak)");
		if (alive && !picked.isEmpty()) {
			set_backup(picked);
		}
	});
	connect(folder_browse, &QPushButton::clicked, this, [this]() {
		const QPointer<WarMashRestoreDialog> alive(this);
		const QString picked = test_launch::pick_folder(this, "Restore Into", folder->text());
		if (alive && !picked.isEmpty()) {
			set_path(folder, picked);
		}
	});
	connect(open_map, &QPushButton::clicked, this, [this]() {
		// Copies: opening the map closes this window.
		const auto open = flow->context.open_map;
		const QString restored = flow->restored_folder;
		if (open) {
			open(restored);
		}
	});
	flow->present();
}

void WarMashRestoreDialog::set_backup(const QString& path) {
	if (!flow || flow->run || flow->done) {
		return;
	}
	set_path(backup_file, QDir::toNativeSeparators(path));
}

void WarMashRestoreDialog::reject() {
	if (flow && flow->run) {
		flow->cancel();
		return;
	}
	if (flow) {
		flow->clear_password();
	}
	QDialog::reject();
}

void WarMashRestoreDialog::fit_height() {
	layout()->activate();
	const int wanted = layout()->hasHeightForWidth() ? layout()->totalHeightForWidth(width()) : sizeHint().height();
	if (wanted > height()) {
		resize(width(), wanted);
	}
}

void WarMashRestoreDialog::qa_show_state(const QString& state) {
	const bool running = state == "r2";
	const bool done = state == "r3";
	const bool wrong_password = state == "r4a";
	const bool not_empty = state == "r4b";

	set_path(backup_file, "D:\\Maps\\NCOW-Arena\\NCOW_Spell_Dev.wmbak");
	backup_state->set(FieldState::Kind::ok, "Source backup");
	set_path(folder, "D:\\Maps\\Restored\\NCOW_Spell_Dev.w3x");
	if (not_empty) {
		folder_state->set(FieldState::Kind::error, "This folder is not empty. Choose a new or empty folder.");
	}
	// Every run empties the password field.
	password->setText(running || done || wrong_password ? QString() : QString(12, 'x'));
	if (wrong_password) {
		password_state->set(FieldState::Kind::error, "The backup password is wrong.");
		password->setFocus();
	}

	form->setEnabled(!running && !done);
	restore->setVisible(!running && !done);
	restore->setEnabled(!wrong_password && !not_empty);
	cancel->setVisible(running);
	open_map->setVisible(done);
	close_button->setEnabled(!running);
	(running ? cancel : done ? open_map : restore)->setDefault(true);

	progress->setVisible(running);
	const char* icon = done ? "state-ok" : wrong_password ? "state-error" : nullptr;
	status_icon->setVisible(icon);
	if (icon) {
		status_icon->setPixmap(theme::icon(icon).pixmap(QSize(14, 14), devicePixelRatioF()));
	}
	status_text->setText(
		running ? "Restoring..." : done ? "Restored 4080 files." : wrong_password ? "Not restored. Nothing was written." : ""
	);
}
