#include "warmash_build_dialog.h"

#include <QCheckBox>
#include <QDir>
#include <QEvent>
#include <QFileDialog>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QMetaObject>
#include <QPointer>
#include <QProcess>
#include <QProgressBar>
#include <QPushButton>
#include <QRadioButton>
#include <QScreen>
#include <QScrollArea>
#include <QSettings>
#include <QStyle>
#include <QTimer>
#include <QVBoxLayout>

#include "test_launch_dialogs.h"
#include "wmprotect_setup_ui.h"
#include "main_window/theme.h"

import std;
import TestLaunch;
import WmProtectBuild;
import WmProtectClient;
import WmProtectSetup;

namespace fs = std::filesystem;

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
	edit->setToolTip(path);
}

void clear_layout(QLayout* layout) {
	while (QLayoutItem* item = layout->takeAt(0)) {
		delete item->widget();
		delete item;
	}
}

QString to_text(const std::wstring& text) {
	return QString::fromStdWString(text);
}

QString to_text(const fs::path& path) {
	return QString::fromStdWString(path.wstring());
}

fs::path to_path(const QString& text) {
	return fs::path(text.toStdWString());
}

/// The characters of `text` without another copy of them (passwords).
std::wstring_view view_of(const QString& text) {
	return { reinterpret_cast<const wchar_t*>(text.utf16()), static_cast<std::size_t>(text.size()) };
}

QString size_text(const std::uint64_t bytes) {
	if (bytes < 1024) {
		return QString("%1 bytes").arg(bytes);
	}
	if (bytes < 1024 * 1024) {
		return QString("%1 KB").arg(static_cast<double>(bytes) / 1024.0, 0, 'f', 1);
	}
	return QString("%1 MB").arg(static_cast<double>(bytes) / (1024.0 * 1024.0), 0, 'f', 1);
}

/// A refusal about the map or its folder: shown above the form, and nothing in the form can help.
bool about_the_map(const wmprotect::RefusalReason reason) {
	using enum wmprotect::RefusalReason;
	return reason == map || reason == blocking_files || reason == map_unreadable || reason == temp_in_map_folder || reason == temp_unchecked;
}

void show_in_explorer_window(const QString& path) {
	QProcess explorer;
	explorer.setProgram(qEnvironmentVariable("SystemRoot", "C:\\Windows") + "\\explorer.exe");
	// Explorer reads "/select," itself. A Windows path cannot hold a quote.
	explorer.setNativeArguments("/select,\"" + QDir::toNativeSeparators(path) + "\"");
	const std::lock_guard lock(test_launch::process_start_mutex());
	explorer.startDetached();
}

/// What the disk and the packer say about the fields.
struct Checked {
	std::optional<wmprotect::PackerProblem> packer;
	/// Found in the WarMash folder, when no packer was given.
	std::optional<fs::path> detected_packer;
	/// The packer's version answer. Empty while the packer field has a newer value, or without a usable name.
	std::optional<wmprotect::PackerCheck> version;
	bool project_exists = false;
	std::optional<std::wstring> project_id;
	bool key_exists = false;
	/// The key field has another value than the one asked about.
	bool key_stale = false;
	std::optional<wmprotect::KeyFingerprint> key;
	std::optional<wmprotect::BuildRefusal> refusal;
};

/// Looks at the disk, so a network path can block, and waits for the packer: not for the GUI thread. `warmash` is "Test with: Another
/// program", where an empty packer is looked for.
Checked check_fields(wmprotect::BuildRequest request, const test_launch::Program& warmash, const std::atomic<bool>& cancel) {
	Checked checked;
	if (request.packer.empty()) {
		if (const auto found = wmprotect::find_warmash_packer(warmash)) {
			request.packer = *found;
			checked.detected_packer = *found;
		}
	}
	checked.packer = wmprotect::check_packer(request.packer);
	std::error_code ec;
	const auto project = wmprotect::project_file_path(request.map_folder);
	if (project) {
		checked.project_exists = fs::is_regular_file(*project, ec);
	}
	checked.key_exists = !request.key_file.empty() && fs::is_regular_file(request.key_file, ec);
	checked.refusal = wmprotect::check_build(request, cancel);
	if (!checked.packer) {
		checked.version = wmprotect::check_packer_version(request.packer, cancel);
	}
	if (checked.project_exists) {
		checked.project_id = wmprotect::read_project_id(*project);
	}
	if (checked.key_exists && checked.version && checked.version->usable) {
		checked.key = wmprotect::ask_fingerprint(request.packer, request.key_file, cancel);
	}
	return checked;
}
}

