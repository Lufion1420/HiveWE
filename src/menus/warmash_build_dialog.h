#pragma once

#include <QDialog>
#include <QString>

class FieldState;
class QCheckBox;
class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;
class QRadioButton;
class QScrollArea;
class QVBoxLayout;

/// "Build Protected WarMash Map" (designs/proposals/protected-build). Layout only so far: Build, Cancel, Browse and the other action
/// buttons do nothing, and no menu opens the window. The summary and the form scroll on short screens; the status area and the buttons
/// stay below them.
class WarMashBuildDialog : public QDialog {
  public:
	explicit WarMashBuildDialog(QWidget* parent = nullptr);

	/// Makes the window as high as its content, but not higher than `max_height` (0: what the screen has room for). Never shrinks a window
	/// that is lower than that limit.
	void fit_height(int max_height = 0);

	/// QA captures only: the sample content of the mockup states "b1", "b4", "b8" and "b10". Nothing is read, written or started.
	void qa_show_state(const QString& state);

  private:
	enum class Icon { none, ok, warning, error };

	void clear_status();
	/// A line of the status area. `muted`: the small grey hint text.
	QLabel* add_status_line(const QString& text, Icon icon = Icon::none, bool muted = false);

	QScrollArea* scroll;
	QWidget* content;
	/// Everything that is disabled while a build runs.
	QWidget* form;
	QWidget* bottom;
	QLabel* map_name;
	QLabel* map_path;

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
	QLineEdit* backup_password;
	QLineEdit* backup_repeat;
	FieldState* backup_state;

	QVBoxLayout* status;
	QProgressBar* progress = nullptr;
	QPushButton* build;
	QPushButton* cancel;
	QPushButton* show_in_explorer;
	QPushButton* close_button;
};
