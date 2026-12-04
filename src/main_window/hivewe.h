#pragma once

#include <filesystem>

namespace fs = std::filesystem;

#include <QMainWindow>
#include <QFileDialog>
#include <QSettings>
#include <QObject>
#include <QTimer>
#include <QElapsedTimer>
#include <QGridLayout>
#include <QLabel>
#include <QMenu>
#include <QPainter>
#include <QKeyEvent>
#include <QStackedWidget>
#include <QToolButton>
#include <QToolBar>
#include <QAction>
#include <QMenu>
#include <vector>
#include <utility>
#include <QString>
#include <memory>

class QAccessibleEvent;
class QMessageBox;

#include "global_search.h"
#include "warmash_build_dialog.h"
#include "warmash_restore_dialog.h"

import QRibbon;
import WindowHandler;
import <glm/glm.hpp>;
import <glm/gtc/matrix_transform.hpp>;
import <glm/gtc/quaternion.hpp>;
import "palette.h";
import "minimap.h";

namespace Ui {
class HiveWEClass;
}

namespace mdx {
class MDX;
}

class TerrainPalette;
class PathingPalette;
class DoodadPalette;
class UnitPalette;
class RegionPalette;
class SelectionPropertiesPanel;
class ModelEditorGLWidget;

class HiveWE : public QMainWindow {
	Q_OBJECT

public:
	explicit HiveWE(QWidget* parent = nullptr);
	~HiveWE();

