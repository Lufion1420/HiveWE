#include "wmprotect_check_qa.h"

#include <QApplication>
#include <QCheckBox>
#include <QDir>
#include <QElapsedTimer>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QRadioButton>
#include <QSettings>
#include <QTimer>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <tlhelp32.h>

#include "menus/wmprotect_setup_ui.h"

import std;
import WmProtected;
import WmProtectClient;
import WmProtectProcess;
import WmProtectBuild;
import WmProtectSetup;

namespace fs = std::filesystem;

namespace {
/// Part of every password of this run, and of nothing else: no file may hold it.
constexpr std::string_view sentinel = "SNTL7Q";

QString text_of(const fs::path& path) {
	return QDir::toNativeSeparators(QString::fromStdWString(path.wstring()));
}

QString qt(const std::wstring& text) {
	return QString::fromStdWString(text);
}

std::wstring_view view_of(const QString& text) {
	return { reinterpret_cast<const wchar_t*>(text.utf16()), static_cast<std::size_t>(text.size()) };
}

/// The path in the form Windows takes at any length.
fs::path long_form(const fs::path& path) {
	return fs::path(L"\\\\?\\" + fs::path(path).make_preferred().native());
}

std::string read_file(const fs::path& path) {
	std::ifstream in(path, std::ios::binary);
	return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

void write_file(const fs::path& path, const std::string& bytes) {
	std::error_code error;
	fs::create_directories(path.parent_path(), error);
	std::ofstream(path, std::ios::binary | std::ios::trunc) << bytes;
}

/// Every file and folder below `folder`, by relative name.
std::map<std::wstring, std::string> snapshot(const fs::path& folder) {
	std::map<std::wstring, std::string> result;
	std::error_code error;
	for (fs::recursive_directory_iterator entry(folder, error), end; !error && entry != end; entry.increment(error)) {
		result[entry->path().lexically_relative(folder).generic_wstring()] =
			entry->is_directory() ? std::string("<folder>") : read_file(entry->path());
	}
	return result;
}

/// Makes every missing level of `folder`, also beyond 260 characters.
bool make_long_folder(const fs::path& folder) {
	fs::path built = folder.root_path();
	for (const fs::path& part : folder.relative_path()) {
		built /= part;
		if (!CreateDirectoryW(long_form(built).c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) {
			return false;
		}
	}
	return true;
}

/// Copies the packer image, also to a folder beyond 260 characters.
bool copy_image(const fs::path& from, const fs::path& to) {
	if (!make_long_folder(to)) {
		return false;
	}
	std::error_code error;
	for (fs::recursive_directory_iterator entry(from, error), end; !error && entry != end; entry.increment(error)) {
		const fs::path target = to / entry->path().lexically_relative(from);
		if (entry->is_directory()) {
			if (!CreateDirectoryW(long_form(target).c_str(), nullptr)) {
				return false;
			}
		} else if (!CopyFileW(entry->path().c_str(), long_form(target).c_str(), TRUE)) {
			return false;
		}
	}
	return !error;
}

bool pump(const std::function<bool()>& done, const int milliseconds = 90000) {
	QElapsedTimer timer;
	timer.start();
	while (true) {
		QApplication::processEvents(QEventLoop::AllEvents, 20);
		QApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
		if (done()) {
			return true;
		}
		if (timer.elapsed() > milliseconds) {
			return false;
		}
		Sleep(5);
	}
}

void settle(const int milliseconds) {
	pump([]() { return false; }, milliseconds);
}

/// The processes whose program lies below `folder`: the packers this run started.
std::size_t processes_below(const fs::path& folder) {
	std::wstring prefix = fs::path(folder).make_preferred().native() + L"\\";
	std::size_t count = 0;
	const HANDLE list = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
	if (list == INVALID_HANDLE_VALUE) {
		return std::numeric_limits<std::size_t>::max();
	}
	PROCESSENTRY32W entry { .dwSize = sizeof(PROCESSENTRY32W) };
	for (BOOL more = Process32FirstW(list, &entry); more; more = Process32NextW(list, &entry)) {
		const HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ProcessID);
		if (!process) {
			continue;
		}
		std::wstring image(32768, L'\0');
		DWORD size = static_cast<DWORD>(image.size());
		if (QueryFullProcessImageNameW(process, 0, image.data(), &size) && size >= prefix.size()
			&& CompareStringOrdinal(image.data(), static_cast<int>(prefix.size()), prefix.data(), static_cast<int>(prefix.size()), TRUE)
				== CSTR_EQUAL) {
			++count;
		}
		CloseHandle(process);
	}
	CloseHandle(list);
	return count;
}

/// Holds a file open as another program would: `share` says what others may still do with it.
class Held {
  public:
	Held(const fs::path& path, const DWORD share)
		: handle(CreateFileW(path.c_str(), GENERIC_READ, share, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr)) {}
	~Held() {
		if (handle != INVALID_HANDLE_VALUE) {
			CloseHandle(handle);
		}
	}
	Held(const Held&) = delete;
	Held& operator=(const Held&) = delete;
	bool open() const {
		return handle != INVALID_HANDLE_VALUE;
	}

  private:
	HANDLE handle;
};

/// A run without a window, to its end. Empty when it was refused or did not end in time.
std::optional<wmprotect::RunResult> run_packer(wmprotect::RunRequest request, const std::vector<std::wstring_view>& passwords = {}) {
	wmprotect::RunResult result;
	wmprotect::RunEvents events;
	events.ended = [&result](const wmprotect::RunResult& end) { result = end; };
	request.timeout = std::chrono::seconds(60);
	// Declared after `result`, so destroyed first. The window's own checks may hold the one slot for a moment.
	QElapsedTimer waited;
	waited.start();
	while (waited.elapsed() < 30000) {
		auto started = wmprotect::start(request, passwords, events);
		if (started) {
			if (!pump([&]() { return (*started)->wait_for(std::chrono::milliseconds(0)); })) {
				return std::nullopt;
			}
			return result;
		}
		if (started.error().reason != wmprotect::Refusal::busy) {
			return std::nullopt;
		}
		settle(20);
	}
	return std::nullopt;
}

QString describe(const std::optional<wmprotect::RunResult>& run) {
	if (!run) {
		return "no result";
	}
	QString text = QString("exit %1").arg(run->exit_code);
	if (run->start_failure != wmprotect::StartFailure::none) {
		text += ", not started: " + qt(run->end.text);
	}
	if (run->error) {
		text += ", error " + QString::fromStdString(run->error->code) + ": " + qt(run->error->text);
	}
	for (const wmprotect::Message& warning : run->warnings) {
		text += ", warning " + QString::fromStdString(warning.code);
	}
	return text;
}

bool succeeded(const std::optional<wmprotect::RunResult>& run) {
	return run && run->start_failure == wmprotect::StartFailure::none && run->end.outcome == wmprotect::Outcome::success;
}
}

void qa_wmprotect_checks(
	const WmProtectQaHost& host, const fs::path& sandbox_given, const QString& capture_base,
	const std::function<bool(bool, const QString&)>& check, const std::function<void(const QString&)>& note
) {
	std::error_code ec;
	const fs::path sandbox = fs::absolute(sandbox_given, ec).lexically_normal().make_preferred();
	const fs::path image = sandbox / L"packer";
	const fs::path run = sandbox / L"run";

	for (fs::path ancestor = sandbox; !ancestor.empty() && ancestor != ancestor.parent_path(); ancestor = ancestor.parent_path()) {
		if (fs::exists(ancestor / L"settings.gradle", ec) || fs::exists(ancestor / L"wmprotect" / L"build.gradle", ec)) {
			check(false, "the sandbox is not inside a WarMash development tree");
			return;
		}
	}
	if (!check(fs::is_regular_file(image / L"wmprotect.exe", ec), "the sandbox holds a copy of the packer image in packer\\")
		|| !check(!fs::exists(run, ec) && fs::create_directories(run, ec), "the sandbox has no run\\ folder yet")) {
		return;
	}

	// --- Folders with Cyrillic, Japanese and emoji names -----------------------------------------------------------------------------------
	const fs::path root = run / L"Проверка 日本 🧪";
	const fs::path map_folder = root / L"Карты 地図 🗺" / L"Карта 地図 🗺.w3x";
	const fs::path packer = root / L"Пакер 梱包 📦" / L"wmprotect" / L"wmprotect.exe";
	const fs::path keys = root / L"Ключи 鍵 🔑";
	const fs::path key_file = keys / L"dev Ключ 鍵 🔑.wmdevkey";
	// Characters a shell would read: they must reach the packer unchanged, as arguments on stdin.
	const fs::path out = root / L"Вывод 出力 🎁 & ^ %PATH% !a! ; =";
	const fs::path target = out / L"Карта 地図 🗺.wmmap";
	const fs::path backup = out / L"Копия 控え 🗺.wmbak";
	const fs::path temp = run / L"temp";
	const fs::path project = map_folder.parent_path() / (map_folder.filename().wstring() + L".wmproject.json");

	// Temporary files of HiveWE and of the packer stay in the sandbox, where they are searched for the passwords.
	const std::wstring tmp_before = qEnvironmentVariable("TMP").toStdWString();
	const std::wstring temp_before = qEnvironmentVariable("TEMP").toStdWString();
	fs::create_directories(temp, ec);
	SetEnvironmentVariableW(L"TMP", temp.c_str());
	SetEnvironmentVariableW(L"TEMP", temp.c_str());
	const auto restore_environment = [&]() {
		SetEnvironmentVariableW(L"TMP", tmp_before.c_str());
		SetEnvironmentVariableW(L"TEMP", temp_before.c_str());
	};
	struct Restore {
		std::function<void()> run;
		~Restore() {
			run();
		}
	} const restore { restore_environment };

	fs::create_directories(map_folder.parent_path(), ec);
	fs::create_directories(keys, ec);
	fs::create_directories(out, ec);
	fs::copy(fs::path("data") / "test map", map_folder, fs::copy_options::recursive, ec);
	if (!check(!ec, "data/test map copied to the sandbox")) {
		return;
	}
	// Left out of what is packed.
	write_file(map_folder / L".git" / L"object", "x");
	write_file(map_folder / L"war3map.w3e.hivewe-tmp", "x");
	if (!check(copy_image(image, packer.parent_path()), "the packer image copied into a folder with a Unicode name")) {
		return;
	}
	QSettings().setValue(wmprotect_setting::packer, text_of(packer));
	QSettings().remove(wmprotect_setting::developer_key);

	const QString key_password = QString::fromUtf8("SNTL7Q key пароль \"x\" & %^ 🔑");
	const QString backup_password = QString::fromUtf8("SNTL7Q backup ß ;'()! 控え");
	const QString wrong_password = QString::fromUtf8("SNTL7Q wrong");

	// --- Driving the windows ---------------------------------------------------------------------------------------------------------------
	QPointer<WarMashBuildDialog> dialog;
	const auto capture = [&](const QString& name, QWidget* widget) {
		if (!capture_base.isEmpty() && widget) {
			widget->grab().save(capture_base + "." + name + ".png");
		}
	};
	QStringList save_boxes;
	QTimer watcher;
	QObject::connect(&watcher, &QTimer::timeout, host.window, [&]() {
		auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
		if (!box || !box->isVisible() || box->objectName() == "warmashBuildFailure") {
			return;
		}
		save_boxes << box->windowTitle() + ": " + box->text();
		box->done(box->standardButtons() & QMessageBox::Yes ? QMessageBox::Yes : QMessageBox::Ok);
	});
	watcher.start(50);

	const auto open_dialog = [&](const std::function<void(WarMashBuildDialog::Context&)>& adjust = {}) {
		delete dialog.data();
		WarMashBuildDialog::Context context = host.build_context();
		context.reveal = [](const QString&) {};
		if (adjust) {
			adjust(context);
		}
		dialog = new WarMashBuildDialog(host.window);
		dialog->open_map(std::move(context));
		dialog->show();
	};
	const auto edit = [&](const char* name) { return dialog->findChild<QLineEdit*>(name); };
	const auto button = [&](const char* name) { return dialog->findChild<QPushButton*>(name); };
	const auto status_text = [&]() {
		QStringList texts;
		for (const QLabel* label : dialog->findChild<QWidget*>("warmashBuildStatus")->findChildren<QLabel*>()) {
			if (!label->text().isEmpty()) {
				texts << (label->toolTip().isEmpty() ? label->text() : label->toolTip());
			}
		}
		return texts.join(" | ");
	};
	const auto field_texts = [](const QWidget* window) {
		QStringList texts;
		for (const QLabel* label : window->findChildren<QLabel*>()) {
			if (label->property("stateText").toBool() && !label->text().isEmpty()) {
				texts << label->text();
			}
		}
		return texts.join(" | ");
	};
	const auto type_passwords = [&](const QString& key) {
		edit("warmashBuildKeyPassword")->setText(key);
		if (dialog->findChild<QCheckBox*>("warmashBuildBackup")->isChecked()) {
			edit("warmashBuildBackupPassword")->setText(backup_password);
			edit("warmashBuildBackupRepeat")->setText(backup_password);
		}
	};
	const auto running = [&]() { return button("warmashBuildCancel")->isVisibleTo(dialog); };
	/// Fills the paths and passwords and waits until Build is on.
	const auto ready = [&](const fs::path& output, const std::optional<fs::path>& backup_to, const QString& key, const QString& what) {
		edit("warmashBuildOutput")->setText(text_of(output));
		dialog->findChild<QCheckBox*>("warmashBuildBackup")->setChecked(backup_to.has_value());
		if (backup_to) {
			edit("warmashBuildBackupFile")->setText(text_of(*backup_to));
		}
		type_passwords(key);
		const bool on = pump([&]() { return button("warmashBuildStart")->isEnabled(); });
		return check(on, what + ": Build is enabled: " + status_text() + " / " + field_texts(dialog));
	};
	const auto build = [&](const QString& what) {
		QElapsedTimer timer;
		timer.start();
		button("warmashBuildStart")->click();
		const bool ended = pump([&]() { return dialog && !running(); });
		settle(300);
		note(QString("%1: the build took %2 ms: %3").arg(what).arg(timer.elapsed()).arg(status_text()));
		return check(ended, what + ": the build ended");
	};
	/// The text of the failure box (and its details), then closes it.
	const auto take_box = [&](const QString& name) {
		QMessageBox* box = dialog->findChild<QMessageBox*>("warmashBuildFailure");
		if (!box) {
			return QString();
		}
		settle(50);
		capture(name, box);
		const QString text = box->text();
		note(name + ": box: " + text);
		note(name + ": details: " + box->detailedText().simplified());
		check(!text.contains(QString::fromLatin1(sentinel.data())) && !box->detailedText().contains(QString::fromLatin1(sentinel.data())),
			  name + ": no password in the box");
		delete box;
		return text;
	};
	const auto no_temp_files = [&](const QString& what) {
		QStringList found;
		std::error_code error;
		for (fs::recursive_directory_iterator entry(root, error), end; !error && entry != end; entry.increment(error)) {
			const std::wstring name = entry->path().filename().native();
			if (name.contains(L"wmprotect-") && name.ends_with(L".tmp")) {
				found << qt(name);
			}
		}
		for (fs::directory_iterator entry(temp, error), end; !error && entry != end; entry.increment(error)) {
			if (entry->path().filename().native().starts_with(L"hivewe-protected-")) {
				found << qt(entry->path().filename().native());
			}
		}
		const std::size_t processes = processes_below(run);
		check(!error && found.isEmpty() && processes == 0,
			  what + QString(": no temporary file or folder and no packer left (%1 processes) %2").arg(processes).arg(found.join(", ")));
	};

	host.load_map(map_folder / L"");
	if (!check(fs::equivalent(host.map_folder(), map_folder, ec), "the sandbox map with a Unicode name is open")) {
		return;
	}
	check(!host.unsaved(), "control: the loaded sandbox map has no unsaved work");

	// --- Version, project id, developer key ----------------------------------------------------------------------------------------------
	// The result of a wait is taken first: the arguments of one call have no fixed order, and the text must be the one after the wait.
	const auto wait_check = [&](const std::function<bool()>& done, const std::function<QString()>& text, const int milliseconds = 90000) {
		const bool passed = pump(done, milliseconds);
		return check(passed, text());
	};
	open_dialog();
	wait_check(
		[&]() { return field_texts(dialog).contains("wmprotect 0.0.0, interface 1"); },
		[&]() { return "version: the real packer is usable: " + field_texts(dialog); }
	);
	check(pump([&]() { return button("warmashBuildCreateProjectId")->isEnabled(); }), "project id: Create Project Id is enabled");
	button("warmashBuildCreateProjectId")->click();
	wait_check(
		[&]() { return field_texts(dialog).contains("Project id "); },
		[&]() { return "project id: created: " + field_texts(dialog); }
	);
	const auto project_id = wmprotect::read_project_id(project);
	check(project_id.has_value(), "project id: HiveWE reads the file the packer wrote");
	note("project file: " + QString::fromUtf8(read_file(project)).simplified());
	check(succeeded(run_packer(wmprotect::project_init_request(packer, project))) == false,
		  "project id: an existing file is not overwritten");

	check(pump([&]() { return button("warmashBuildNewKey")->isEnabled(); }), "new key: New Key is enabled");
	button("warmashBuildNewKey")->click();
	QString fingerprint;
	{
		const QPointer<NewDevKeyDialog> keygen = dynamic_cast<NewDevKeyDialog*>(dialog->findChild<QDialog*>("warmashNewKey"));
		if (!check(keygen != nullptr, "new key: the window opened")) {
			return;
		}
		keygen->findChild<QLineEdit*>("warmashNewKeyFile")->setText(text_of(key_file));
		keygen->findChild<QLineEdit*>("warmashNewKeyName")->setText(QString::fromUtf8("QA Тест 鍵"));
		keygen->findChild<QLineEdit*>("warmashNewKeyPassword")->setText(key_password);
		keygen->findChild<QLineEdit*>("warmashNewKeyRepeat")->setText(key_password);
		keygen->findChild<QPushButton*>("warmashNewKeyCreate")->click();
		wait_check(
			[&]() { return keygen->findChild<QPushButton*>("warmashNewKeyClose")->isVisibleTo(keygen); },
			[&]() {
				const auto* status = keygen->findChild<QLabel*>("warmashNewKeyStatus");
				return QString("new key: created") + (status->isVisibleTo(keygen) ? ": " + status->text() : QString());
			}
		);
		fingerprint = keygen->findChild<QLabel*>("warmashNewKeyFingerprint")->text();
		capture("k2", keygen);
		check(fingerprint.size() == 39 && fs::is_regular_file(key_file, ec), "new key: fingerprint shown and file written: " + fingerprint);
		delete keygen.data();
	}
	wait_check(
		[&]() { return field_texts(dialog).contains("Fingerprint " + fingerprint); },
		[&]() { return "fingerprint: the build window shows the same one: " + field_texts(dialog); }
	);
	check(QSettings().value(wmprotect_setting::developer_key).toString() == text_of(key_file), "new key: only its path is remembered");

	// --- Build with backup --------------------------------------------------------------------------------------------------------------
	const auto map_before = snapshot(map_folder);
	if (!ready(target, backup, key_password, "build")) {
		return;
	}
	build("build");
	capture("b10", dialog);
	const QString success = status_text();
	check(success.contains("Protected map built.") && success.contains(text_of(target)) && success.contains("Backup: " + text_of(backup))
			  && success.contains("Signed by " + QString::fromUtf8("QA Тест 鍵") + " (fingerprint " + fingerprint + ")")
			  && success.contains("Test key:"),
		  "build: the result lines: " + success);
	check(!success.contains("left behind"), "build: nothing left behind");
	check(fs::is_regular_file(target, ec) && fs::is_regular_file(backup, ec), "build: map file and backup exist");
	check(snapshot(map_folder) == map_before && !host.unsaved(), "build: map folder unchanged, no unsaved work");
	no_temp_files("build");

	const auto verified = run_packer(wmprotect::verify_request(packer, target));
	check(succeeded(verified), "verify: exit 0: " + describe(verified));

	const auto inspected = run_packer(wmprotect::inspect_request(packer, target));
	if (check(succeeded(inspected), "inspect: exit 0: " + describe(inspected))) {
		note("inspect map: " + QString::fromStdString(inspected->output).simplified());
		const auto answer = wmprotect::parse_inspect(inspected->output);
		if (check(answer.has_value(), "inspect: HiveWE reads the answer")) {
			check(answer->is_protected && answer->signature_valid && answer->kind == "map" && answer->test_key == true && !answer->refusal,
				  "inspect: a protected, signed test key map");
			check(project_id && answer->project_id && wmprotect::from_utf8(*answer->project_id) == *project_id,
				  "inspect: projectId equals the project file");
			check(answer->fingerprint && QString::fromStdString(*answer->fingerprint) == fingerprint,
				  "inspect: the fingerprint of the developer key");
		}
	}
	const auto inspected_backup = run_packer(wmprotect::inspect_request(packer, backup));
	if (check(succeeded(inspected_backup), "inspect backup: exit 0: " + describe(inspected_backup))) {
		note("inspect backup: " + QString::fromStdString(inspected_backup->output).simplified());
		const auto answer = wmprotect::parse_inspect(inspected_backup->output);
		check(answer && answer->kind == "source", "inspect backup: kind source");
	}
	{
		const fs::path plain = out / L"plain 平文.wmmap";
		write_file(plain, "not a protected file");
		const auto answer = run_packer(wmprotect::inspect_request(packer, plain));
		note("inspect plain: " + describe(answer) + " " + (answer ? QString::fromStdString(answer->output).simplified() : QString()));
		const auto read = answer ? wmprotect::parse_inspect(answer->output) : std::nullopt;
		check(succeeded(answer) && read && !read->is_protected, "inspect: a file that is not protected is told as such");
		fs::remove(plain, ec);
	}

	// --- Open Map (MPQ) on the real outputs ----------------------------------------------------------------------------------------------
	for (const fs::path& file : { target, backup }) {
		const QString refusal = host.open_mpq(file, run / L"unpack");
		check(refusal.contains("protected") && fs::equivalent(host.map_folder(), map_folder, ec) && !fs::exists(run / L"unpack", ec),
			  "open: the real output is refused, nothing unpacked: " + refusal.simplified());
	}

	// --- A build whose staging folder is looked at, and its restore ------------------------------------------------------------------------
	const fs::path second_target = out / L"Второй 二 🗺.wmmap";
	const fs::path second_backup = out / L"Второй 二 🗺.wmbak";
	std::map<std::wstring, std::string> staged;
	{
		const WarMashBuildDialog::Context context = host.build_context();
		wmprotect::BuildRequest request {
			.packer = packer,
			.map_folder = map_folder,
			.startup_map = fs::path(context.startup_map.toStdWString()),
			.target = second_target,
			.backup = second_backup,
			.key_file = key_file,
			.engine_key = wmprotect::EngineKey::test,
		};
		std::optional<wmprotect::BuildResult> ended;
		wmprotect::BuildEvents events;
		events.stage = [&](const wmprotect::BuildStage stage) {
			// Called before `pack` starts: the staging folder is complete.
			if (stage == wmprotect::BuildStage::packing) {
				std::error_code error;
				for (fs::directory_iterator entry(temp, error), end; !error && entry != end; entry.increment(error)) {
					if (fs::is_directory(entry->path() / L"stage", error)) {
						staged = snapshot(entry->path() / L"stage");
					}
				}
			}
		};
		events.finished = [&](const wmprotect::BuildResult& result) { ended = result; };
		wmprotect::Build direct(
			request,
			{ view_of(key_password), view_of(backup_password), view_of(backup_password) },
			[save = context.save](const fs::path& folder) -> std::expected<void, std::string> {
				const QString error = save(text_of(folder));
				return error.isEmpty() ? std::expected<void, std::string>() : std::unexpected(error.toStdString());
			},
			std::move(events),
			[window = host.window](std::function<void()> task) { QMetaObject::invokeMethod(window, std::move(task), Qt::QueuedConnection); }
		);
		const bool finished = pump([&]() { return ended.has_value(); });
		check(finished && ended && ended->status == wmprotect::BuildStatus::success,
			  "second build: success: " + (ended ? qt(ended->text) : QString("no result")));
	}
	check(staged.contains(L"war3map.w3i") && !staged.contains(L".git") && !staged.contains(L"war3map.w3e.hivewe-tmp"),
		  QString("second build: %1 entries staged, no root dot entries or temporary files").arg(staged.size()));

	const fs::path restored = out / L"Восстановлено 復元 🧩";
	QPointer<WarMashRestoreDialog> restore_dialog;
	const auto restore_edit = [&](const char* name) { return restore_dialog->findChild<QLineEdit*>(name); };
	const auto restore_button = [&](const char* name) { return restore_dialog->findChild<QPushButton*>(name); };
	const auto restore_status = [&]() {
		return restore_dialog->findChild<QLabel*>("warmashRestoreStatusText")->text().remove(QChar(0x200B));
	};
	const auto open_restore = [&]() {
		delete restore_dialog.data();
		pump([]() { return false; }, 100);
		restore_dialog = host.open_restore();
		return restore_dialog != nullptr;
	};
	const auto restore_run = [&](const fs::path& file, const fs::path& into, const QString& password, const QString& what) {
		if (!check(open_restore(), what + ": the window opened")) {
			return false;
		}
		restore_dialog->set_backup(text_of(file));
		restore_edit("warmashRestoreFolder")->setText(text_of(into));
		const bool asked = pump([&]() { return restore_edit("warmashRestorePassword")->isEnabled(); }, 30000);
		if (!check(asked, what + ": a password is asked for: " + field_texts(restore_dialog))) {
			return false;
		}
		restore_edit("warmashRestorePassword")->setText(password);
		const bool enabled = pump([&]() { return restore_button("warmashRestoreStart")->isEnabled(); }, 30000);
		if (!check(enabled, what + ": Restore is enabled: " + field_texts(restore_dialog))) {
			return false;
		}
		restore_button("warmashRestoreStart")->click();
		const bool ended = pump([&]() { return !restore_button("warmashRestoreCancel")->isVisibleTo(restore_dialog); });
		settle(300);
		note(what + ": " + restore_status());
		return check(ended && restore_edit("warmashRestorePassword")->text().isEmpty(), what + ": ended, password field empty");
	};

	if (restore_run(second_backup, restored, wrong_password, "restore, wrong password")) {
		check(field_texts(restore_dialog).contains("The backup password is wrong.") && restore_status().contains("Nothing was written.")
				  && (!fs::exists(restored, ec) || fs::is_empty(restored, ec)),
			  "restore, wrong password: told so, nothing written: " + field_texts(restore_dialog) + " / " + restore_status());
	}
	if (check(open_restore(), "restore of a map file: the window opened")) {
		restore_dialog->set_backup(text_of(target));
		wait_check(
			[&]() {
				return field_texts(restore_dialog).contains("Only a source backup can be restored.")
					&& !restore_edit("warmashRestorePassword")->isEnabled();
			},
			[&]() { return "restore of a map file: refused before a password: " + field_texts(restore_dialog); },
			30000
		);
	}
	if (restore_run(second_backup, restored, backup_password, "restore")) {
		capture("r3", restore_dialog);
		const auto files = snapshot(restored);
		QStringList differences;
		for (const auto& [name, bytes] : staged) {
			const auto found = files.find(name);
			if (found == files.end()) {
				differences << "missing " + qt(name);
			} else if (found->second != bytes) {
				differences << "differs " + qt(name);
			}
		}
		for (const auto& [name, bytes] : files) {
			if (!staged.contains(name)) {
				differences << "extra " + qt(name);
			}
		}
		check(!staged.empty() && differences.isEmpty(), "restore: equal to the staging folder byte for byte: " + differences.join(", "));
		const auto restored_files = std::ranges::count_if(files, [](const auto& entry) { return entry.second != "<folder>"; });
		check(restore_status().contains(QString("Restored %1 files.").arg(restored_files)), "restore: counts the files: " + restore_status());
		no_temp_files("restore");
		if (check(restore_button("warmashRestoreOpenMap")->isVisibleTo(restore_dialog), "restore: Open Restored Map is offered")) {
			restore_button("warmashRestoreOpenMap")->click();
			settle(500);
			check(fs::equivalent(host.map_folder(), restored, ec), "restore: the restored map opens: " + text_of(host.map_folder()));
		}
	}
	delete restore_dialog.data();
	host.load_map(map_folder / L"");
	check(fs::equivalent(host.map_folder(), map_folder, ec), "the sandbox map is open again");

	// --- Failures -------------------------------------------------------------------------------------------------------------------------
	const std::string target_bytes = read_file(target);
	const std::string backup_bytes = read_file(backup);
	const fs::path fresh_target = out / L"Новый 新 🗺.wmmap";
	const fs::path fresh_backup = out / L"Новый 新 🗺.wmbak";

	open_dialog();
	if (ready(fresh_target, fresh_backup, wrong_password, "wrong password")) {
		build("wrong password");
		capture("b11", dialog);
		check(field_texts(dialog).contains("The key password is wrong.") && status_text().contains("Not built. Nothing was written.")
				  && !dialog->findChild<QMessageBox*>("warmashBuildFailure"),
			  "wrong password: " + field_texts(dialog) + " / " + status_text());
		check(!fs::exists(fresh_target, ec) && !fs::exists(fresh_backup, ec), "wrong password: no output");
		check(edit("warmashBuildKeyPassword")->text().isEmpty() && edit("warmashBuildBackupPassword")->text().isEmpty(),
			  "wrong password: password fields emptied");
		no_temp_files("wrong password");
	}

	open_dialog();
	dialog->findChild<QRadioButton*>("warmashBuildReleaseKey")->setChecked(true);
	if (ready(fresh_target, fresh_backup, key_password, "release key")) {
		build("release key");
		const QString text = take_box("b14");
		check(text.contains("This wmprotect has no release engine key yet. Build with the test key."), "release key: " + text);
		check(!fs::exists(fresh_target, ec) && !fs::exists(fresh_backup, ec), "release key: no output");
		no_temp_files("release key");
	}

	struct HeldCase {
		QString name;
		bool with_backup;
		bool hold_backup;
		DWORD share;
	};
	const std::vector<HeldCase> held_cases {
		{ "held target, with backup", true, false, FILE_SHARE_READ | FILE_SHARE_WRITE },
		{ "held target, no backup", false, false, FILE_SHARE_READ | FILE_SHARE_WRITE },
		{ "held backup", true, true, FILE_SHARE_READ | FILE_SHARE_WRITE },
		{ "target open without sharing", true, false, 0 },
	};
	for (const HeldCase& c : held_cases) {
		write_file(target, target_bytes);
		write_file(backup, backup_bytes);
		const auto backup_to = c.with_backup ? std::optional(backup) : std::nullopt;
		std::optional<Held> held;
		if (c.share == 0) {
			// HiveWE cannot read the file, so the window refuses before a build.
			held.emplace(target, c.share);
			check(held->open(), c.name + ": the file is held");
			open_dialog();
			edit("warmashBuildOutput")->setText(text_of(fresh_target));
			edit("warmashBuildOutput")->setText(text_of(target));
			dialog->findChild<QCheckBox*>("warmashBuildBackup")->setChecked(true);
			edit("warmashBuildBackupFile")->setText(text_of(backup));
			type_passwords(key_password);
			wait_check(
				[&]() { return field_texts(dialog).contains("The output file cannot be read. It may be in use"); },
				[&]() { return c.name + ": refused as unreadable, in use: " + field_texts(dialog) + " / " + status_text(); },
				15000
			);
			check(!button("warmashBuildStart")->isEnabled() && !field_texts(dialog).contains("is not a protected"),
				  c.name + ": Build is off, the file is not called someone else's");
			no_temp_files(c.name);
			held.reset();
			check(read_file(target) == target_bytes && read_file(backup) == backup_bytes, c.name + ": map file and backup unchanged");
			continue;
		}
		open_dialog();
		if (!ready(target, backup_to, key_password, c.name)) {
			continue;
		}
		held.emplace(c.hold_backup ? backup : target, c.share);
		check(held->open(), c.name + ": the file is held");
		build(c.name);
		const QString text = take_box(c.hold_backup ? "held-backup" : c.with_backup ? "b13" : "b12");
		held.reset();
		check(read_file(target) == target_bytes, c.name + ": the map file's bytes are unchanged");
		if (c.hold_backup) {
			check(read_file(backup) == backup_bytes, c.name + ": the backup's bytes are unchanged");
			check(text.contains("The map file or the backup file is in use") && text.contains("Nothing was replaced."),
				  c.name + ": the box names the map file or the backup file: " + text);
		} else if (c.with_backup) {
			check(read_file(backup) != backup_bytes && text.contains("The backup was written, but the map file was not replaced"),
				  c.name + ": new backup, told so: " + text);
		} else {
			check(text.contains("The map file is in use") && text.contains("Nothing was replaced."), c.name + ": told so: " + text);
		}
		no_temp_files(c.name);
	}

	// --- Cancel at about half ------------------------------------------------------------------------------------------------------------
	write_file(target, target_bytes);
	write_file(backup, backup_bytes);
	{
		// Bytes that do not compress, so that packing takes some seconds.
		std::mt19937_64 random(7);
		std::vector<std::uint64_t> block(8 * 1024 * 1024 / sizeof(std::uint64_t));
		for (int file = 0; file < 4; ++file) {
			std::ofstream big(map_folder / std::format("big{}.bin", file), std::ios::binary);
			for (int i = 0; i < 8; ++i) {
				std::ranges::generate(block, std::ref(random));
				big.write(reinterpret_cast<const char*>(block.data()), static_cast<std::streamsize>(block.size() * sizeof(std::uint64_t)));
			}
		}
	}
	const auto bar_value = [&]() {
		const auto* bar = dialog->findChild<QProgressBar*>("warmashBuildProgress");
		return bar && bar->maximum() == 100 ? bar->value() : -1;
	};
	for (const bool destroy : { false, true }) {
		const QString what = destroy ? "window destroyed while packing" : "cancel";
		open_dialog();
		if (!ready(target, backup, key_password, what)) {
			continue;
		}
		button("warmashBuildStart")->click();
		const bool half = pump([&]() { return bar_value() >= 45 || !running(); });
		const int at = bar_value();
		check(half && running() && at >= 45 && at < 100, what + QString(": reached %1 % while packing").arg(at));
		note(what + QString(": %1 processes of the packer image while packing").arg(processes_below(run)));
		// So that finding none afterwards means they were removed.
		const auto temporary = std::ranges::count_if(fs::directory_iterator(out), [](const fs::directory_entry& entry) {
			return entry.path().filename().native().contains(L".wmprotect-");
		});
		check(temporary > 0, what + QString(": %1 temporary files of the packer exist while packing").arg(temporary));
		QElapsedTimer timer;
		timer.start();
		if (destroy) {
			delete dialog.data();
		} else {
			button("warmashBuildCancel")->click();
			pump([&]() { return dialog && !running(); });
		}
		const bool gone = pump([&]() { return processes_below(run) == 0; }, 5000);
		check(gone, what + QString(": the packer is gone after %1 ms").arg(timer.elapsed()));
		settle(500);
		if (!destroy) {
			capture("cancelled", dialog);
			check(status_text().contains("The build was cancelled.") && !status_text().contains("left behind"),
				  what + ": " + status_text());
		}
		check(read_file(target) == target_bytes && read_file(backup) == backup_bytes, what + ": map file and backup unchanged");
		no_temp_files(what);
	}
	delete dialog.data();
	for (int file = 0; file < 4; ++file) {
		fs::remove(map_folder / std::format("big{}.bin", file), ec);
	}
	check(snapshot(map_folder) == map_before && !host.unsaved(), "after the failures and cancels: map folder and unsaved state unchanged");

	// --- Hostile and awkward packer paths -------------------------------------------------------------------------------------------------
	const fs::path hostile = root / L"x & echo ^ %PATH% !a! = , ' @ $x";
	const fs::path marker = run / L"bat ran";
	const fs::path batch = hostile / L"wmprotect.bat";
	write_file(batch, "@echo off\r\necho x > \"%~dp0..\\..\\bat ran\"\r\n");
	open_dialog([&](WarMashBuildDialog::Context& context) { context.packer = text_of(batch); });
	wait_check(
		[&]() { return field_texts(dialog).contains("Only a file named wmprotect.exe"); },
		[&]() { return "a .bat in a folder with & in its name: refused: " + field_texts(dialog); },
		15000
	);
	type_passwords(key_password);
	settle(1000);
	check(!button("warmashBuildStart")->isEnabled() && !button("warmashBuildNewKey")->isEnabled(),
		  "a .bat: Build and New Key are off");
	{
		const auto started = wmprotect::start(wmprotect::version_request(batch, std::chrono::seconds(10)), {}, {});
		check(!started && started.error().reason == wmprotect::Refusal::packer, "a .bat: the runner starts nothing");
	}
	delete dialog.data();
	check(!fs::exists(marker, ec), "a .bat: it never ran");

	const fs::path awkward = hostile / L"wmprotect" / L"wmprotect.exe";
	if (check(copy_image(image, awkward.parent_path()), "the packer image copied into a folder with & ^ % ! = , ' @ $ in its name")) {
		const std::atomic<bool> never { false };
		const auto version = wmprotect::check_packer_version(awkward, never);
		check(version && version->usable, "awkward folder: the real packer starts from it: " + (version ? qt(version->text) : QString()));
	}

	// The real packer's launcher starts itself without end from a folder with ';', so only a stand-in that is no program is put there.
	const fs::path semicolon = root / L"a ; b" / L"wmprotect" / L"wmprotect.exe";
	write_file(semicolon, "not a program");
	if (check(fs::is_regular_file(semicolon, ec), "a stand-in wmprotect.exe in a folder with ; in its name")) {
		const std::atomic<bool> never { false };
		const auto version = wmprotect::check_packer_version(semicolon, never);
		check(version && !version->usable && qt(version->text).contains("semicolon"),
			  "semicolon folder: refused: " + (version ? qt(version->text) : QString()));
		const auto started = wmprotect::start(wmprotect::version_request(semicolon, std::chrono::seconds(10)), {}, {});
		check(!started && started.error().reason == wmprotect::Refusal::packer, "semicolon folder: the runner starts nothing");
		open_dialog([&](WarMashBuildDialog::Context& context) { context.packer = text_of(semicolon); });
		wait_check(
			[&]() { return field_texts(dialog).contains("semicolon"); },
			[&]() { return "semicolon folder: the window says why: " + field_texts(dialog); },
			15000
		);
		check(!button("warmashBuildStart")->isEnabled() && processes_below(run) == 0, "semicolon folder: Build is off, nothing runs");
		delete dialog.data();
	}

	// More than 260 characters.
	const fs::path long_folder = run / L"long" / std::wstring(100, L'a') / std::wstring(100, L'b') / std::wstring(60, L'c') / L"wmprotect";
	const fs::path long_packer = long_folder / L"wmprotect.exe";
	if (check(copy_image(image, long_folder), "the packer image copied to a long path")) {
		note(QString("long packer path: %1 characters").arg(long_packer.native().size()));
		const std::atomic<bool> never { false };
		const auto version = wmprotect::check_packer_version(long_packer, never);
		const QString said = version ? qt(version->text) : QString();
		note("long packer path: " + said);
		open_dialog([&](WarMashBuildDialog::Context& context) { context.packer = text_of(long_packer); });
		pump([&]() { return !status_text().contains("Checking...") && !status_text().isEmpty(); }, 30000);
		settle(1000);
		capture("long", dialog);
		note("long packer path, window: " + field_texts(dialog) + " / " + status_text());
		if (version && version->usable) {
			if (ready(fresh_target, fresh_backup, key_password, "long packer path")) {
				build("long packer path");
				check(status_text().contains("Protected map built."), "long packer path: works: " + status_text());
				take_box("long-failure");
				fs::remove(fresh_target, ec);
				fs::remove(fresh_backup, ec);
			}
		} else {
			// A clear refusal says that the path is the reason.
			check(said.contains("too long"), "long packer path: refused clearly: " + said);
			type_passwords(key_password);
			settle(500);
			check(!button("warmashBuildStart")->isEnabled(), "long packer path: Build is off");
		}
		delete dialog.data();
		no_temp_files("long packer path");
	}
	watcher.stop();
	for (const QString& box : save_boxes) {
		note("box during the run: " + box);
	}

	// --- No password anywhere --------------------------------------------------------------------------------------------------------------
	QSettings().sync();
	std::string wide;
	for (const char c : sentinel) {
		wide += c;
		wide += '\0';
	}
	std::size_t scanned = 0;
	QStringList holding;
	QStringList unread;
	const auto scan_file = [&](const fs::path& path) {
		std::ifstream in(path, std::ios::binary);
		if (!in) {
			unread << qt(path.filename().native());
			return;
		}
		const std::string bytes { std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>() };
		++scanned;
		if (bytes.contains(sentinel) || bytes.contains(wide)) {
			holding << qt(path.native());
		}
	};
	const auto scan_tree = [&](const fs::path& folder) {
		const std::size_t before = scanned;
		std::error_code error;
		for (fs::recursive_directory_iterator entry(long_form(folder), error), end; !error && entry != end; entry.increment(error)) {
			if (entry->is_regular_file()) {
				scan_file(entry->path());
			}
		}
		if (error) {
			unread << qt(folder.native());
		}
		return scanned - before;
	};
	const std::size_t in_run = scan_tree(run);
	const std::size_t in_settings = scan_tree(sandbox / L"settings");
	// No backup is made when no step saved over a map.
	const std::size_t in_backups = fs::exists(sandbox / L"backups", ec) ? scan_tree(sandbox / L"backups") : 0;
	// The log, which has every line so far.
	if (!capture_base.isEmpty()) {
		scan_file(fs::path(capture_base.toStdWString()));
	}
	check(unread.isEmpty() && in_run > 50 && in_settings > 0 && holding.isEmpty(),
		  QString("no password in %1 files (run %2, settings %3, backups %4, log %5): %6 %7")
			  .arg(scanned)
			  .arg(in_run)
			  .arg(in_settings)
			  .arg(in_backups)
			  .arg(capture_base.isEmpty() ? 0 : 1)
			  .arg(holding.join(", "), unread.join(", ")));
	fs::remove_all(long_form(run / L"long"), ec);
}
