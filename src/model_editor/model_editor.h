#pragma once

#include <filesystem>
#include <QElapsedTimer>
#include <QHash>
namespace fs = std::filesystem;
#include <expected>
#include <functional>

#include "global_search.h"
#include "import_to_map_dialog.h"
#include "model_view_bar.h"

#include <QMainWindow>
#include <QKeyEvent>
#include <QList>
#include <QPixmap>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <memory>
#include <string>
#include <unordered_set>
#include <vector>

#include <DockManager.h>
#include <DockAreaWidget.h>

class AnimationTimeline;
class ModelBrowserPanel;
class ModelEditorGLWidget;
class ModelImportBar;
class ModelInspector;
class QAction;
class QComboBox;
class QDockWidget;
class QLabel;
class QMessageBox;
class QSettings;
class QTimer;
/// The model, the map and the plan of an open import dialog (model_editor_import.cpp).
struct ModelImportSession;

class ModelEditor : public QMainWindow {
	Q_OBJECT

public:
	explicit ModelEditor(QWidget* parent = nullptr);
	~ModelEditor() override;

	/// The Open dialog; the picked file goes to open_picked_file.
	void open_file();
	/// What an accepted Open dialog does: open_path for a file on disk. An empty name (the dialog was cancelled) does nothing. Failures
	/// are reported in message boxes.
	void open_picked_file(const QString& file_name);
	/// An absolute path with the .wmpack extension names an effect pack and opens its models (open_pack_file); anything else is one
	/// model (show_model). With `error` set, nothing is shown in a box. False when no tab was opened.
	bool open_path(const fs::path& path, bool local_file, std::string* error = nullptr);

	/// Shows a Model Browser pick (an absolute file, or a Hierarchy path for Game and Map models) in the one preview tab (made on first
	/// use, italic until kept), or brings forward a kept tab that already shows it. The model is read on a worker thread; while another
	/// read runs only the latest pick is kept. A model that cannot be read leaves the tab empty with the reason in it and the status bar.
	void preview_model(const QString& path);
	/// Turns the preview tab into a normal tab; the next preview gets a new one.
	void keep_preview_tab();
	/// Enter or a double click in the Model Browser: keeps the selected model's preview. While it is still being read, it is kept as soon
	/// as it is shown (not the model the preview showed before). Nothing happens when the selection is a model already kept in a tab.
	void keep_selected_preview();
	/// Reload in the Model Browser: reads the previewed model again (after a running read, if any).
	void reload_preview();

	/// "Import to Map..." (toolbar, Ctrl+I) for the shown .mdx model: copies the model and its textures into the open map's folder and can
	/// make a doodad or destructible of it (see model_editor_import.cpp). Without a map saved in its own folder it asks to save first.
	void import_to_map();
	/// "Import to Map..." in the Model Browser's list menu: shows the model, then imports it once it is shown.
	void import_listed_model(const QString& path);

	/// Loads a model and builds its dock tab without adding it anywhere. The tab is owned by the caller until it is added.
	[[nodiscard]] std::expected<ads::CDockWidget*, std::string> open_model(const fs::path& path, bool local_file);
	/// Loads a model and shows it in a new tab of `area` (the main area when null). A failure is reported in a message box.
	/// With `error` set, a failure is stored there instead of shown in a message box (the --qa-offscreen hook must never block on one).
	bool show_model(const fs::path& path, bool local_file, ads::CDockAreaWidget* area = nullptr, std::string* error = nullptr);

	/// Driven by --qa-model-editor-script (needs --qa-offscreen): runs the steps through the real widgets and slots, one after the other
	/// from the event loop, writes PASS/FAIL/INFO lines to `out_file` and quits the application. Steps are separated by ';', see model_editor.cpp.
	void run_qa_script(const QString& steps, const QString& out_file);
	/// QA: goes on with the steps a closed Model Editor left (editor-reopen, editor-map-change), adding to its result lines.
	void resume_qa_script(const QStringList& steps, const QStringList& log, const QString& out_file, const QString& settings_file);

