#pragma once

#include <QDialog>
#include <QGroupBox>
#include <QList>
#include <QString>
#include <QStringList>

#include <array>
#include <functional>
#include <utility>

class QAction;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QRadioButton;
class QTimer;
class QTreeWidget;
class QVBoxLayout;

/// "Import to Map" (designs/proposals/model-import, layout A). The dialog and its object form show what they are given and report what the
/// user picks; they read no file, write nothing and create no object. Both are meant to be reused where another feature adds a model as a
/// doodad or destructible.

/// One file of an import: where it goes in the map, where it comes from and what happens to it.
struct ImportFileRow {
	enum class Icon { none, ok, warning, error };
	enum class Action { none, rename, replace, skip };

	/// What action_chosen reports for this row.
	QString key;
	QString path;
	/// Empty is shown as "-".
	QString source;
	QString state;
	Icon icon = Icon::none;
	/// More about the row, shown in its tool tip.
	QString detail;
	/// A row with an action gets a choice; any such row adds the Action column.
	Action action = Action::none;
	/// Whether "Rename" is one of the choices.
	bool can_rename = true;
};

/// A line below the file table. `plain` is muted text, the others have a state icon.
struct ImportNote {
	enum class Kind { plain, warning, error };

	Kind kind = Kind::plain;
	QString text;
};

enum class ImportDestination { files_only, doodad, destructible };

struct ImportChoice {
	QString key;
	QString label;
};

/// The values of a new object (ImportObjectForm). `base` and `category` are ImportChoice keys.
struct ImportObjectValues {
	QString name;
	QString base;
	QString category;
	QString id;
};

/// The object fields of one kind: their first values and what can be picked.
struct ImportObjectContent {
	ImportObjectValues values;
	QList<ImportChoice> bases;
	QList<ImportChoice> categories;
};

/// What does not change while the dialog is open.
struct ImportDialogContent {
	QString file_name;
	/// The line below the name, for example "From C:\...".
	QString source;
	/// Not empty for a model that is already in the game or the map: nothing is copied, "Files only" is off, no files are listed and this
	/// text is shown.
	QString no_copy_hint;
	QString model_folder = QStringLiteral("war3mapImported");
	/// The folders the model folder box offers.
	QStringList folders;
	QString map_folder;
	ImportObjectContent doodad;
	ImportObjectContent destructible;
};

/// What the caller decides again after every change.
struct ImportDialogStatus {
	QList<ImportNote> notes;
	QString footer;
	bool can_import = false;
	/// Not empty: the object's ID is marked bad with this tool tip.
	QString id_error;
};

/// The "New doodad" / "New destructible" group: name, base object, category and ID.
class ImportObjectForm : public QGroupBox {
  public:
	enum class Field { name, base, category, id };

	explicit ImportObjectForm(QWidget* parent = nullptr);

	/// `kind` is "doodad" or "destructible". Reports nothing through `edited`.
	void show_object(const QString& kind, const ImportObjectContent& content);
	/// Sets the category and ID without reporting them through `edited`.
	void set_defaults(const QString& category, const QString& id);
	ImportObjectValues values() const;
	/// Marks the ID field and sets the icon's tooltip; empty removes the mark.
	void set_id_error(const QString& message);
	void set_note_visible(bool visible);
	QWidget* id_field() const;
	/// Puts `value` into a field's widget, as picking or typing it would. False when a box has no such choice.
	bool set_value(Field field, const QString& value);

	/// A value was changed by the user (or through set_value).
	std::function<void(Field)> edited;

  private:
	QLineEdit* name;
	QComboBox* base;
	QComboBox* category;
	QLineEdit* id;
	QAction* id_error_icon;
	QLabel* note;
	bool filling = false;
};

class ImportToMapDialog : public QDialog {
  public:
	/// A destination the content does not allow ("Files only" for a model that is not copied) becomes "New doodad". The file table is
	/// empty and Import is off until set_files and set_status are called.
	ImportToMapDialog(ImportDialogContent content, ImportDestination start, QWidget* parent = nullptr);

	ImportDestination destination() const;
	void set_destination(ImportDestination destination);
	/// The values in the object form (of the chosen kind).
	ImportObjectValues object_values() const;
	/// The model folder as typed. Empty for a dialog that copies nothing.
	QString model_folder() const;
	void set_files(const QList<ImportFileRow>& files);
	void set_status(const ImportDialogStatus& status);
	QPushButton* import_button() const {
		return accept_button;
	}
	QWidget* id_field() const;
	/// QA: sets a widget as the user would. False when the dialog has no such widget or choice.
	bool set_object_value(ImportObjectForm::Field field, const QString& value);
	bool set_model_folder(const QString& folder);
	bool choose_action(int row, ImportFileRow::Action action);
	/// QA: what the dialog shows, one line each.
	QStringList qa_describe() const;

	/// The destination or an object value changed: call set_status.
	std::function<void()> changed;
	/// The model folder text has settled on a new value.
	std::function<void()> folder_changed;
	/// An action was picked for a file row. Called from the event loop, so the table may be rebuilt.
	std::function<void(const QString& key, ImportFileRow::Action action)> action_chosen;
	/// The category and ID of a new object copied from `base`.
	std::function<std::pair<QString, QString>(ImportDestination destination, const QString& base)> base_defaults;
	/// Import was pressed. The dialog stays open until the caller accepts it.
	std::function<void()> accept_requested;

  protected:
	void changeEvent(QEvent* event) override;

  private:
	/// What the user did to the object fields of one kind.
	struct ObjectState {
		ImportObjectContent content;
		/// Set once the user picked it: a new base object no longer changes it.
		bool category_chosen = false;
		bool id_typed = false;
	};

	void show_destination(ImportDestination destination);
	void object_edited(ImportObjectForm::Field field);
	ObjectState& object_state(ImportDestination destination);
	void apply_status();
	/// The muted colour of the Source column, which style sheets cannot set per item.
	void refresh_colors();
	/// A dialog without a file table is as high as its content.
	void fit_height();

	ImportDialogContent shown;
	ImportDialogStatus status;
	QList<ImportFileRow> rows;
	std::array<ObjectState, 2> objects;
	ImportDestination current = ImportDestination::files_only;

	QRadioButton* files_only;
	QRadioButton* new_doodad;
	QRadioButton* new_destructible;
	QLabel* hint;
	ImportObjectForm* object_form;
	QComboBox* folder = nullptr;
	QTimer* folder_timer = nullptr;
	QTreeWidget* file_table = nullptr;
	QWidget* notes_box;
	QVBoxLayout* notes_layout;
	QLabel* footer_label;
	QPushButton* accept_button = nullptr;
};