ElidedLabel::ElidedLabel(QWidget* parent)
	: QLabel(parent) {
	setTextFormat(Qt::PlainText);
}

void ElidedLabel::set_full_text(const QString& text) {
	full = text;
	updateGeometry();
	elide();
}

QSize ElidedLabel::sizeHint() const {
	int width = 0;
	const QStringList lines = full.split('\n');
	for (const QString& line : lines) {
		width = std::max(width, fontMetrics().horizontalAdvance(line));
	}
	return { width + 2, QLabel::sizeHint().height() };
}

QSize ElidedLabel::minimumSizeHint() const {
	return { 0, QLabel::minimumSizeHint().height() };
}

void ElidedLabel::resizeEvent(QResizeEvent* event) {
	QLabel::resizeEvent(event);
	elide();
}

void ElidedLabel::changeEvent(QEvent* event) {
	QLabel::changeEvent(event);
	if (event->type() == QEvent::FontChange || event->type() == QEvent::StyleChange) {
		elide();
	}
}

void ElidedLabel::elide() {
	QStringList lines = full.split('\n');
	for (QString& line : lines) {
		line = fontMetrics().elidedText(line, Qt::ElideMiddle, contentsRect().width());
	}
	const QString shown = lines.join('\n');
	if (shown != text()) {
		setText(shown);
	}
	setToolTip(shown == full ? QString() : full);
}

struct WarMashBuildDialog::Flow {
	/// A line of the status area.
	struct Note {
		QString text;
		Icon icon = Icon::none;
		bool muted = false;
		bool strong = false;
		bool path = false;
	};

	WarMashBuildDialog& d;
	Context context;
	std::shared_ptr<PostGate> gate = std::make_shared<PostGate>();
	QTimer* debounce;
	std::shared_ptr<std::atomic<bool>> check_cancel;
	std::uint64_t check_number = 0;
	bool check_pending = true;
	std::optional<Checked> checked;
	std::unique_ptr<wmprotect::Build> run;
	wmprotect::BuildStage stage = wmprotect::BuildStage::checking;
	bool cancelling = false;
	/// What the last build left to say, until something is changed.
	std::vector<Note> notes;
	/// The notes stand in place of the hint that says what is missing.
	bool notes_replace_hint = false;
	bool built = false;
	bool key_password_wrong = false;
	QString built_file;
	/// "Create Project Id" runs, and why it last failed.
	bool creating_project = false;
	QString project_error;
	test_launch::Program warmash;

	Flow(WarMashBuildDialog& dialog, Context given)
		: d(dialog),
		  context(std::move(given)),
		  debounce(new QTimer(&dialog)) {
		gate->target = &dialog;
		const QSettings settings;
		warmash = {
			.program = test_launch::path_from_text(settings.value(test_launch::setting::program).toString().toStdWString()),
			.arguments = settings.value(test_launch::setting::arguments).toString().toStdWString(),
			.folder = {},
		};
		debounce->setSingleShot(true);
		debounce->setInterval(300);
		QObject::connect(debounce, &QTimer::timeout, &d, [this]() { check_now(); });
	}

	/// Before the widgets go. The Build first: it waits for its background work, which posts through the gate.
	void close() {
		if (check_cancel) {
			*check_cancel = true;
		}
		run.reset();
		gate->close();
	}

	wmprotect::BuildRequest request() const {
		wmprotect::BuildRequest result {
			.packer = to_path(d.packer->text()),
			.map_folder = to_path(context.map_folder),
			.startup_map = to_path(context.startup_map),
			.target = to_path(d.output->text()),
			.backup = std::nullopt,
			.key_file = to_path(d.key->text()),
			.engine_key = d.test_key->isChecked() ? wmprotect::EngineKey::test : wmprotect::EngineKey::release,
			.temp_root = to_path(context.temp_root),
		};
		if (d.backup->isChecked()) {
			result.backup = to_path(d.backup_file->text());
		}
		return result;
	}

	void forget_result() {
		notes.clear();
		notes_replace_hint = false;
		built = false;
		key_password_wrong = false;
	}

	/// A path or the backup choice changed: the disk is asked again shortly.
	void changed() {
		if (run) {
			return;
		}
		forget_result();
		project_error.clear();
		check_pending = true;
		debounce->start();
		present();
	}