	void keyPressEvent(QKeyEvent* event) override {
		if (event->key() == Qt::Key_Space && !event->isAutoRepeat()) {
			// Only reaches the window when the focused widget did not use Space (a combo box or table does).
			toggle_playback();
			event->accept();
			return;
		}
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

protected:
	void closeEvent(QCloseEvent* event) override;
	void changeEvent(QEvent* event) override;

private:
	struct PreviewLoad;
	/// The object the last import made, for Show in Object Editor.
	struct ImportedObject {
		bool destructible = false;
		QString id;
		const void* map = nullptr;
	};

	void build_browser();
	/// Opens a tab for each model of the pack in record order, at most 16. Says why in one message when the pack is refused or holds no
	/// model, lists the models that could not be opened, and notes the models left out. With `error` set these texts are collected there
	/// instead. False when no tab was opened.
	bool open_pack_file(const fs::path& pack, std::string* error);
	/// QA: the model tabs, in dock area order.
	QList<ads::CDockWidget*> qa_model_tabs() const;
	/// QA "dialog-open-model": open_picked_file with its message boxes shown for real, each read and closed from a timer.
	void qa_open_picked_file(const QString& file_name, const std::function<void(const QString&, const QString&)>& log);
	/// QA: replaces the panel with a new one that reads its remembered state again (the Model Editor reopened).
	void recreate_browser();
	void start_preview_load(const QString& path);
	void poll_preview_load();
	/// Shows a finished read in the preview tab.
	void show_preview(PreviewLoad& load);
	/// The kept tab (not the preview tab) that shows `path`, or null.
	ads::CDockWidget* tab_showing(const QString& path) const;
	/// Releases the cached resources (textures) that models shown since the editor opened loaded and nothing holds any more.
	void release_unused_resources(ModelEditorGLWidget* widget);
	void qa_browse_tick();
	void build_toolbar();
	void build_status_bar();
	/// A dock tab around `widget`, wired to the timeline, inspector and status bar. Not added to any area yet.
	ads::CDockWidget* create_tab(ModelEditorGLWidget* widget, const QString& title);
	/// Shows the Keep Tab button of the dock area whose top tab is the preview tab, and no other.
	void refresh_keep_tab();
	/// Points the timeline, inspector, sequence list and status bar at `widget` (null for no model).
	void set_active(ModelEditorGLWidget* widget);
	void refresh_status();
	/// The view bar's buttons and the status bar's camera item for the active view.
	void refresh_view_ui();
	/// Gives every open model view the grid, arrow, figure and background of `view_settings`.
	void apply_view_overlays();
	/// Reads and writes `view_settings`: the user's settings, in a --qa-offscreen run only the browser-settings file.
	void load_view_settings();
	void save_view_settings() const;
	/// Selected sequence, range and playhead of the active widget into the combo box, the Sequences panel and the timeline.
	void refresh_sequence_ui();
	/// Toolbar icons in the active theme's colour (Flat themes), plain text buttons otherwise.
	void refresh_icons();
	void toggle_playback();
	void qa_continue();
	void qa_tick();
	void qa_finish();
	void edit_as_mdl();
	void save_as_mdx();
	QString write_active_mdx(const fs::path& path);

	/// The shown tab's model: a file on disk (absolute) or a Hierarchy path. Empty without a model tab.
	QString shown_model_path() const;
	/// Import to Map is enabled for a shown .mdx model; its tooltip says why it is not.
	void refresh_import_action();
	/// Plans the import of the model at `path` and opens the dialog for it.
	void open_import_dialog(const QString& path);
	/// Plans the session's import again with the dialog's folder and shows the files.
	void replan_import();
	/// Decides notes, footer, ID mark and the Import button from the plan and the dialog's values.
	void refresh_import_status();
	/// Import was pressed: checks the map and the plan again, then writes the files and makes the object.
	void accept_import();
	void run_import();
	/// Deletes the import dialog and box. Called before the window closes or dies, as their handlers use this editor.
	void discard_import();
	void open_save_first_box();
	/// Shows a message of Import to Map. A --qa-offscreen run opens no message box: it prints the text and keeps the box for the script.
	void show_import_box(QMessageBox* box);
	void show_imported_object();
	/// Where the last used kind and base objects are kept: the user's settings, in a --qa-offscreen run only the browser-settings file.
	/// Null: nothing is remembered.
	std::unique_ptr<QSettings> import_settings() const;
	/// The --qa-model-editor-script steps that start with "import". Returns how long to wait before the next step, in ms.
	int qa_import_step(const QString& command, const QString& argument, const std::function<void(const QString&, const QString&)>& log);
	/// Saves the import box, else the import dialog, else the window, with the menu or tool tip over it. Returns the size, empty on failure.
	QString qa_import_shot(const QString& png);
	/// The --qa-model-editor-script steps that start with "fx-" (VFX effects drawn offscreen, model_editor_vfx_qa.cpp).
	void qa_vfx_step(
		const QString& command,
		const QString& argument,
		const std::function<void(const QString&, const QString&)>& log,
		const std::function<QString(const QString&)>& png_path
	);

	ads::CDockManager* dock_manager;
	ads::CDockAreaWidget* dock_area = nullptr;

	AnimationTimeline* timeline = nullptr;
	ModelViewBar* view_bar = nullptr;
	ModelViewSettings view_settings;
	std::vector<QPointer<ModelEditorGLWidget>> model_views; // every model tab's view, also floating ones
	ModelInspector* inspector = nullptr;
	ModelBrowserPanel* browser = nullptr;
	QDockWidget* browser_dock = nullptr;
	QPointer<ads::CDockWidget> preview_tab;
	QString preview_path;
	std::unique_ptr<PreviewLoad> preview_loading;
	QString preview_queued; // picked while a read was running; read next
	QString preview_wanted; // the latest pick, also a model kept in a tab: a read of anything else is not shown when it ends
	bool keep_when_shown = false; // Enter while preview_wanted was being read: keep it once shown
	bool reread_when_done = false; // Reload while a read was running: read the preview again after it
	QTimer* preview_timer = nullptr;
	std::unordered_set<std::string> resources_at_open; // ResourceManager keys when the editor opened: never released by it
	QComboBox* sequence_box = nullptr;
	QAction* wireframe_action = nullptr;
	QAction* reset_camera_action = nullptr;
	QAction* edit_mdl_action = nullptr;
	QAction* save_mdx_action = nullptr;
	QAction* import_action = nullptr;
	ModelImportBar* import_bar = nullptr;
	QPointer<ImportToMapDialog> import_dialog;
	QPointer<QMessageBox> import_box;
	std::shared_ptr<ModelImportSession> import_session; // set while import_dialog can still be accepted
	ImportedObject imported_object;
	bool import_when_shown = false; // Import to Map was picked while preview_wanted was being read
	/// QA pictures: a menu or tool tip and where it lies.
	QList<std::pair<QPixmap, QPoint>> qa_overlays;
	QString qa_import_fault; // import-fail: which file call of the next import fails
	QString qa_clipboard; // what Copy Script Path copied in a --qa-offscreen run
	QLabel* status_name = nullptr;
	QLabel* status_vertices = nullptr;
	QLabel* status_triangles = nullptr;
	QLabel* status_bones = nullptr;
	QLabel* status_camera = nullptr;
	QLabel* status_textures = nullptr;

	struct ToolbarIcon {
		QAction* action;
		QString icon;
		bool with_text;
	};
	std::vector<ToolbarIcon> toolbar_icons;

	QPointer<ModelEditorGLWidget> active;

	QStringList qa_steps;
	int qa_index = 0;
	QString qa_out;
	QStringList qa_log;
	double qa_mark_frame = 0.0;
	QElapsedTimer qa_mark_timer;
	QElapsedTimer qa_wait_timer;
	int qa_wait_ms = 0;
	/// The step the current wait belongs to when it ends as soon as the model browser is idle (browser-wait) or the preview read is done
	/// (preview-wait), else empty.
	QString qa_browser_wait;
	bool qa_wait_preview = false;
	QString qa_browser_settings;
	/// tab-float / tab-dock: the dock area the floated tab came from.
	QPointer<ads::CDockAreaWidget> qa_float_home;
	// browser-browse
	QString qa_browse_step;
	int qa_browse_left = 0;
	int qa_browse_row = 0;
	int qa_browse_done = 0;
	double qa_browse_ws_first = 0.0;
	std::size_t qa_browse_resources_first = 0;
	std::vector<long long> qa_view_counts;
	/// browser-thumb-key: the thumbnail file name last logged for a row's path.
	QHash<QString, QString> qa_thumb_keys;

	QElapsedTimer double_shift_timer;
};
