#pragma once

#include <array>
#include <functional>
#include <memory>

#include <QString>
#include <QStringList>
#include <QWidget>

class FolderModelListModel;
class ModelThumbnailCache;
class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QMenu;
class QProgressBar;
class QPushButton;
class QSettings;
class QStackedWidget;
class QTabBar;
class QTimer;
class QToolButton;
class QTreeView;
class QTreeWidget;
class QTreeWidgetItem;

/// The Model Browser panel of the Model Editor: three sources (Folder: any folder on disk with its subfolders; Game: the game's model
/// folders; Map: the models imported into the open map), a tree with model counts, search and the model list (thumbnails or compact).
/// It only reports which model was picked; the Model Editor loads and shows it. A Folder model is named by its absolute path, a Game or
/// Map model by its Hierarchy path (see load_browser_model).
class ModelBrowserPanel : public QWidget {
	Q_OBJECT

  public:
	enum class Source { Folder, Game, Map };

	explicit ModelBrowserPanel(QWidget* parent = nullptr);
	~ModelBrowserPanel() override;

	/// Reads the remembered source, folder, recent folders, tree selection, list style and check boxes (see settings()).
	void restore_settings();
	/// QA: remember in this INI file instead of the user's settings (which --qa-offscreen never reads or writes). Empty: the default.
	void set_settings_file(const QString& file) { settings_file = file; }

	void set_source(Source source);
	Source current_source() const { return source; }
	/// Shows `folder` (Folder source) and walks it on a worker thread; the tree and list fill when the walk is done.
	void set_folder(const QString& folder);
	/// False while a walk is running or thumbnails are still being drawn.
	bool idle() const;
	/// Folder and Map: `relative` is a folder below the root, empty for the root. Game: a category name as listed ("Units", "VFX/SFX").
	/// False when there is no such (shown) entry.
	bool select_folder(const QString& relative);
	/// Selects the first listed model with this file name. False when it is not listed.
	bool select_model(const QString& file_name);
	/// Selects the listed row (0-based). False when there is no such row.
	bool select_row(int row);
	int selected_row() const;
	void set_search(const QString& text);
	void set_thumbnail_list(bool thumbnails);
	void set_include_subfolders(bool on);
	void set_show_underscore(bool on);
	int shown_models() const;
	QString status_text() const { return status_full; }
	/// The message shown instead of the list (empty when the list is shown), title and text on one line.
	QString message_text() const;
	/// QA: presses the message's button `index` (0 or 1). False when there is no such button.
	bool press_message_button(int index);
	/// QA: hands a key press to the model list as if it had focus.
	void send_list_key(int key);
	/// QA: hands a left click (or a double click) on the listed row to the list's viewport inside the process. False when there is no
	/// such row.
	bool click_row(int row, bool double_click);
	/// QA: picks entry `index` of the recent-folders box, as choosing it from the drop-down does. False when there is no such entry.
	bool choose_recent_folder(int index);
	/// QA: presses Reload (the button next to the folder box).
	void press_reload();
	/// The folder tree is shown (it is hidden while there is no folder, or the folder is missing).
	bool tree_shown() const;
	/// The text of the message's primary (default) button, empty when the message has none or the list is shown.
	QString primary_button() const;
	/// Rows shown with the failed mark, and the rows whose tile is animated right now.
	int failed_rows() const;
	int animated_tiles() const;
	/// QA: what a listed row shows (empty when there is no such row), and the file name its thumbnail was last stamped with.
	QString describe_row(int row) const;
	QString thumbnail_key(int row) const;

	/// The list's menu for a row ("Import to Map...", "Keep Tab"), not shown yet; the caller owns it. Null when there is no such row.
	QMenu* create_model_menu(int row);
	/// A listed row's rectangle in `relative_to`, which must be an ancestor of the panel.
	QRect row_rect(int row, const QWidget* relative_to) const;

	/// The Model Editor could not read `path`: its row gets the failed mark.
	void mark_failed(const QString& path);
	/// Stops the folder walks and the thumbnail work and waits for their workers. Called when the Model Editor closes, before the map can
	/// change under a worker that reads through the Hierarchy.
	void stop_work();