	void check_now() {
		debounce->stop();
		if (check_cancel) {
			*check_cancel = true;
		}
		check_cancel = std::make_shared<std::atomic<bool>>(false);
		check_pending = true;
		const std::uint64_t number = ++check_number;
		// Detached: a network path can block for long, and closing the window must not wait for it. `this` is used only by the posted task,
		// which the gate drops once the window is going away.
		std::thread([this, number, asked = request(), program = warmash, cancel = check_cancel, to = gate]() {
			Checked answer;
			try {
				answer = check_fields(asked, program, *cancel);
			} catch (const std::exception& e) {
				std::println("Protected build: the checks failed: {}", e.what());
				answer.refusal = wmprotect::BuildRefusal { .reason = wmprotect::RefusalReason::map_unreadable };
			}
			to->post([this, number, answer = std::move(answer)]() {
				if (number != check_number || run) {
					return;
				}
				checked = answer;
				check_pending = false;
				if (answer.detected_packer && d.packer->text().isEmpty()) {
					const QSignalBlocker blocker(d.packer);
					set_path(d.packer, to_text(*answer.detected_packer));
				}
				if (answer.key && !answer.key->fingerprint.empty()) {
					QSettings().setValue(wmprotect_setting::developer_key, d.key->text());
				}
				present();
			});
		}).detach();
	}

	std::optional<wmprotect::BuildRefusal> password_problem() const {
		const QString key = d.key_password->text();
		const QString first = d.backup_password->text();
		const QString second = d.backup_repeat->text();
		return wmprotect::check_build_passwords({ view_of(key), view_of(first), view_of(second) }, d.backup->isChecked());
	}

	/// The marks below the password fields. An empty field is no error, it only keeps Build off.
	void present_passwords() {
		using wmprotect::RefusalReason;
		const auto text_of = [](const wmprotect::BuildRefusal& refusal) { return to_text(wmprotect::build_refusal_text(refusal)); };
		const QString key = d.key_password->text();
		const QString first = d.backup_password->text();
		const QString second = d.backup_repeat->text();

		const auto key_problem = wmprotect::check_password(view_of(key));
		if (!key.isEmpty() && key_problem) {
			d.key_password_state->set(FieldState::Kind::error, text_of({ .reason = RefusalReason::key_password, .password = *key_problem }));
		} else if (key_password_wrong && key.isEmpty()) {
			d.key_password_state->set(FieldState::Kind::error, "The key password is wrong.");
		} else {
			d.key_password_state->set(FieldState::Kind::none);
		}

		d.backup_state->set(FieldState::Kind::none);
		if (!d.backup->isChecked()) {
			return;
		}
		const auto backup_problem = wmprotect::check_password(view_of(first));
		if (!first.isEmpty() && backup_problem) {
			d.backup_state->set(FieldState::Kind::error, text_of({ .reason = RefusalReason::backup_password, .password = *backup_problem }));
		} else if (!second.isEmpty() && first != second) {
			d.backup_state->set(FieldState::Kind::error, text_of({ .reason = RefusalReason::backup_repeat }));
		}
	}