	/// Set by --qa-offscreen before the window exists: show it outside all monitors, never activate it, never save its position.
	static inline bool qa_offscreen = false;
	/// Set by --window-size: size of the --qa-offscreen window.
	static inline QSize qa_window_size = QSize(1600, 1000);
	/// Set by --palette: the palette (terrain, doodads, units, pathing, regions) opened after the map has loaded, through the mode button's slot.
	static inline QString qa_palette;
	/// Set by --qa-select-first: with --palette units or doodads, select the first unit or doodad of the map.
	static inline bool qa_select_first = false;
	/// Set by --qa-show-pathing (needs --qa-offscreen): turn the pathing overlay on after the map has loaded, as the ribbon toggle (Ctrl+P) does.
	static inline bool qa_show_pathing = false;
	void open_qa_palette();
	/// Set by --qa-open-dialog (needs --qa-offscreen): the dialog or tool window opened after the map has loaded, so it can be captured without clicks.
	static inline QString qa_open_dialog;
	/// Set by --qa-dialog-tab: tab index selected in the first tab widget of the --qa-open-dialog window.
	static inline int qa_dialog_tab = -1;
	/// Set by --qa-model-editor-script (needs --qa-offscreen and --qa-open-dialog model-editor): steps run against the Model Editor, see ModelEditor::run_qa_script.
	static inline QString qa_model_editor_script;
	/// Set by --qa-script-out: the file that receives the result lines of that script.
	static inline QString qa_script_out;
	/// Set by --qa-model: the model the model-editor hook opens (default units/human/footman/footman.mdx).
	static inline QString qa_model = "units/human/footman/footman.mdx";
	/// Set by the model-editor script step editor-map-change: load_map leaves the user's recent-maps list alone.
	static inline bool qa_skip_recent_maps = false;
	/// Set by --qa-object <category>:<id>: the object the object-editor hook selects (default unit:hfoo). With --qa-script-out the hook
	/// writes the field rows the details panel shows to that file and quits.
	static inline QString qa_object = "unit:hfoo";
	/// Opens qa_open_dialog with sample data. Never saves: nothing here accepts a dialog.
	void open_qa_dialog();
	/// Set by --qa-change-tileset <out folder> (needs --qa-offscreen, --qa-tile-texture and --qa-script-out): runs Change Tileset on the loaded
	/// map without clicks, saves to the out folder, reloads it and writes PASS/FAIL lines to qa_script_out. Exit code 0 only when all pass.
	static inline QString qa_change_tileset;
	/// Set by --qa-tile-texture: the BLP or TGA imported as a custom tile texture by that hook.
	static inline QString qa_tile_texture;
	void run_qa_change_tileset();
	/// Set by --qa-tileset-clipboard-check (needs --qa-offscreen, --palette terrain and --qa-tile-texture; --qa-script-out <file> optional): fills the undo history
	/// and the terrain clipboard, runs Change Tileset with a tile removed (both must be dropped), then with only a texture replaced (both kept, map counts as
	/// changed). Never saves; the texture goes into a temporary folder and nothing is written to the map folder. The loaded map's tileset changes in memory, hence --qa-offscreen. Exit code 0 only when all pass.
	static inline bool qa_tileset_clipboard_check = false;
	void run_qa_tileset_clipboard_check();
	/// Set by --qa-doodad-undo-check (needs --qa-offscreen and --palette doodads; --qa-script-out <file> optional): adds three doodads in memory, then
	/// checks delete, undo, redo, undo and cut with undo through DoodadBrush and writes PASS/FAIL lines. Never saves. Exit code 0 only when all pass.
	static inline bool qa_doodad_undo_check = false;
	void run_qa_doodad_undo_check();
	/// Set by --qa-heightmap-check (needs --qa-offscreen; --qa-script-out <file> optional): runs the heightmap import behind the file dialog on images
	/// it writes into a temporary folder and compares the terrain heights. Never saves. Writes PASS/FAIL lines. Exit code 0 only when all pass.
	static inline bool qa_heightmap_check = false;
	void run_qa_heightmap_check();
	/// Set by --qa-merge-export-check <out folder> (needs --qa-offscreen; --qa-merge-map <map folder> and --qa-script-out <file> optional): copies the
	/// map (default data/test map) into the out folder, loads the copy, selects two doodads of one model and one of another and runs the Doodad palette's
	/// Merge Selection export (DoodadPalette::export_merged_selection) into the out folder, re-reads the .mdx and compares it with the source models.
	/// Also checks that an unwritable target gives an error, not a throw. Writes only into the out folder. Exit code 0 only when all pass.
	static inline QString qa_merge_export_check;
	static inline QString qa_merge_map;
	void run_qa_merge_export_check();
	/// Set by --qa-refusal-checks (needs --qa-offscreen; --qa-script-out <file> optional): works on sandbox copies of data/test map. Checks that a placed
	/// unit with a 5-byte id is refused by Save, Save As, Test Map and Export MPQ without writing a file, and that undo still works after Open refused
	/// a damaged map, and that a map whose Map::load throws (a custom unit on an unknown base id) gives one message and leaves a blank map open.
	/// Writes PASS/FAIL lines. Exit code 0 only when all pass.
	static inline bool qa_refusal_checks = false;
	void run_qa_refusal_checks();
	/// Set by --qa-object-new-check (needs --qa-offscreen; --qa-script-out <file> optional): opens the Object Editor's real Add dialog for units without
	/// clicks and checks that a typed non-ASCII id (hfo+o-umlaut) keeps OK disabled and that a double-click on a base unit then creates nothing, with positive
	/// controls. Adds one custom unit in memory, never saves. Writes PASS/FAIL lines. Exit code 0 only when all pass.
	static inline bool qa_object_new_check = false;
	void run_qa_object_new_check();
	/// Set by --qa-region-palette-check (needs --qa-offscreen and --palette regions; --qa-script-out <file> optional): checks that the open Regions
	/// palette lists exactly the regions of the loaded startup map (data/test map in the working directory), by count and name. Never saves.
	/// Writes PASS/FAIL lines. Exit code 0 only when all pass.
	static inline bool qa_region_palette_check = false;
	void run_qa_region_palette_check();
	/// Set by --qa-unsaved-check (needs --qa-offscreen; --qa-script-out <file> optional): works on a sandbox copy of data/test map. Opens and closes
	/// the editor windows (no prompt may follow), edits through them (the map must count as unsaved until saved) and checks the Save/Discard/Cancel
	/// answers. Writes PASS/FAIL lines. Exit code 0 only when all pass.
	static inline bool qa_unsaved_check = false;
	void run_qa_unsaved_check();
	/// Set by --qa-kept-script-check (needs --qa-offscreen; --qa-script-out <file> optional): works on sandbox copies of data/test map without
	/// war3map.wtg. Checks the notice on open and the Script Not Updated warning (real dialogs, clicked in-process), that trigger editing is off,
	/// and that Save, Save As, Export MPQ's folder and the Map Protector save keep the script byte for byte and write no trigger files.
	/// Writes PASS/FAIL lines. Exit code 0 only when all pass.
	static inline bool qa_kept_script_check = false;
	void run_qa_kept_script_check();
	/// Set by --qa-asset-delete-check (needs --qa-offscreen; --qa-script-out <file> optional): works on a sandbox copy of data/test map with
	/// non-ASCII names. Drives the Asset Manager's delete button and its real dialogs in-process and checks what leaves the disk. Writes
	/// PASS/FAIL lines. Exit code 0 only when all pass.
	static inline bool qa_asset_delete_check = false;
	void run_qa_asset_delete_check();
	/// Set by --qa-save-safety-check (needs --qa-offscreen; --qa-script-out <file> optional): on sandbox copies of data/test map, checks the
	/// backup made before Save, a failed backup (dialog once, save still done), the Save As refusals and the state after a Save As that fails
	/// midway, through save_current_map and save_current_map_as. Writes PASS/FAIL lines. Exit code 0 only when all pass.
	static inline bool qa_save_safety_check = false;
	void run_qa_save_safety_check();
	/// Set by --qa-export-mpq-check (needs --qa-offscreen; --qa-script-out <file> optional): on a sandbox copy of data/test map, runs Export MPQ
	/// with the file picker answered by qa_export_mpq_file and clicks its real result dialogs in-process: success, a replaced archive, a script
	/// that did not compile (warning, with and without a previous script), failures (held target, held source file) and refusals (inside the
	/// map folder, a folder, a path too long). Writes PASS/FAIL lines. Exit code 0 only when all pass.
	static inline bool qa_export_mpq_check = false;
	void run_qa_export_mpq_check();
	/// Set by --qa-protected-open-check (needs --qa-offscreen; --qa-script-out <file> optional): on sandbox copies of data/test map, checks that
	/// Open Map (MPQ) and Map Protector refuse protected WarMash files without touching the open map or writing a file, that damaged files
	/// still get the archive error, and that a plain archive still opens and packs. Writes PASS/FAIL lines. Exit code 0 only when all pass.
	static inline bool qa_protected_open_check = false;
	void run_qa_protected_open_check();
	/// Set by --qa-warmash-build-check <wmprotect_stub.exe> (needs --qa-offscreen; --qa-script-out <file> optional): on sandbox copies of
	/// data/test map, drives the Build Protected WarMash Map window in-process against the fake packer of the tests: refusals, success,
	/// every failure frame, cancel, a real save dialog and the unsaved state. Writes PASS/FAIL lines and PNGs. Exit code 0 only when all pass.
	static inline QString qa_warmash_build_check;
	void run_qa_warmash_build_check();
	/// Set by --qa-warmash-restore-check <wmprotect_stub.exe> (needs --qa-offscreen; --qa-script-out <file> optional): on sandbox copies
	/// of data/test map, drives Restore Source Backup in-process against the fake packer of the tests: the menu entry, the refusal box's
	/// "Restore...", refused backups and folders, every failure, cancel, closing mid-run and Open Restored Map. Writes PASS/FAIL lines
	/// and PNGs. Exit code 0 only when all pass.
	static inline QString qa_warmash_restore_check;
	void run_qa_warmash_restore_check();
	/// Set by --qa-wmprotect-check <sandbox> (needs --qa-offscreen; --qa-script-out <file> optional): build, inspect, restore, failures,
	/// cancel and awkward paths with a copy of the real packer, see wmprotect_check_qa.h. Writes PASS/FAIL lines and PNGs. Exit code 0 only
	/// when all pass.
	static inline QString qa_wmprotect_check;
	void run_qa_wmprotect_check();
	/// Set by --qa-lua-script-check (needs --qa-offscreen; --qa-script-out <file> optional): on a sandbox copy of data/test map switched to
	/// Lua, checks the syntax check of the generated war3map.lua through Save, Save As and Export MPQ, clicking their real dialogs in-process:
	/// a valid script, a broken map header, an unclosed header function, a broken custom-text trigger, a write failure and the fixed script.
	/// TMP points into the sandbox for the run. Writes PASS/FAIL lines. Exit code 0 only when all pass.
	static inline bool qa_lua_script_check = false;
	void run_qa_lua_script_check();
	/// Set by --qa-trigger-tree-check (needs --qa-offscreen; --qa-script-out <file> optional): on a sandbox copy of data/test map, drives the
	/// Trigger Editor's tree model in-process: a healthy tree and its saved bytes, valid drags, a category moved under a later one, a stored
	/// parent cycle and missing parents, and drags of a category onto itself or its subcategories. Writes PASS/FAIL lines. Exit code 0 only
	/// when all pass.
	static inline bool qa_trigger_tree_check = false;
	void run_qa_trigger_tree_check();
	/// Set by --qa-test-map-check (needs --qa-offscreen; --qa-script-out <file> optional): on sandbox copies of data/test map, runs Test Map
	/// and clicks its real dialogs in-process: JASS, Lua, Save As and a kept script, with a script that is and is not updated, then "Another
	/// program" (qa_test_program_checks). The game is never started (see qa_game_launches). Writes PASS/FAIL lines. Exit code 0 only when
	/// all pass.
	static inline bool qa_test_map_check = false;
	void run_qa_test_map_check();
	/// Under --qa-offscreen Test Map never starts Warcraft III: play_test appends the command it would have run here instead.
	static inline QStringList qa_game_launches;
	/// The argument list of the last of those commands.
	static inline QStringList qa_game_arguments;
	/// Under --qa-offscreen play_test appends each "Another program" command here (program, working folder, arguments) and starts it only
	/// when the program is qa_runnable_program, which the hook sets to its own harmless stand-in.
	static inline QList<QStringList> qa_program_launches;
	static inline QString qa_runnable_program;
	/// Only with --qa-offscreen, set by --qa-test-map-check: when not 0, the Windows code page the folders given to Java must fit,
	/// instead of the system's.
	static inline unsigned int qa_java_code_page = 0;
	/// Only with --qa-offscreen, set by --qa-test-map-check: when not empty ("20.11.1"), node.exe counts as that version of Node.js instead
	/// of what its version resource says.
	static inline QString qa_node_version;
	/// Under --qa-offscreen: one line per started program that ended ("exit <code>") or could not be started ("failed <error>").
	static inline QStringList qa_program_ends;
	/// Installed with QAccessible::installUpdateHandler under --qa-offscreen only. Forwards nothing to the platform backend, which plays the
	/// Windows sound for message boxes (QAccessible::Alert) and menus (PopupMenuStart, MenuCommand), so QA runs make no sound. UIA queries
	/// (patterns, properties) still work; UIA clients get no change events. Counts the Alert events it swallowed.
	static void qa_silent_accessibility_update(QAccessibleEvent* event);
	static inline int qa_silenced_alerts = 0;
	/// Only with --qa-offscreen: the file export_mpq uses instead of asking with the file picker.
	static inline QString qa_export_mpq_file;
	/// Only with --qa-offscreen: the backup root to use instead of a temporary one (QA runs never back up into the user's AppData).
	static inline QString qa_backup_root;
	/// Only with --qa-offscreen: the folder save_current_map_as uses instead of asking with the folder picker.
	static inline QString qa_save_as_folder;
	/// After a map load: turns trigger editing off or on for map->keeps_script, and with `notify` tells the user once when it is off.
	void apply_trigger_editing_state(bool notify);
	/// Set by the unsaved check hook only: a QMessageBox button that answers the unsaved changes prompt instead of showing it.
	static inline int qa_prompt_answer = 0;
	static inline int qa_prompt_count = 0;
	/// Set by the unsaved check hook only: the offscreen run shows the real prompt, and the hook presses its buttons.
	static inline bool qa_prompt_real = false;
	/// When set (by the refusal hook only), load_map records the refusal text here instead of opening a message box.
	static inline QStringList* qa_dialog_log = nullptr;
	/// Set by --qa-dump-layout (needs --qa-offscreen): file that dump_qa_layout() writes.
	static inline QString qa_dump_layout_file;
	/// Writes the widget tree of the open palette (class, objectName, size hints, size policy, geometry) to qa_dump_layout_file, so a too wide
	/// minimum width can be traced to a widget.
	void dump_qa_layout() const;

