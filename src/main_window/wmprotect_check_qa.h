#pragma once

#include <QString>

#include <filesystem>
#include <functional>

#include "menus/warmash_build_dialog.h"
#include "menus/warmash_restore_dialog.h"

class QWidget;

/// What the check needs of the main window.
struct WmProtectQaHost {
	QWidget* window = nullptr;
	std::function<WarMashBuildDialog::Context()> build_context;
	/// File, Restore Source Backup: opens (or raises) the window.
	std::function<WarMashRestoreDialog*()> open_restore;
	std::function<void(const std::filesystem::path& folder)> load_map;
	/// The folder of the loaded map, empty when none is loaded.
	std::function<std::filesystem::path()> map_folder;
	std::function<bool()> unsaved;
	/// Open Map (MPQ) with a picked file. Returns the refusal text, empty when it was not refused.
	std::function<QString(const std::filesystem::path& file, const std::filesystem::path& unpack_into)> open_mpq;
};

/// --qa-wmprotect-check <sandbox>: builds, inspects, restores, fails and cancels with the REAL packer. `sandbox\packer` must hold a copy of
/// the packaged wmprotect image (never the WarMash tree itself); everything is written below `sandbox\run`, which must not exist yet. The
/// developer key is made by that packer with a test password, and every file below `run` is searched for the passwords at the end.
/// `check(passed, text)` records one PASS or FAIL line; `note(text)` one INFO line. The caller has set up sandbox settings and a silent,
/// offscreen application.
void qa_wmprotect_checks(
	const WmProtectQaHost& host, const std::filesystem::path& sandbox, const QString& capture_base,
	const std::function<bool(bool, const QString&)>& check, const std::function<void(const QString&)>& note
);
