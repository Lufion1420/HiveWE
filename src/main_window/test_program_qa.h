#pragma once

#include <QString>
#include <QStringList>

#include <filesystem>
#include <functional>

class HiveWE;

/// The "Another program" part of --qa-test-map-check: Settings, Testing, Set Up WarMash, the launch and its failure windows, and the run
/// of a VS Code project, driven in-process. Needs --qa-offscreen, an open map saved in `map_folder` and QSettings that already live inside
/// `root` (a temporary folder). The only programs it starts are copies of HiveWE as stand-ins ("--qa-test-stub", and one named node.exe).
/// With --qa-script-out it also writes captures of the project boxes in all four themes into a "captures" folder beside that file.
/// `test_warcraft` runs Test Map with the sandbox's stand-in game folder and returns the game commands, empty when a modal dialog opened.
void qa_test_program_checks(
	HiveWE& window, const std::filesystem::path& root, const std::filesystem::path& map_folder,
	const std::function<bool(bool, const QString&)>& check, const std::function<void(const std::filesystem::path&)>& open_map,
	const std::function<QStringList()>& test_warcraft
);