	void load_map(const fs::path& directory);

	void load_folder();
	void load_mpq();
	/// Open Map (MPQ) after the archive was picked: checks, unpacks into `unpack_location_override` (the folder dialog asks when it is
	/// empty) / the archive's stem, and loads the result.
	void open_mpq(const fs::path& mpq_path, const fs::path& unpack_location_override);
	void save();
	void save_as();
	void export_mpq();
	void play_test();

private:
	enum class SidebarPaletteView {
		none,
		terrain,
		doodad,
		unit,
		pathing,
		region,
	};

	std::unique_ptr<Ui::HiveWEClass> ui;
	QRibbonTab* current_custom_tab = nullptr;
	Minimap* minimap = new Minimap(this);

	QElapsedTimer double_shift_timer;

	void keyPressEvent(QKeyEvent* event) override {
		if (event->key() == Qt::Key_Shift && !event->isAutoRepeat()) {
			if (double_shift_timer.isValid() && double_shift_timer.elapsed() < 400) {

				GlobalSearchWidget search_widget = new GlobalSearchWidget(this);
				double_shift_timer.invalidate();
			} else {
				double_shift_timer.start();
			}
		}
		QMainWindow::keyPressEvent(event);
	}

	void closeEvent(QCloseEvent* event) override;
	void resizeEvent(QResizeEvent* event) override;
	void moveEvent(QMoveEvent* event) override;

