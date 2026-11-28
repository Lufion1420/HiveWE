#pragma once

#include "ui_settings_editor.h"

class FieldState;

class SettingsEditor : public QDialog {
	Q_OBJECT

public:
	explicit SettingsEditor(QWidget* parent = nullptr);
	void show_testing_tab();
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
};