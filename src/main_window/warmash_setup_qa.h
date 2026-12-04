#pragma once

#include <QString>

#include <filesystem>
#include <functional>

class QWidget;

/// The setup part of --qa-warmash-build-check: the wmprotect row of Settings > Testing, and in the build window the packer's version,
/// "Create Project Id", "New Key..." and the key fingerprint, driven in-process with copies of the fake packer. Needs --qa-offscreen and
/// QSettings that already live inside `root` (a temporary folder); it clears them. Reads and writes only inside `root`, apart from the
/// captures beside `capture_base` (none when empty).
void qa_warmash_setup_checks(
	QWidget* window, const std::filesystem::path& root, const std::filesystem::path& stub_exe, const QString& capture_base,
	const std::function<bool(bool, const QString&)>& check
);