	void switch_warcraft();
	void import_heightmap();
	/// The heightmap import behind the file dialog. False, with the terrain unchanged, gives the warning to show.
	bool apply_heightmap(const QString& file_name, QString& error_title, QString& error_text);
	void export_object_data_binary();
	void export_object_data_text();
	void import_object_data_binary();
	void import_object_data_map_folder();
	void import_object_data_text();
	void create_new_map();
	void save_window_state();
	void restore_window_state();
	void add_recent_map(const fs::path& directory);
	void update_recent_maps_menu();
	void open_recent_map(int index);
	void show_transient_notice(const QString& text, int timeout_ms = 1800);
	void position_transient_notice();
	void setup_palette_sidebar();
	/// flat_chrome.cpp: menu bar and compact toolbar of the Flat themes. Every action forwards to the matching ribbon button, so the slots
	/// and shortcuts stay the ones wired in the constructor.
	void setup_flat_chrome();
	/// Shows the menu bar and toolbar (Flat themes) or the ribbon (old themes), restyles the sidebar and refreshes the icon colours.
	void apply_theme_chrome();
	void apply_sidebar_style(bool flat);
	/// Flat themes: the ribbon is only shown while a palette has its tool page in it. Old themes: always shown.
	void update_ribbon_visibility();
	void refresh_flat_icons();
	void update_flat_recent_menus(const QStringList& recent_maps);
	/// Flat themes: left column (mode buttons, Minimap, palette), viewport, right column (Properties, Preview). Old themes: one right sidebar.
	void apply_flat_layout(bool flat);
	void setup_flat_status_bar();
	void update_status_bar();
	/// Shows or hides the palette panel (the whole sidebar in the old layout, the palette dock in the Flat layout).
	void set_sidebar_shown(bool shown);
	bool sidebar_shown() const { return palette_panel_visible; }
	void on_tool_page_activated(QRibbonTab* tab);
	/// Deletes the palettes so they are rebuilt for the layout of the active theme.
	void reset_palettes();
	QString sidebar_flat_title_for_view(SidebarPaletteView view) const;
	QAction* link_ribbon_action(QAbstractButton* source, const QString& text, const QString& icon_name, const QString& tooltip = {});
	/// The Flat menu and toolbar action of the Trigger Editor (null before setup_flat_chrome). apply_trigger_editing_state disables it.
	QAction* trigger_editor_action = nullptr;
	void update_active_palette_visuals();
	void hide_palette_sidebar();
	void show_palette_view(SidebarPaletteView view, bool show_feedback = true);
	void ensure_palette_view(SidebarPaletteView view);
	void reset_map_session();
	void update_map_context(const QString& status, const QString& detail_override = {});
	bool save_current_map();
	bool save_current_map_as();
	/// The notice and status text after a successful save: names a failed script step or backup.
	void show_saved_status();
	/// Moves into the map what open editor windows still hold, before a save writes it.
	void apply_open_editors();
	/// What "Build Protected WarMash Map" builds: the open map, its save and the stored wmprotect and key paths.
	/// Tools, "Build Protected WarMash Map...".
	void open_warmash_build();
	WarMashBuildDialog::Context warmash_build_context();
	/// File, "Restore Source Backup...", and "Restore..." of the refusal box, which gives the backup file.
	void open_warmash_restore(const fs::path& backup = {});
	WarMashRestoreDialog::Context warmash_restore_context();
	/// Opens a map folder the way Recent Maps does: the load check, the unsaved changes prompt, then load_map.
	void open_checked_map_folder(const fs::path& directory);
	/// Test Map with "Another program", after the map was saved. Returns at once.
	void start_test_program();
	/// Runs the VS Code project of the open map: node (`program`) with the WarMash extension's command line, whose main.js is the first
	/// argument. Returns at once.
	void start_project_run(const QString& program, const QStringList& arguments, const QString& directory);
	/// A project run started for the open map folder has not ended yet.
	bool project_run_uses_open_map() const;
	/// The project runs that have not ended: a number of its own and the map folder it was started for. HiveWE quitting leaves them running.
	std::vector<std::pair<int, fs::path>> project_runs;
	int last_project_run = 0;
	/// Shows one of the Test Map failure windows without blocking; its "Open Settings" button opens Settings on the Testing tab.
	void show_test_failure(QMessageBox* box);
	bool confirm_map_replacement(const QString& action);
	/// True when quitting or replacing the map now would lose something Save writes.
	bool has_unsaved_work();
	static QString sanitized_folder_name(const QString& map_name);
	Palette* palette_for_view(SidebarPaletteView view) const;
	QWidget* host_for_view(SidebarPaletteView view) const;
	QString sidebar_title_for_view(SidebarPaletteView view) const;
	QString sidebar_description_for_view(SidebarPaletteView view) const;
	QString sidebar_hint_for_view(SidebarPaletteView view) const;
	QString sidebar_feedback_label(SidebarPaletteView view) const;
	void activate_palette(Palette* palette, bool show_feedback = true);
	void toggle_terrain_sidebar();
	void toggle_pathing_sidebar();
	void toggle_doodad_palette();
	void toggle_unit_palette();
	void toggle_region_palette();
	void update_palette_model_preview(std::shared_ptr<mdx::MDX> model, const QString& title);
	void update_doodad_model_preview(const QString& id, int variation, const QString& title);
	void update_unit_model_preview(const QString& id, const QString& title);