	/// The window while no build runs.
	void present() {
		if (run) {
			return;
		}
		const bool map_refused = checked && checked->refusal && about_the_map(checked->refusal->reason);

		d.refusal->setVisible(map_refused);
		if (map_refused) {
			d.refusal_text->set_full_text(to_text(wmprotect::build_refusal_text(*checked->refusal)));
			d.clear_passwords();
		}
		d.form->setEnabled(!map_refused);
		for (QWidget* widget : std::initializer_list<QWidget*> { d.backup_file, d.backup_browse, d.backup_password, d.backup_repeat }) {
			widget->setEnabled(d.backup->isChecked());
		}

		d.packer_state->set(FieldState::Kind::none);
		d.project_state->set(FieldState::Kind::none);
		d.key_state->set(FieldState::Kind::none);
		d.output_state->set(FieldState::Kind::none);
		d.backup_file_state->set(FieldState::Kind::none);
		d.create_project_id->hide();
		present_passwords();

		const bool packer_usable = checked && !checked->packer && checked->version && checked->version->usable;
		d.create_project_id->setEnabled(packer_usable && !creating_project);
		d.new_key->setEnabled(packer_usable);

		bool field_error = d.key_password_state->kind() == FieldState::Kind::error || d.backup_state->kind() == FieldState::Kind::error;
		if (checked) {
			if (checked->packer) {
				d.packer_state->set(
					FieldState::Kind::error,
					to_text(wmprotect::build_refusal_text({ .reason = wmprotect::RefusalReason::packer, .packer = *checked->packer }))
				);
			} else if (checked->version) {
				d.packer_state->set(
					checked->version->usable ? FieldState::Kind::ok : FieldState::Kind::error,
					test_launch::shown_message(to_text(checked->version->text))
				);
			}
			if (checked->project_exists) {
				if (checked->project_id) {
					d.project_state->set(FieldState::Kind::ok, "Project id " + to_text(*checked->project_id));
				} else {
					d.project_state->set(FieldState::Kind::warning, "HiveWE cannot read a project id from this file.");
				}
			} else if (!map_refused) {
				d.project_state->set(FieldState::Kind::warning, "No project id yet. One is created once and kept next to your map folder.");
				// A missing project id is not an error of the path: the field keeps its normal border.
				d.project->setProperty("fieldState", "");
				d.project->style()->unpolish(d.project);
				d.project->style()->polish(d.project);
				d.create_project_id->show();
				if (!project_error.isEmpty()) {
					d.project_state->set(FieldState::Kind::error, project_error);
				}
			}
			if (d.key->text().isEmpty()) {
				d.key_state->set(FieldState::Kind::warning, "No developer key yet. Choose your key file, or make one with New Key.");
			} else if (checked->key_stale) {
				// Nothing about the new path until it was looked at.
			} else if (!checked->key_exists) {
				d.key_state->set(FieldState::Kind::error, "The key file was not found.");
				field_error = true;
			} else if (checked->key) {
				if (!checked->key->fingerprint.empty()) {
					d.key_state->set(FieldState::Kind::ok, "Fingerprint " + to_text(checked->key->fingerprint));
				} else {
					d.key_state->set(
						checked->key->bad_key ? FieldState::Kind::error : FieldState::Kind::warning,
						test_launch::shown_message(to_text(checked->key->error))
					);
					field_error = field_error || checked->key->bad_key;
				}
			}
			if (checked->refusal && checked->refusal->reason == wmprotect::RefusalReason::path && checked->refusal->path) {
				const wmprotect::PathRole role = checked->refusal->path->path;
				FieldState* marked = role == wmprotect::PathRole::key_file ? d.key_state
					: role == wmprotect::PathRole::backup				  ? d.backup_file_state
																		  : d.output_state;
				marked->set(FieldState::Kind::error, to_text(wmprotect::build_refusal_text(*checked->refusal)));
				field_error = true;
			}
		}

		const auto passwords = password_problem();
		const bool bad_key = checked && checked->key && checked->key->bad_key;
		const bool ready = !check_pending && packer_usable && !checked->refusal && checked->project_exists && checked->key_exists
			&& !bad_key && !passwords && context.save;
		d.build->setEnabled(ready);
		d.build->setVisible(!built);
		d.cancel->hide();
		d.show_in_explorer->setVisible(built);
		d.close_button->setEnabled(true);
		(built ? d.show_in_explorer : d.key->text().isEmpty() ? d.new_key : d.build)->setDefault(true);

		d.clear_status();
		if (!map_refused) {
			for (const Note& note : notes) {
				if (note.path) {
					d.add_status_path(note.text);
				} else {
					QLabel* label = d.add_status_line(note.text, note.icon, note.muted);
					if (note.strong) {
						label->setProperty("strongLabel", true);
					}
				}
			}
			if (!notes_replace_hint) {
				QString hint_text;
				if (check_pending || !checked) {
					hint_text = "Checking...";
				} else if (!packer_usable) {
					hint_text = checked->version && checked->version->too_new ? "Choose an older wmprotect.exe, or update HiveWE."
																			  : "Choose wmprotect.exe to build.";
				} else if (!checked->project_exists) {
					hint_text = "Create the project id to build.";
				} else if (d.key->text().isEmpty()) {
					hint_text = "Choose a developer key to build.";
				} else if (field_error) {
					hint_text = "Fix the marked fields to build.";
				} else if (checked->refusal) {
					hint_text = to_text(wmprotect::build_refusal_text(*checked->refusal));
				} else if (passwords) {
					hint_text = "Type the passwords to build.";
				} else {
					hint_text = "Ready to build.";
				}
				d.add_status_line(hint_text, Icon::none, true);
			}
		}
		d.show_status();
		d.fit_height();
	}

