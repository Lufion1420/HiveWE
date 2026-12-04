#pragma once

#include <QDialog>
#include <QLabel>
#include <QString>

#include <functional>
#include <memory>

class FieldState;
class QCheckBox;
class QLineEdit;
class QProgressBar;
class QPushButton;
class QRadioButton;
class QScrollArea;
class QVBoxLayout;

/// A label for text with paths: every line that does not fit is shortened in the middle, and the tooltip then holds the whole text. It never
/// makes its window wider.
class ElidedLabel : public QLabel {
  public:
	explicit ElidedLabel(QWidget* parent = nullptr);

	void set_full_text(const QString& text);
	const QString& full_text() const {
		return full;
	}
	QSize sizeHint() const override;
	QSize minimumSizeHint() const override;

  protected:
	void resizeEvent(QResizeEvent* event) override;
	void changeEvent(QEvent* event) override;

  private:
	void elide();
	QString full;
};

/// "Build Protected WarMash Map" (designs/proposals/protected-build, .claude/plans/protected_build_plan.md step 6). The summary and the form
/// scroll on short screens; the status area and the buttons stay below them. The build itself is `wmprotect::Build`; the packer's version, the
/// project id and the key fingerprint come from WmProtectSetup. Opened by HiveWE::open_warmash_build.
class WarMashBuildDialog : public QDialog {
  public:
	/// What the window builds. Qt and standard types only: this header is included where the build modules cannot be.
	struct Context {
		/// Empty for a map that was never saved.
		QString map_folder;
		QString map_name;
		/// Shown beside the name. Empty reads "not saved yet" (also for the startup map).
		QString shown_folder;
		/// The bundled map HiveWE starts with.
		QString startup_map;
		/// Where the temporary folder is made. Empty: the system's.
		QString temp_root;
		QString packer;
		QString key_file;
		/// Saves the open map into the existing empty folder and returns why it could not, empty on success. It may show a dialog and so run
		/// a nested event loop, in which the window can be destroyed: it must not use the window.
		std::function<QString(const QString& folder)> save;
		/// "Show in Explorer". Empty: Explorer.
		std::function<void(const QString& path)> reveal;
	};

	explicit WarMashBuildDialog(QWidget* parent = nullptr);
	~WarMashBuildDialog() override;

	/// Fills the window for the open map and starts the checks. Once, before the window is shown.
	void open_map(Context context);

	/// While a build runs this cancels it and the window stays: no packer may run behind a closed window.
	void reject() override;

	/// Makes the window as high as its content, but not higher than `max_height` (0: what the screen has room for). Never shrinks a window
	/// that is lower than that limit.
	void fit_height(int max_height = 0);

	/// QA captures only: the sample content of the mockup states "b1", "b4", "b8" and "b10". Nothing is read, written or started.
	void qa_show_state(const QString& state);

  private:
	enum class Icon { none, ok, warning, error };
	/// The checks and the run (warmash_build_dialog.cpp).
	struct Flow;

	void clear_status();
	/// A line of the status area. `muted`: the small grey hint text.
	QLabel* add_status_line(const QString& text, Icon icon = Icon::none, bool muted = false);
	/// A line with a path: one line, shortened to fit.
	void add_status_path(const QString& text);
	void add_progress(int value, bool busy);
	/// Shows the lines added to the status area at once, not only with the next turn of the event loop.
	void show_status();
	void clear_passwords();

	QScrollArea* scroll;
	QWidget* content;
	/// Everything that is disabled while a build runs.
	QWidget* form;
	QWidget* bottom;
	ElidedLabel* map_name;
	ElidedLabel* map_path;
	/// Why this map cannot be built, above the form.
	QWidget* refusal;
	ElidedLabel* refusal_text;

	QLineEdit* packer;
	QPushButton* packer_browse;
	FieldState* packer_state;
	QLineEdit* project;
	QPushButton* create_project_id;
	FieldState* project_state;
	QLineEdit* key;
	QPushButton* key_browse;
	QPushButton* new_key;
	FieldState* key_state;
	QLineEdit* key_password;
	FieldState* key_password_state;
	QRadioButton* release_key;
	QRadioButton* test_key;
	QLabel* engine_hint;
	QLineEdit* output;
	QPushButton* output_browse;
	FieldState* output_state;
	QCheckBox* backup;
	QLineEdit* backup_file;
	QPushButton* backup_browse;
	FieldState* backup_file_state;
	QLineEdit* backup_password;
	QLineEdit* backup_repeat;
	FieldState* backup_state;

	QVBoxLayout* status;
	QProgressBar* progress = nullptr;
	QPushButton* build;
	QPushButton* cancel;
	QPushButton* show_in_explorer;
	QPushButton* close_button;

	std::unique_ptr<Flow> flow;
};
