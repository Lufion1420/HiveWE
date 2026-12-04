#include "warmash_setup_qa.h"

#include <QApplication>
#include <QDialogButtonBox>
#include <QDir>
#include <QElapsedTimer>
#include <QLabel>
#include <QLineEdit>
#include <QPointer>
#include <QPushButton>
#include <QRadioButton>
#include <QSettings>

#include "main_window/theme.h"
#include "menus/settings_editor.h"
#include "menus/test_launch_dialogs.h"
#include "menus/warmash_build_dialog.h"
#include "menus/wmprotect_setup_ui.h"

import std;
import TestLaunch;

namespace fs = std::filesystem;

namespace {
QString text_of(const fs::path& path) {
	return QDir::toNativeSeparators(QString::fromStdWString(path.wstring()));
}

std::string utf8(const fs::path& path) {
	const std::u8string text = path.u8string();
	return std::string(text.begin(), text.end());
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

bool pump(const std::function<bool()>& done, const int milliseconds = 20000) {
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
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}
}

/// A copy of the fake packer named wmprotect.exe that runs one script per command.
struct Stub {
	fs::path exe;

	void make(const fs::path& folder, const fs::path& source, const std::string& version) {
		std::error_code error;
		fs::create_directories(folder, error);
		exe = (folder / L"wmprotect.exe").make_preferred();
		fs::copy_file(source, exe, error);
		write_file(side(L".commands"), "");
		script(L"--version", { "out=" + version, "exit=0" });
	}
	void script(const std::wstring& command, const std::vector<std::string>& lines) const {
		std::string text;
		for (const std::string& line : lines) {
			text += line + "\n";
		}
		write_file(side(L".script." + command), text);
	}
	fs::path side(const std::wstring& suffix) const {
		return fs::path(exe.native() + suffix);
	}
	std::size_t starts(const std::wstring& command) const {
		const std::string lines = read_file(side(L".started." + command));
		return static_cast<std::size_t>(std::ranges::count(lines, '\n'));
	}
};

/// The message of the state line `name`, empty while it shows nothing.
QString state_of(const QWidget* window, const char* name) {
	const auto* line = dynamic_cast<FieldState*>(window->findChild<QWidget*>(name));
	return line && line->kind() != FieldState::Kind::none ? line->message() : QString();
}

/// Every state line and status line of the window.
QString all_text(const QWidget* window) {
	QStringList texts;
	for (const QLabel* label : window->findChildren<QLabel*>()) {
		if (!label->text().isEmpty()) {
			texts << (label->toolTip().isEmpty() ? label->text() : label->toolTip());
		}
	}
	return texts.join(" | ");
}
}