	void present_running() {
		using wmprotect::BuildStage;
		d.refusal->hide();
		d.form->setEnabled(false);
		d.build->hide();
		d.show_in_explorer->hide();
		d.cancel->show();
		// While the map is saved HiveWE cannot react.
		d.cancel->setEnabled(!cancelling && stage != BuildStage::saving);
		d.cancel->setDefault(true);
		d.close_button->setEnabled(false);

		d.clear_status();
		if (cancelling) {
			d.add_status_line("Stopping wmprotect...");
			d.add_progress(0, true);
		} else if (stage == BuildStage::packing || stage == BuildStage::inspecting) {
			d.add_status_line("Building the protected map...");
			d.add_progress(stage == BuildStage::inspecting ? 100 : 0, false);
			if (d.test_key->isChecked()) {
				d.add_status_line("Test key: only WarMash development builds will open this file.", Icon::warning);
			}
		} else {
			d.add_status_line("Saving map to a temporary folder...");
			d.add_progress(0, true);
		}
		d.show_status();
		d.fit_height();
	}

	void start() {
		if (run || !d.build->isEnabled() || !context.save) {
			return;
		}
		debounce->stop();
		if (check_cancel) {
			*check_cancel = true;
		}
		++check_number;
		forget_result();
		cancelling = false;
		stage = wmprotect::BuildStage::checking;

		// Holds a copy of the save step and nothing of the window.
		wmprotect::SaveStep step = [save = context.save](const fs::path& folder) -> std::expected<void, std::string> {
			const QString error = save(to_text(folder));
			if (error.isEmpty()) {
				return {};
			}
			return std::unexpected(error.toStdString());
		};
		wmprotect::BuildEvents events {
			.stage =
				[this](const wmprotect::BuildStage next) {
					stage = next;
					present_running();
					// The save blocks this thread: the window has to be painted now.
					if (next == wmprotect::BuildStage::saving) {
						d.repaint();
					}
				},
			.progress =
				[this](const wmprotect::Progress& value) {
					if (!cancelling && d.progress && value.total > 0) {
						d.progress->setValue(static_cast<int>(100.0 * static_cast<double>(value.done) / static_cast<double>(value.total)));
					}
				},
			.finished = [this](const wmprotect::BuildResult& result) { finished(result); },
		};
		const QString key = d.key_password->text();
		const QString first = d.backup_password->text();
		const QString second = d.backup_repeat->text();
		run = std::make_unique<wmprotect::Build>(
			request(),
			wmprotect::BuildPasswords { view_of(key), view_of(first), view_of(second) },
			std::move(step),
			std::move(events),
			[to = gate](std::function<void()> task) { to->post(std::move(task)); }
		);
		present_running();
	}

	void cancel() {
		if (!run || cancelling) {
			return;
		}
		cancelling = true;
		run->cancel();
		present_running();
	}

	void finished(const wmprotect::BuildResult& ended) {
		using wmprotect::BuildStatus;
		const wmprotect::BuildResult result = ended;
		run.reset();
		cancelling = false;
		forget_result();
		d.clear_passwords();

		if (result.status == BuildStatus::success) {
			built = true;
			notes_replace_hint = true;
			built_file = to_text(result.target);
			notes.push_back({ .text = "Protected map built.", .icon = Icon::ok, .strong = true });
			QString file = QDir::toNativeSeparators(built_file);
			if (result.file_size) {
				file += " (" + size_text(*result.file_size) + ")";
			}
			notes.push_back({ .text = file, .path = true });
			if (result.backup) {
				notes.push_back({ .text = "Backup: " + QDir::toNativeSeparators(to_text(*result.backup)), .path = true });
			}
			if (result.signer) {
				notes.push_back({ .text = test_launch::shown_message(
									  "Signed by " + to_text(result.signer->name) + " (fingerprint " + to_text(result.signer->fingerprint) + ")"
								  ) });
			}
			if (result.test_key) {
				notes.push_back({ .text = "Test key: only WarMash development builds open this file.", .icon = Icon::warning });
			}
		} else if (result.status == BuildStatus::wrong_password) {
			key_password_wrong = true;
			notes_replace_hint = true;
			notes.push_back({ .text = "Not built. Nothing was written.", .icon = Icon::error });
			notes.push_back({ .text = "Type the passwords again.", .muted = true });
		} else if (result.status == BuildStatus::cancelled) {
			notes_replace_hint = true;
			notes.push_back({ .text = to_text(result.text),
							  .icon = result.target_replaced || result.backup_replaced ? Icon::warning : Icon::none });
		}
		for (const std::wstring& left : result.left_behind) {
			notes.push_back({ .text = "A temporary file or folder was left behind:", .icon = Icon::warning });
			notes.push_back({ .text = to_text(left), .path = true });
		}
		for (const wmprotect::Message& warning : result.warnings) {
			if (warning.code != "temp_file_left" && warning.code != "test_engine_key") {
				notes.push_back({ .text = test_launch::shown_message(to_text(warning.text)), .icon = Icon::warning });
			}
		}

		const bool refused = result.status == BuildStatus::refused && result.refusal;
		if (refused && about_the_map(result.refusal->reason)) {
			// As the checks would show it; nothing was saved or written.
			if (!checked) {
				checked.emplace();
			}
			checked->refusal = result.refusal;
			check_pending = false;
			present();
		} else {
			// What a refusal was about may be gone by now, or show in its field: the checks run again either way.
			if (refused) {
				notes.push_back({ .text = "Not built. " + test_launch::shown_message(to_text(result.text)), .icon = Icon::error });
			}
			check_pending = true;
			present();
			check_now();
		}
		if (result.status == BuildStatus::wrong_password) {
			d.key_password->setFocus();
		}
		show_failure(result);
	}

