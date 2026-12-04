#pragma once

#include "ui_settings_editor.h"

#include <atomic>
#include <memory>

class FieldState;
class QTimer;
struct PostGate;

class SettingsEditor : public QDialog {
	Q_OBJECT

public:
	explicit SettingsEditor(QWidget* parent = nullptr);
	~SettingsEditor() override;
	void show_testing_tab();
	/// QA captures only: shows the wmprotect row with sample content ("found" or not found) and checks nothing from then on.
	void qa_show_packer_sample(bool found);
	/// QA captures only (needs --qa-offscreen): shows the Testing tab with the sample content of the mockup state "a1" to "a4". Nothing is
	/// saved.
	void qa_show_test_state(const QString& state);
private:
	Ui::SettingsEditor ui;
	// The state lines below the "Another program" fields.
	FieldState* program_state = nullptr;
	FieldState* arguments_state = nullptr;
	FieldState* folder_state = nullptr;
	void save() const;
	void setup_program_options();
	/// Checks the three "Another program" fields and shows what is wrong below them. Never keeps OK from being used.
	void update_program_states();
	void insert_map_placeholder();

	// The wmprotect row (protected WarMash builds).
	QLineEdit* packer = nullptr;
	FieldState* packer_state = nullptr;
	QTimer* packer_debounce = nullptr;
	std::shared_ptr<PostGate> packer_gate;
	std::shared_ptr<std::atomic<bool>> packer_cancel;
	int packer_check = 0;
	/// An empty field is filled from the WarMash folder of "Another program".
	bool packer_autofill = true;
	void setup_packer_row();
	/// Asks the packer for its version on a worker thread.
	void check_packer_row();
};