void qa_warmash_setup_checks(
	QWidget* window, const fs::path& root, const fs::path& stub_exe, const QString& capture_base,
	const std::function<bool(bool, const QString&)>& check
) {
	const auto capture = [&](const QString& name, QWidget* widget) {
		if (!capture_base.isEmpty() && widget) {
			widget->grab().save(capture_base + "." + name + ".png");
		}
	};
	const QString key_password = "SENTINEL-newkey-пароль \"x\"";
	const std::string fingerprint = "ABCD-EFGH-IJKL-MNOP-QRST-UVWX-YZ23-4567";
	const std::string id = "3f2a9c1e5b7d4a0f8e6c2b1a9d7f5e3c";
	const std::string version_one = R"({"packerVersion":"0.0.0","interface":1})";
	const QString usable = "wmprotect 0.0.0, interface 1";
	const QString newer = "This wmprotect is newer than HiveWE supports (interface 2).";

	// --- A stand-in WarMash folder and Java, never the real ones ------------------------------------------------------------------------
	const fs::path base = (root / L"setup Тест 🧪 & x").make_preferred();
	const fs::path java = base / L"java" / L"bin" / L"javaw.exe";
	const fs::path warmash = base / L"WarMash";
	write_file(java, "x");
	write_file(base / L"java" / L"release", "JAVA_VERSION=\"21.0.1\"\n");
	write_file(warmash / L"desktop" / L"build" / L"install" / L"warsmash" / L"lib" / L"a.jar", "x");
	Stub good;
	good.make(warmash / L"wmprotect" / L"build" / L"jpackage" / L"wmprotect", stub_exe, version_one);
	Stub too_new;
	too_new.make(base / L"new", stub_exe, R"({"packerVersion":"2.0.0","interface":2})");
	Stub garbage;
	garbage.make(base / L"garbage", stub_exe, "hello");
	good.script(L"fingerprint", { "out=" + fingerprint, "exit=0" });
	const fs::path marker = base / L"bat ran";
	const fs::path batch = base / L"bat" / L"wmprotect.bat";
	write_file(batch, "@echo off\r\necho x > \"" + utf8(marker) + "\"\r\n");

	const auto set_up_warmash_settings = [&]() {
		QSettings settings;
		settings.setValue(test_launch::setting::program, text_of(java));
		settings.setValue(
			test_launch::setting::arguments, "-cp\n" + text_of(warmash / L"desktop" / L"build" / L"install" / L"warsmash" / L"lib") + "\\*"
		);
	};
	QSettings().clear();
	// "OK" in Settings applies the saved theme: the run's own, so that the captures keep it.
	QSettings().setValue("theme", theme::current());
	set_up_warmash_settings();
	QString answer;
	test_launch::qa_picker = [&](const QString&, const QString&) { return answer; };

	// --- Settings > Testing -------------------------------------------------------------------------------------------------------------
	{
		QPointer<SettingsEditor> settings = new SettingsEditor(window);
		settings->show_testing_tab();
		auto* field = settings->findChild<QLineEdit*>("wmprotectPath");
		check(pump([&]() { return state_of(settings, "wmprotectState") == usable; }) && field->text() == text_of(good.exe),
			  "settings: the packer is found in the WarMash folder and answers: " + state_of(settings, "wmprotectState"));
		capture("s1a", settings);
		// The taller choice: the row stays below it and the window still fits a 720 px high screen.
		auto* another = settings->findChild<QRadioButton*>("testWithProgram");
		another->setChecked(true);
		pump([]() { return false; }, 200);
		check(field->isVisibleTo(settings) && settings->height() <= 680,
			  QString("settings: with Another program the row stays and the window is %1 px high").arg(settings->height()));
		capture("s1a-program", settings);
		settings->findChild<QRadioButton*>("testWithWarcraft")->setChecked(true);
		check(QSettings().value(wmprotect_setting::packer).toString().isEmpty(), "settings: nothing is saved before OK");
		settings->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
		check(QSettings().value(wmprotect_setting::packer).toString() == text_of(good.exe), "settings: OK saves the packer");
		delete settings.data();
	}
	{
		QPointer<SettingsEditor> settings = new SettingsEditor(window);
		settings->show_testing_tab();
		const auto choose = [&](const fs::path& path, const QString& expected, const QString& what) {
			answer = text_of(path);
			settings->findChild<QPushButton*>("wmprotectBrowse")->click();
			check(pump([&]() { return state_of(settings, "wmprotectState") == expected; }),
				  what + ": " + state_of(settings, "wmprotectState"));
		};
		choose(too_new.exe, newer, "settings: interface 2 is refused");
		choose(garbage.exe, "This file is not wmprotect.", "settings: a program that answers nonsense is refused");
		choose(batch, "Only a file named wmprotect.exe on a drive letter can be used as wmprotect.", "settings: a batch file is refused");
		check(!fs::exists(marker), "settings: the batch file never ran");
		settings->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Cancel)->click();
		check(QSettings().value(wmprotect_setting::packer).toString() == text_of(good.exe), "settings: Cancel keeps the saved packer");
		delete settings.data();
	}
	{
		QSettings().remove(wmprotect_setting::packer);
		QSettings().remove(test_launch::setting::program);
		QPointer<SettingsEditor> settings = new SettingsEditor(window);
		settings->show_testing_tab();
		check(pump([&]() { return state_of(settings, "wmprotectState").startsWith("wmprotect not found."); }),
			  "settings: no packer: " + state_of(settings, "wmprotectState"));
		capture("s1b", settings);
		delete settings.data();
		set_up_warmash_settings();
	}

	// --- The build window ----------------------------------------------------------------------------------------------------------------
	const fs::path map_folder = base / L"maps" / L"Карта.w3x";
	const fs::path project = base / L"maps" / L"Карта.w3x.wmproject.json";
	const fs::path project_source = base / L"project source";
	write_file(map_folder / L"war3map.w3i", "x");
	write_file(project_source, "{\"format\":\"wmproject\",\"version\":1,\"projectId\":\"" + id + "\",\"kind\":\"map\"}");

	QPointer<WarMashBuildDialog> dialog;
	const auto open_dialog = [&]() {
		if (dialog) {
			delete dialog.data();
		}
		WarMashBuildDialog::Context context;
		context.map_folder = text_of(map_folder);
		context.map_name = "Карта.w3x";
		context.shown_folder = context.map_folder;
		context.startup_map = text_of(base / L"startup");
		context.temp_root = text_of(base / L"temp");
		context.packer = QSettings().value(wmprotect_setting::packer).toString();
		context.key_file = QSettings().value(wmprotect_setting::developer_key).toString();
		context.save = [](const QString&) { return QString("not in this check"); };
		dialog = new WarMashBuildDialog(window);
		dialog->open_map(std::move(context));
		dialog->show();
	};
	const auto button = [&](const char* name) { return dialog->findChild<QPushButton*>(name); };
	const auto edit = [&](const char* name) { return dialog->findChild<QLineEdit*>(name); };
	const auto shows = [&](const QString& text) { return pump([&]() { return all_text(dialog).contains(text); }); };

	open_dialog();
	check(shows(usable) && edit("warmashBuildPacker")->text() == text_of(good.exe),
		  "build window: an empty packer is found in the WarMash folder: " + all_text(dialog));
	check(shows("No project id yet.") && button("warmashBuildCreateProjectId")->isEnabled(), "build window: no project id yet");

	good.script(L"project-init", { "err=error output_failed: x", "exit=4" });
	button("warmashBuildCreateProjectId")->click();
	check(shows("wmprotect could not write the output.") && !fs::exists(project), "project id: a failure is shown: " + all_text(dialog));
	check(pump([&]() { return button("warmashBuildCreateProjectId")->isEnabled(); }), "project id: the button works again");
	good.script(L"project-init", { "copy=" + utf8(project_source) + "|" + utf8(project), "exit=0" });
	button("warmashBuildCreateProjectId")->click();
	check(shows("Project id " + QString::fromStdString(id)) && !button("warmashBuildCreateProjectId")->isVisibleTo(dialog),
		  "project id: created and read back: " + all_text(dialog));
	check(good.starts(L"project-init") == 2, "project id: the packer was run twice");

	// wmprotect Browse and the newer-interface state (B3b).
	answer = text_of(too_new.exe);
	button("warmashBuildPackerBrowse")->click();
	check(shows(newer) && shows("Choose an older wmprotect.exe, or update HiveWE.") && !button("warmashBuildStart")->isEnabled()
			  && !button("warmashBuildNewKey")->isEnabled(),
		  "build window: interface 2: " + all_text(dialog));
	check(QSettings().value(wmprotect_setting::packer).toString() == answer, "build window: Browse saves the packer");
	capture("b3b", dialog);
	answer = text_of(good.exe);
	button("warmashBuildPackerBrowse")->click();
	check(shows(usable) && pump([&]() { return button("warmashBuildNewKey")->isEnabled(); }), "build window: the good packer again");

	// --- New Key ------------------------------------------------------------------------------------------------------------------------
	const fs::path key_file = base / L"keys 🗝" / L"WarMash Keys" / L"dev Ключ.wmdevkey";
	const fs::path key_source = base / L"key source";
	write_file(key_source, "key");
	QPointer<NewDevKeyDialog> new_key;
	const auto open_new_key = [&]() {
		button("warmashBuildNewKey")->click();
		const QList<QDialog*> found = dialog->findChildren<QDialog*>("warmashNewKey");
		new_key = found.isEmpty() ? nullptr : dynamic_cast<NewDevKeyDialog*>(found.last());
		return new_key && new_key->isVisible() && new_key->windowModality() == Qt::WindowModal;
	};
	if (!check(open_new_key(), "New Key opens a window-modal dialog")) {
		test_launch::qa_picker = nullptr;
		return;
	}
	const auto field = [&](const char* name) { return new_key->findChild<QLineEdit*>(name); };
	const auto press = [&](const char* name) { return new_key->findChild<QPushButton*>(name); };
	const auto fill = [&](const fs::path& path, const QString& name, const QString& first, const QString& second) {
		field("warmashNewKeyFile")->setText(text_of(path));
		field("warmashNewKeyName")->setText(name);
		field("warmashNewKeyPassword")->setText(first);
		field("warmashNewKeyRepeat")->setText(second);
	};
	check(field("warmashNewKeyFile")->text().endsWith("\\WarMash Keys\\developer.wmdevkey") && !press("warmashNewKeyCreate")->isEnabled(),
		  "New Key: the suggested path, Create off while the passwords are empty");
	answer = text_of(key_file);
	press("warmashNewKeyBrowse")->click();
	check(field("warmashNewKeyFile")->text() == answer, "New Key: Browse sets the path");
	fill(key_file, "Lufion", key_password, key_password);
	capture("k1", new_key);
	check(press("warmashNewKeyCreate")->isEnabled(), "New Key: a valid form enables Create");
	fill(key_file, QString(33, QChar(0xE4)), key_password, key_password);
	check(!press("warmashNewKeyCreate")->isEnabled() && state_of(new_key, "warmashNewKeyNameState") == "The name is longer than 64 bytes.",
		  "New Key: a name over 64 bytes is refused");
	fill(key_file, QString("a") + QChar(0x202E), key_password, key_password);
	check(!press("warmashNewKeyCreate")->isEnabled() && !state_of(new_key, "warmashNewKeyNameState").isEmpty(),
		  "New Key: a bidirectional control in the name is refused");
	fill(key_file, "Lufion", key_password, "other");
	check(!press("warmashNewKeyCreate")->isEnabled()
			  && state_of(new_key, "warmashNewKeyPasswordState") == "The passwords are not the same.",
		  "New Key: different passwords are caught");
	fill(base / L"key.txt", "Lufion", key_password, key_password);
	check(!press("warmashNewKeyCreate")->isEnabled(), "New Key: only a .wmdevkey name");
	check(good.starts(L"keygen") == 0, "New Key: nothing was started so far");

	fill(map_folder / L"dev.wmdevkey", "Lufion", key_password, key_password);
	press("warmashNewKeyCreate")->click();
	check(shows("The key file cannot be inside the map folder.") && good.starts(L"keygen") == 0,
		  "New Key: a path inside the map folder is refused before keygen");
	check(field("warmashNewKeyPassword")->text().isEmpty() && field("warmashNewKeyRepeat")->text().isEmpty(),
		  "New Key: the passwords are emptied");

	good.script(L"keygen", { "stdin", "copy=" + utf8(key_source) + "|" + utf8(key_file), "exit=6" });
	fill(key_file, "Lufion", key_password, key_password);
	press("warmashNewKeyCreate")->click();
	check(pump([&]() { return all_text(new_key).contains("A file now exists at that path."); }),
		  "New Key: a failure that left a file says so: " + all_text(new_key));
	check(field("warmashNewKeyPassword")->text().isEmpty() && !all_text(new_key).contains("SENTINEL"),
		  "New Key: no password left or shown after a failure");
	capture("k-failed", new_key);
	std::error_code ec;
	fs::remove(key_file, ec);

	const fs::path started = base / L"keygen started";
	const fs::path go = base / L"keygen go";
	const fs::path finished = base / L"keygen finished";
	const std::vector<std::string> slow_keygen {
		"mark=" + utf8(started), "waitfile=" + utf8(go), "stdin", "copy=" + utf8(key_source) + "|" + utf8(key_file),
		"mark=" + utf8(finished), "out=" + fingerprint, "exit=0"
	};
	good.script(L"keygen", slow_keygen);
	fill(key_file, "Lufion \"x\"", key_password, key_password);
	press("warmashNewKeyCreate")->click();
	check(pump([&]() { return fs::exists(started); }), "New Key: keygen runs");
	new_key->reject();
	new_key->close();
	QApplication::processEvents();
	check(new_key && new_key->isVisible() && !press("warmashNewKeyCancel")->isEnabled() && !press("warmashNewKeyCreate")->isEnabled(),
		  "New Key: the window cannot be closed while keygen runs");
	write_file(go, "x");
	check(pump([&]() { return new_key && press("warmashNewKeyClose")->isVisibleTo(new_key); }), "New Key: done");
	capture("k2", new_key);
	check(new_key->findChild<QLabel*>("warmashNewKeyFingerprint")->text() == QString::fromStdString(fingerprint),
		  "New Key: the fingerprint is shown");
	const std::string received = read_file(good.side(L".stdin"));
	const std::string password_line = key_password.toStdString() + "\n";
	check(received.starts_with("[\"keygen\",\"--out\",") && received.ends_with("\n" + password_line + password_line),
		  "New Key: the packer got the arguments and the password twice");
	check(edit("warmashBuildKey")->text() == text_of(key_file)
			  && QSettings().value(wmprotect_setting::developer_key).toString() == text_of(key_file),
		  "New Key: the build window uses the new key and it is remembered");
	press("warmashNewKeyClose")->click();
	check(pump([&]() { return !new_key; }), "New Key: Close destroys the dialog");
	check(shows("Fingerprint " + QString::fromStdString(fingerprint)) && shows("Type the passwords to build."),
		  "build window: the ok lines: " + all_text(dialog));
	capture("setup-ok", dialog);

	// A file that is no developer key.
	const fs::path other_key = base / L"other.wmdevkey";
	write_file(other_key, "not a key");
	good.script(L"fingerprint", { "err=error bad_key_file: x", "exit=3" });
	answer = text_of(other_key);
	button("warmashBuildKeyBrowse")->click();
	check(shows("The developer key file is missing, damaged or not a developer key.") && !button("warmashBuildStart")->isEnabled()
			  && QSettings().value(wmprotect_setting::developer_key).toString() == answer,
		  "build window: a bad key file is marked; Browse remembers the path: " + all_text(dialog));

	// The window goes while keygen runs (a map change): the packer finishes all the same.
	fs::remove(key_file, ec);
	for (const fs::path& path : { started, go, finished }) {
		fs::remove(path, ec);
	}
	if (check(open_new_key(), "New Key opens again")) {
		fill(key_file, "", key_password, key_password);
		press("warmashNewKeyCreate")->click();
		check(pump([&]() { return fs::exists(started); }), "destroyed while keygen runs: it started");
		delete dialog.data();
		write_file(go, "x");
		check(pump([&]() { return fs::exists(finished); }), "destroyed while keygen runs: keygen was not ended");
		pump([]() { return false; }, 300);
	}

	// --- Only paths are stored ------------------------------------------------------------------------------------------------------------
	QSettings settings;
	settings.sync();
	QStringList warmash_keys;
	bool password_stored = false;
	for (const QString& key : settings.allKeys()) {
		if (key.startsWith("WarMash/")) {
			warmash_keys << key;
		}
		password_stored = password_stored || settings.value(key).toString().contains("SENTINEL");
	}
	warmash_keys.sort();
	check(warmash_keys == QStringList { wmprotect_setting::developer_key, wmprotect_setting::packer },
		  "the settings hold two WarMash paths: " + warmash_keys.join(", "));
	check(!password_stored && !read_file(fs::path(settings.fileName().toStdWString())).contains("SENTINEL"),
		  "no password is in the settings");

	test_launch::qa_picker = nullptr;
}