	void create_project_id() {
		const auto project_file = wmprotect::project_file_path(to_path(context.map_folder));
		if (run || creating_project || !project_file) {
			return;
		}
		creating_project = true;
		project_error.clear();
		present();
		// Not cancelled when the window goes: the file is small and the run has a time limit.
		std::thread([this, to = gate, packer = to_path(d.packer->text()), project = *project_file]() {
			std::wstring error;
			try {
				if (const auto created = wmprotect::create_project_file(packer, project); !created) {
					error = created.error();
				}
			} catch (const std::exception& e) {
				std::println("Protected build: creating the project id failed: {}", e.what());
				error = L"The project id could not be created.";
			}
			to->post([this, error]() {
				creating_project = false;
				project_error = test_launch::shown_message(to_text(error));
				if (!run) {
					check_pending = true;
					present();
					check_now();
				}
			});
		}).detach();
	}

	void choose_packer() {
		const QPointer<WarMashBuildDialog> alive(&d);
		const QString picked = test_launch::pick_file(&d, "Choose wmprotect.exe", d.packer->text(), "wmprotect (wmprotect.exe)");
		if (alive && !picked.isEmpty()) {
			QSettings().setValue(wmprotect_setting::packer, picked);
			set_path(d.packer, picked);
		}
	}

	/// A key file was picked or made.
	void use_key(const QString& path) {
		QSettings().setValue(wmprotect_setting::developer_key, path);
		if (d.key->text() == path) {
			// The same name, but perhaps another file.
			if (checked) {
				checked->key.reset();
				checked->key_stale = true;
			}
			changed();
		} else {
			d.key->setText(path);
		}
	}

	void new_key() {
		auto* dialog = new NewDevKeyDialog(d.packer->text(), context.map_folder, NewDevKeyDialog::suggested_key_file(), &d);
		// The dialog is a child of the window, which therefore outlives it.
		dialog->created = [this](const QString& path) { use_key(path); };
		dialog->open();
	}

	/// The failures that get a box of their own (frames B12 to B15). Modal to the window, without a nested event loop.
	void show_failure(const wmprotect::BuildResult& result) {
		using wmprotect::BuildStatus;
		QString text;
		bool with_details = false;
		auto icon = QMessageBox::Critical;
		const auto path_text = [](const fs::path& path) { return test_launch::shown_path(QDir::toNativeSeparators(to_text(path))); };
		const QString said = test_launch::shown_message(to_text(result.text));
		const bool nothing_known_replaced = !result.target_replaced && !result.text.contains(L"cannot tell");
		const QString not_built = nothing_known_replaced ? "Not built. " + said : said;

		switch (result.status) {
			case BuildStatus::success:
			case BuildStatus::wrong_password:
			case BuildStatus::cancelled:
			case BuildStatus::refused:
				return;
			case BuildStatus::target_in_use:
				text = said + "\n\n" + path_text(result.target);
				if (result.backup) {
					text += "\n" + path_text(*result.backup);
				}
				break;
			case BuildStatus::target_not_replaced:
				icon = QMessageBox::Warning;
				text = said + "\nClose whatever uses it (for example WarMash) and build again.";
				if (result.backup) {
					text += "\n\nNew backup:\n" + path_text(*result.backup);
				}
				text += "\n\nOld map file, unchanged:\n" + path_text(result.target);
				break;
			case BuildStatus::no_release_key:
				text = not_built;
				break;
			case BuildStatus::packer_broken:
				with_details = true;
				// The short texts only while nothing was added about what had been replaced.
				if (result.text == wmprotect::describe_end(wmprotect::Command::pack, 1, "").text) {
					text = "Not built. wmprotect did not start.\n"
						   "Check that the wmprotect folder is complete, with its app and runtime folders.";
				} else if (result.text == wmprotect::describe_end(wmprotect::Command::pack, 6, "internal").text) {
					text = "Not built. wmprotect had an internal error. Nothing was replaced.";
				} else {
					text = not_built;
				}
				break;
			case BuildStatus::failed:
			case BuildStatus::save_failed:
			case BuildStatus::staging_failed:
				with_details = true;
				text = not_built;
				break;
		}

		auto* box = new QMessageBox(&d);
		box->setObjectName("warmashBuildFailure");
		box->setAttribute(Qt::WA_DeleteOnClose);
		box->setWindowTitle(d.windowTitle());
		box->setIcon(icon);
		box->setTextFormat(Qt::PlainText);
		box->setText(text);
		if (with_details && !result.details.empty()) {
			box->setDetailedText(to_text(result.details));
		}
		box->addButton(QMessageBox::Close);
		box->open();
	}