  signals:
	/// Another model was selected in the list, or the selected one was clicked again (its preview may have been closed).
	void model_selected(const QString& path);
	/// Reload was pressed: the failed marks are cleared and the folder is read again; the preview should be read again too.
	void reload_requested();
	/// Enter or a double click on the selected model.
	void keep_requested();
	/// "Import to Map..." in the list's menu.
	void import_requested(const QString& path);
	/// Space in the tree or the list (they would otherwise use it themselves).
	void play_pause_requested();

  protected:
	void showEvent(QShowEvent* event) override;
	void hideEvent(QHideEvent* event) override;
	void changeEvent(QEvent* event) override;
	bool eventFilter(QObject* watched, QEvent* event) override;

  private:
	struct Listing;

	Listing* listing() const { return listings[static_cast<int>(source)].get(); }
	void choose_folder();
	/// Starts the walk of the map's folder, once per panel (the Model Editor closes when the map changes).
	void start_map_listing();
	void start_game_listing();
	void poll_scan();
	void build_tree();
	/// Counts and visibility of the tree's folders after a scan or a "Show _ folders" change.
	void refresh_tree();
	void apply_filter();
	/// The list, or the message for an empty, missing, unlisted or unmatched state.
	void update_view_state();
	void update_status();
	void update_controls();
	/// `hint` is added to the tooltip only.
	void set_status(const QString& text, const QString& hint = {});
	void elide_labels();
	void request_thumbnails();
	/// Animated tiles (see TileAnimation): the visible rows, the selected one first; paused while hidden, minimized, scrolling or inactive.
	void update_animation();
	/// Icons and muted colours in the active theme (text buttons in the old themes).
	void refresh_theme();
	void show_list();
	/// Shows a message instead of the list, with up to two buttons.
	void show_message(const QString& title, const QString& text, const QString& first = {}, std::function<void()> first_action = {},
		const QString& second = {}, std::function<void()> second_action = {});
	/// The tree folder of `listing()` that is selected, relative ("" for the root, or the category name in Game).
	QString tree_key(const QTreeWidgetItem* item) const;
	void add_recent(const QString& folder);
	void fill_folder_box();
	std::unique_ptr<QSettings> settings() const;
	void save_settings() const;

	std::array<std::unique_ptr<Listing>, 3> listings; // per source, kept while another source is shown
	Source source = Source::Folder;
	FolderModelListModel* list_model = nullptr;
	ModelThumbnailCache* cache = nullptr; // created with the first listing

	QTabBar* sources = nullptr;
	QWidget* folder_row = nullptr;
	QComboBox* folder_box = nullptr;
	QToolButton* choose_button = nullptr;
	QToolButton* refresh_button = nullptr;
	QTreeWidget* tree = nullptr;
	QLineEdit* search = nullptr;
	QToolButton* thumbnails_button = nullptr;
	QToolButton* compact_button = nullptr;
	QWidget* option_row = nullptr;
	QCheckBox* subfolders = nullptr;
	QCheckBox* underscore = nullptr;
	QProgressBar* progress = nullptr;
	QStackedWidget* list_stack = nullptr;
	QTreeView* list = nullptr;
	QLabel* message_title = nullptr;
	QLabel* message_body = nullptr;
	std::array<QPushButton*, 2> message_buttons {};
	std::array<std::function<void()>, 2> message_actions;
	QLabel* status = nullptr;
	QTimer* scan_timer = nullptr;
	QTimer* thumbnail_timer = nullptr; // set last by the constructor: the window events above can arrive while it runs

	QString status_full;
	// The message as given to show_message; elide_labels fits long words and the button labels to the panel width.
	QString message_title_full;
	QString message_body_full;
	QString message_path; // a folder shown on its own line above the body, cut at the front
	std::array<QString, 2> message_labels;
	QString selected; // the path last reported by model_selected
	QStringList recent_folders; // most recent first, the current folder included
	std::array<QString, 3> tree_selection; // per source, see tree_key; selected again after a walk
	QString settings_file;
	bool restoring = false; // restore_settings is running: nothing is written back
	bool scrolling = false; // between a scroll bar move and the request that settles it
};
