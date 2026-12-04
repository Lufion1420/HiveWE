#pragma once

#include <QDialog>
#include <QString>

#include <functional>
#include <memory>

class FieldState;
class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;

/// "Restore Source Backup" (designs/proposals/protected-build/6-restore.html, .claude/plans/protected_build_plan.md step 8): checks the
/// backup (`inspect`) before it takes a password, runs `wmprotect restore` into a new or empty folder and offers to open the result. The
/// checks and rules are in WmProtectSetup, the run in WmProtectProcess. Opened by HiveWE::open_warmash_restore.
class WarMashRestoreDialog : public QDialog {
  public:
	/// Qt and standard types only: this header is included where the modules cannot be.
	struct Context {
		/// The folder of the user's open map, empty when there is none (also for the bundled startup map).
		QString open_map_folder;
		/// The saved path of wmprotect.exe. Empty: looked for in the WarMash folder.
		QString packer;
		/// "Open Restored Map". It may ask about unsaved changes and may close this window: it must not use it.
		std::function<void(const QString& folder)> open_map;
	};

	explicit WarMashRestoreDialog(QWidget* parent = nullptr);
	/// Ends a running restore.
	~WarMashRestoreDialog() override;

	/// Starts the window's work. Once, before the window is shown.
	void start_with(Context context);
	/// Puts a backup file into its field. Nothing happens while a restore runs.
	void set_backup(const QString& path);

	/// While a restore runs this cancels it and the window stays: no packer may run behind a closed window.
	void reject() override;

	/// QA captures only: the sample content of the mockup states "r1" (filled), "r2" (running), "r3" (done), "r4a" (wrong password) and
	/// "r4b" (folder not empty). Nothing is read, written or started.
	void qa_show_state(const QString& state);

  private:
	/// The checks and the run (warmash_restore_dialog.cpp).
	struct Flow;

	/// Makes the window higher when its content needs it.
	void fit_height();

	/// Everything that is disabled during and after a run.
	QWidget* form;
	QLineEdit* backup_file;
	QPushButton* backup_browse;
	FieldState* backup_state;
	QLineEdit* folder;
	QPushButton* folder_browse;
	FieldState* folder_state;
	QLineEdit* password;
	FieldState* password_state;

	/// The status area: a line with an optional icon, and the busy bar.
	QLabel* status_icon;
	QLabel* status_text;
	QProgressBar* progress;

	QPushButton* restore;
	QPushButton* cancel;
	QPushButton* open_map;
	QPushButton* close_button;

	std::unique_ptr<Flow> flow;
};
