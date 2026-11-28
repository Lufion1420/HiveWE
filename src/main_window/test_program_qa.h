#pragma once

#include <QString>

#include <filesystem>
#include <functional>

class HiveWE;

/// The "Another program" part of --qa-test-map-check: Settings, Testing, Set Up WarMash, the launch and its failure windows, driven
/// in-process. Needs --qa-offscreen, an open map saved in `map_folder` and QSettings that already live inside `root` (a temporary folder).
/// The only program it starts is a copy of HiveWE in "--qa-test-stub" mode.
void qa_test_program_checks(
	HiveWE& window, const std::filesystem::path& root, const std::filesystem::path& map_folder,
	const std::function<bool(bool, const QString&)>& check, const std::function<void(const std::filesystem::path&)>& open_map
);