	/// The picker for a file to write.
	void browse_output(QLineEdit* edit, const QString& title, const QString& filter) {
		const QPointer<WarMashBuildDialog> alive(&d);
		const QString picked = test_launch::qa_picker ? test_launch::qa_picker(title, edit->text())
													  : QFileDialog::getSaveFileName(&d, title, edit->text(), filter);
		if (alive && !picked.isEmpty()) {
			edit->setText(QDir::toNativeSeparators(picked));
		}
	}
};

WarMashBuildDialog::WarMashBuildDialog(QWidget* parent)
	: QDialog(parent) {
	setWindowTitle("Build Protected WarMash Map");
	setObjectName("warmashBuild");
	setWindowModality(Qt::WindowModal);
	setAttribute(Qt::WA_DeleteOnClose);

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
	map_name = new ElidedLabel(content);
	map_name->setObjectName("warmashBuildMapName");
	map_name->setProperty("strongLabel", true);
	map_name->setMaximumWidth(window_width / 2);
	map_path = new ElidedLabel(content);
	map_path->setObjectName("warmashBuildMapPath");
	map_path->setProperty("hintLabel", true);
	summary->addWidget(map_name, 0, Qt::AlignTop);
	summary->addWidget(map_path, 1, Qt::AlignTop);
	content_layout->addLayout(summary);
	content_layout->addWidget(hint(
		"Builds what is open now, including unsaved changes. Your map folder is not changed.\n"
		"Hidden items (names starting with a dot) and HiveWE temporary files are left out.",
		content
	));
	refusal = new QWidget(content);
	refusal->setObjectName("warmashBuildRefusal");
	auto* refusal_row = new QHBoxLayout(refusal);
	refusal_row->setContentsMargins(0, 0, 0, 0);
	refusal_row->setSpacing(spacing);
	auto* refusal_icon = new QLabel(refusal);
	refusal_icon->setFixedSize(14, 14);
	refusal_icon->setPixmap(theme::icon("state-error").pixmap(QSize(14, 14), devicePixelRatioF()));
	refusal_row->addWidget(refusal_icon, 0, Qt::AlignTop);
	refusal_text = new ElidedLabel(refusal);
	refusal_text->setObjectName("warmashBuildRefusalText");
	refusal_row->addWidget(refusal_text, 1, Qt::AlignTop);
	content_layout->addWidget(refusal);
	refusal->hide();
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
	backup_file_state = new FieldState(backup_file, false, form);
	add_indented(fields, backup_file_state);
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

WarMashBuildDialog::~WarMashBuildDialog() {
	if (flow) {
		flow->close();
	}
}

void WarMashBuildDialog::open_map(Context context) {
	const fs::path folder = to_path(context.map_folder);
	map_name->set_full_text(context.map_name);
	map_path->set_full_text(context.shown_folder.isEmpty() ? QString("not saved yet") : context.shown_folder);
	set_path(packer, context.packer);
	set_path(key, context.key_file);
	if (const auto project_file = wmprotect::project_file_path(folder)) {
		set_path(project, to_text(*project_file));
	}
	if (const auto defaults = wmprotect::default_outputs(folder)) {
		set_path(output, to_text(defaults->target));
		set_path(backup_file, to_text(defaults->backup));
	}
	// The release engine key does not exist yet.
	test_key->setChecked(true);
	engine_hint->setText("A file built with the test key opens only in WarMash development builds.");

	flow = std::make_unique<Flow>(*this, std::move(context));
	// Answers about another file must not stand next to the new path.
	connect(packer, &QLineEdit::textChanged, this, [this]() {
		if (flow->checked) {
			flow->checked->version.reset();
			flow->checked->packer.reset();
			flow->checked->key.reset();
		}
		flow->changed();
	});
	connect(key, &QLineEdit::textChanged, this, [this]() {
		if (flow->checked) {
			flow->checked->key.reset();
			flow->checked->key_stale = true;
		}
	});
	for (QLineEdit* edit : { key, output, backup_file }) {
		connect(edit, &QLineEdit::textChanged, this, [this, edit]() {
			edit->setToolTip(edit->text());
			flow->changed();
		});
	}
	connect(backup, &QCheckBox::toggled, this, [this]() { flow->changed(); });
	connect(test_key, &QRadioButton::toggled, this, [this](const bool test) {
		engine_hint->setText(test ? "A file built with the test key opens only in WarMash development builds." : "For official WarMash builds.");
		flow->forget_result();
		flow->present();
	});
	for (QLineEdit* edit : { key_password, backup_password, backup_repeat }) {
		connect(edit, &QLineEdit::textChanged, this, [this](const QString& text) {
			// Emptying the fields after a run must not take its result away.
			if (!text.isEmpty()) {
				flow->forget_result();
			}
			flow->present();
		});
	}
	connect(build, &QPushButton::clicked, this, [this]() { flow->start(); });
	connect(cancel, &QPushButton::clicked, this, [this]() { flow->cancel(); });
	connect(show_in_explorer, &QPushButton::clicked, this, [this]() {
		if (flow->context.reveal) {
			flow->context.reveal(flow->built_file);
		} else {
			show_in_explorer_window(flow->built_file);
		}
	});
	connect(key_browse, &QPushButton::clicked, this, [this]() {
		const QPointer<WarMashBuildDialog> alive(this);
		const QString picked = test_launch::pick_file(this, "Developer Key", key->text(), "Developer key (*.wmdevkey)");
		if (alive && !picked.isEmpty()) {
			flow->use_key(picked);
		}
	});
	connect(packer_browse, &QPushButton::clicked, this, [this]() { flow->choose_packer(); });
	connect(create_project_id, &QPushButton::clicked, this, [this]() { flow->create_project_id(); });
	connect(new_key, &QPushButton::clicked, this, [this]() { flow->new_key(); });
	connect(output_browse, &QPushButton::clicked, this, [this]() {
		flow->browse_output(output, "Output File", "Protected WarMash map (*.wmmap)");
	});
	connect(backup_browse, &QPushButton::clicked, this, [this]() {
		flow->browse_output(backup_file, "Backup File", "WarMash source backup (*.wmbak)");
	});

	flow->present();
	flow->check_now();
}

void WarMashBuildDialog::reject() {
	if (flow && flow->run) {
		flow->cancel();
		return;
	}
	clear_passwords();
	QDialog::reject();
}

void WarMashBuildDialog::clear_passwords() {
	for (QLineEdit* password : { key_password, backup_password, backup_repeat }) {
		if (!password->text().isEmpty()) {
			// setText also drops the field's undo history, unlike clear().
			password->setText(QString());
		}
	}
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

void WarMashBuildDialog::add_status_path(const QString& text) {
	auto* line = new ElidedLabel(status->parentWidget());
	line->set_full_text(text);
	status->addWidget(line);
}

void WarMashBuildDialog::add_progress(const int value, const bool busy) {
	progress = new QProgressBar(status->parentWidget());
	progress->setObjectName("warmashBuildProgress");
	progress->setRange(0, busy ? 0 : 100);
	progress->setValue(value);
	progress->setFormat("%p%");
	progress->setAlignment(Qt::AlignCenter);
	progress->setTextVisible(!busy);
	status->addWidget(progress);
}

void WarMashBuildDialog::show_status() {
	for (int i = 0; i < status->count(); ++i) {
		if (QWidget* line = status->itemAt(i)->widget()) {
			line->show();
		}
	}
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

	map_name->set_full_text("NCOW_Spell_Dev.w3x");
	map_path->set_full_text(map_folder);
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
		add_progress(42, false);
		add_status_line("Test key: only WarMash development builds will open this file.", Icon::warning);
	} else if (done) {
		add_status_line("Protected map built.", Icon::ok)->setProperty("strongLabel", true);
		add_status_path(output_path + " (412.6 MB)");
		add_status_path("Backup: " + backup_path);
		add_status_line("Signed by Lufion (fingerprint " + fingerprint + ")");
		add_status_line("Test key: only WarMash development builds open this file.", Icon::warning);
	} else {
		add_status_line("Ready to build.", Icon::none, true);
	}
	show_status();
}