	/// Adds the tab to the ribbon and sets the current index to this tab
	void set_current_custom_tab(QRibbonTab* tab, QString name);
	void remove_custom_tab();

	QLabel* transient_notice = nullptr;
	QTimer transient_notice_timer;
	QWidget* sidebar_root = nullptr;
	QHBoxLayout* content_layout = nullptr;
	QFrame* sidebar_body = nullptr;
	bool palette_panel_visible = false;
	bool flat_layout_active = false;
	QRibbonTab* current_flat_tab = nullptr;
	QWidget* flat_left = nullptr;
	QWidget* flat_right = nullptr;
	QFrame* flat_minimap_dock = nullptr;
	QFrame* flat_palette_dock = nullptr;
	QFrame* flat_properties_dock = nullptr;
	/// Read-only selection list inside flat_properties_dock. Owned by the Qt tree; null until the Flat layout has been built.
	SelectionPropertiesPanel* selection_panel = nullptr;
	QFrame* flat_preview_dock = nullptr;
	QTimer status_timer;
	QLabel* status_cursor = nullptr;
	QLabel* status_tileset = nullptr;
	QLabel* status_map = nullptr;
	QLabel* status_brush = nullptr;
	QLabel* status_unsaved = nullptr;
	QString sidebar_legacy_stylesheet;
	QToolBar* flat_toolbar = nullptr;
	QMenu* recent_maps_menu = nullptr;
	QMenu* open_dropdown_menu = nullptr;
	QAction* open_mpq_action = nullptr;
	std::vector<std::pair<QAction*, QString>> flat_icon_actions;
	QWidget* sidebar_header = nullptr;
	QWidget* sidebar_mode_bar = nullptr;
	QLabel* sidebar_title = nullptr;
	QLabel* sidebar_description = nullptr;
	QLabel* sidebar_hint = nullptr;
	QFrame* sidebar_minimap_frame = nullptr;
	QFrame* sidebar_preview_frame = nullptr;
	QLabel* sidebar_preview_title = nullptr;
	QLabel* sidebar_preview_placeholder = nullptr;
	ModelEditorGLWidget* sidebar_preview = nullptr;
	QStackedWidget* sidebar_stack = nullptr;
	QToolButton* terrain_mode_button = nullptr;
	QToolButton* doodad_mode_button = nullptr;
	QToolButton* unit_mode_button = nullptr;
	QToolButton* pathing_mode_button = nullptr;
	QToolButton* region_mode_button = nullptr;
	QFrame* doodad_host = nullptr;
	QFrame* unit_host = nullptr;
	QFrame* terrain_host = nullptr;
	QFrame* pathing_host = nullptr;
	QFrame* region_host = nullptr;
	SidebarPaletteView current_sidebar_view = SidebarPaletteView::none;
	TerrainPalette* terrain_palette = nullptr;
	PathingPalette* pathing_palette = nullptr;
	DoodadPalette* doodad_palette = nullptr;
	UnitPalette* unit_palette = nullptr;
	RegionPalette* region_palette = nullptr;

signals:
	void tileset_changed();
	void palette_changed(QRibbonTab* tab);
};
