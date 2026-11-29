#include "import_to_map_dialog.h"

#include <QAction>
#include <QButtonGroup>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QEvent>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollBar>
#include <QTextDocument>
#include <QTimer>
#include <QTreeWidget>

#include "theme.h"

#include <algorithm>
#include <utility>

namespace {
	constexpr int table_width = 640;
	constexpr int action_table_width = 664;
	constexpr int compact_width = 440;
	constexpr int action_row_height = 26;
	/// A model folder is read again this long after the last key.
	constexpr int folder_delay_ms = 300;

	/// A tool tip for text from a file or the map: Qt must not read it as markup.
	QString plain_tooltip(const QString& text) {
		return text.isEmpty() ? QString() : Qt::convertFromPlainText(text);
	}

	/// One line that is cut with "..." instead of widening the dialog.
	class ElidedLabel : public QLabel {
	  public:
		ElidedLabel(const QString& text, const Qt::TextElideMode mode, QWidget* parent = nullptr) : QLabel(text, parent), mode(mode) {
			setTextFormat(Qt::PlainText);
			setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
			setToolTip(plain_tooltip(text));
		}

	  protected:
		void paintEvent(QPaintEvent*) override {
			QPainter painter(this);
			painter.setPen(palette().color(foregroundRole()));
			painter.drawText(rect(), alignment(), fontMetrics().elidedText(text(), mode, width()));
		}

	  private:
		Qt::TextElideMode mode;
	};

	QLabel* muted(QLabel* label) {
		label->setForegroundRole(QPalette::PlaceholderText);
		return label;
	}

	QLabel* wrapped_label(const QString& text) {
		auto* label = new QLabel(text);
		label->setTextFormat(Qt::PlainText);
		label->setWordWrap(true);
		return label;
	}

	/// The state icons carry their own colours, so a selected row must not tint them.
	QIcon state_icon(const QString& name) {
		const QPixmap pixmap = theme::icon(name).pixmap(QSize(16, 16), 2.0);
		QIcon icon;
		icon.addPixmap(pixmap, QIcon::Normal);
		icon.addPixmap(pixmap, QIcon::Selected);
		return icon;
	}

	QString icon_name(const ImportFileRow::Icon icon) {
		switch (icon) {
			case ImportFileRow::Icon::ok:
				return "state-ok";
			case ImportFileRow::Icon::warning:
				return "state-warning";
			case ImportFileRow::Icon::error:
				return "state-error";
			case ImportFileRow::Icon::none:
				break;
		}
		return {};
	}

	QString action_name(const ImportFileRow::Action action) {
		switch (action) {
			case ImportFileRow::Action::rename:
				return "Rename";
			case ImportFileRow::Action::replace:
				return "Replace";
			case ImportFileRow::Action::skip:
				return "Skip";
			case ImportFileRow::Action::none:
				break;
		}
		return "none";
	}

	/// Text without the invisible break marks long paths carry.
	QString unbroken(QString text) {
		return text.remove(QChar(0x200B));
	}
} // namespace

ImportObjectForm::ImportObjectForm(QWidget* parent) : QGroupBox(parent) {
	setObjectName("importObjectForm");

	name = new QLineEdit;
	name->setObjectName("importObjectName");
	base = new QComboBox;
	base->setObjectName("importObjectBase");
	category = new QComboBox;
	category->setObjectName("importObjectCategory");
	for (QComboBox* combo : { base, category }) {
		combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
		combo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
		// There are hundreds of base objects: a list that scrolls, not a popup as high as the screen.
		combo->setMaxVisibleItems(20);
		combo->setStyleSheet("QComboBox { combobox-popup: 0; }");
	}
	id = new QLineEdit;
	id->setObjectName("importObjectId");
	id->setFont(QFont("consolas"));
	id->setFixedWidth(84);
	id->setMaxLength(4);
	id_error_icon = id->addAction(state_icon("state-error"), QLineEdit::TrailingPosition);
	id_error_icon->setVisible(false);

	auto* grid = new QGridLayout;
	grid->setContentsMargins(0, 0, 0, 0);
	grid->setHorizontalSpacing(8);
	grid->setVerticalSpacing(6);
	grid->setColumnMinimumWidth(0, 68);
	grid->setColumnStretch(1, 1);
	grid->addWidget(new QLabel("Name"), 0, 0);
	grid->addWidget(name, 0, 1, 1, 3);
	grid->addWidget(new QLabel("Based on"), 1, 0);
	grid->addWidget(base, 1, 1, 1, 3);
	grid->addWidget(new QLabel("Category"), 2, 0);
	grid->addWidget(category, 2, 1);
	grid->addWidget(new QLabel("ID"), 2, 2);
	grid->addWidget(id, 2, 3);

	note = muted(wrapped_label("Pathing, size and other settings are copied from the base object. 1 variation, shown for every tileset."));

	auto* layout = new QVBoxLayout(this);
	layout->setContentsMargins(10, 6, 10, 9);
	layout->setSpacing(6);
	layout->addLayout(grid);
	layout->addWidget(note);

	const auto report = [this](const Field field) {
		if (!filling && edited) {
			edited(field);
		}
	};
	connect(name, &QLineEdit::textChanged, this, [report] { report(Field::name); });
	connect(base, &QComboBox::currentIndexChanged, this, [report] { report(Field::base); });
	connect(category, &QComboBox::currentIndexChanged, this, [report] { report(Field::category); });
	connect(id, &QLineEdit::textChanged, this, [report] { report(Field::id); });
}

void ImportObjectForm::show_object(const QString& kind, const ImportObjectContent& content) {
	filling = true;
	setTitle("New " + kind);
	name->setText(content.values.name);
	name->setCursorPosition(0);
	base->clear();
	for (const ImportChoice& choice : content.bases) {
		base->addItem(choice.label, choice.key);
	}
	base->setCurrentIndex(base->findData(content.values.base));
	category->clear();
	for (const ImportChoice& choice : content.categories) {
		category->addItem(choice.label, choice.key);
	}
	category->setCurrentIndex(category->findData(content.values.category));
	id->setText(content.values.id);
	filling = false;
}

void ImportObjectForm::set_defaults(const QString& new_category, const QString& new_id) {
	filling = true;
	category->setCurrentIndex(category->findData(new_category));
	id->setText(new_id);
	filling = false;
}

ImportObjectValues ImportObjectForm::values() const {
	return { name->text(), base->currentData().toString(), category->currentData().toString(), id->text() };
}

void ImportObjectForm::set_id_error(const QString& message) {
	const bool bad = !message.isEmpty();
	id_error_icon->setVisible(bad);
	id_error_icon->setToolTip(plain_tooltip(message));
	id->setToolTip(message);
	// The Object Editor's mark for a bad ID, which every theme shows. Set only on a change: this runs on every key.
	const QString style = bad ? "QLineEdit { border: 1px solid #e74c3c; }" : "";
	if (id->styleSheet() != style) {
		id->setStyleSheet(style);
	}
}

void ImportObjectForm::set_note_visible(const bool visible) {
	note->setVisible(visible);
}

QWidget* ImportObjectForm::id_field() const {
	return id;
}

bool ImportObjectForm::set_value(const Field field, const QString& value) {
	switch (field) {
		case Field::name:
			name->setText(value);
			return true;
		case Field::id:
			// As typing: a longer text is cut to the 4 characters the field takes.
			id->setText(value);
			return true;
		case Field::base:
		case Field::category: {
			QComboBox* box = field == Field::base ? base : category;
			const int index = box->findData(value);
			if (index < 0) {
				return false;
			}
			box->setCurrentIndex(index);
			return true;
		}
	}
	return false;
}

ImportToMapDialog::ImportToMapDialog(ImportDialogContent content, const ImportDestination start, QWidget* parent)
	: QDialog(parent), shown(std::move(content)) {
	setWindowTitle("Import to Map");
	setObjectName("importToMapDialog");
	objects[0].content = shown.doodad;
	objects[1].content = shown.destructible;

	const bool copies = shown.no_copy_hint.isEmpty();

	auto* layout = new QVBoxLayout(this);
	layout->setContentsMargins(11, 11, 11, 11);
	layout->setSpacing(8);

	auto* head = new QVBoxLayout;
	head->setSpacing(3);
	auto* title = new ElidedLabel(shown.file_name, Qt::ElideMiddle);
	title->setObjectName("importFileName");
	QFont title_font = title->font();
	title_font.setBold(true);
	title->setFont(title_font);
	auto* source = new ElidedLabel(shown.source, Qt::ElideMiddle);
	source->setObjectName("importSource");
	muted(source);
	head->addWidget(title);
	head->addWidget(source);
	layout->addLayout(head);

	auto* destination_box = new QGroupBox("Import as");
	destination_box->setObjectName("importDestination");
	auto* destination_layout = new QVBoxLayout(destination_box);
	destination_layout->setContentsMargins(10, 6, 10, 9);
	destination_layout->setSpacing(6);
	files_only = new QRadioButton("Files only");
	files_only->setObjectName("importFilesOnly");
	files_only->setEnabled(copies);
	new_doodad = new QRadioButton("New doodad");
	new_doodad->setObjectName("importNewDoodad");
	new_destructible = new QRadioButton("New destructible");
	new_destructible->setObjectName("importNewDestructible");
	auto* radios = new QHBoxLayout;
	radios->setSpacing(22);
	auto* group = new QButtonGroup(this);
	for (QRadioButton* radio : { files_only, new_doodad, new_destructible }) {
		group->addButton(radio);
		radios->addWidget(radio);
	}
	radios->addStretch(1);
	destination_layout->addLayout(radios);
	hint = muted(wrapped_label({}));
	hint->setObjectName("importHint");
	destination_layout->addWidget(hint);
	layout->addWidget(destination_box);

	object_form = new ImportObjectForm;
	object_form->edited = [this](const ImportObjectForm::Field field) { object_edited(field); };
	layout->addWidget(object_form);

	if (copies) {
		auto* folder_layout = new QHBoxLayout;
		folder_layout->setContentsMargins(0, 0, 0, 0);
		folder_layout->setSpacing(8);
		folder = new QComboBox;
		folder->setObjectName("importModelFolder");
		folder->setEditable(true);
		folder->setInsertPolicy(QComboBox::NoInsert);
		folder->setCompleter(nullptr); // a completer would change the typed text to an existing folder
		folder->addItems(shown.folders);
		folder->setCurrentText(shown.model_folder);
		folder->lineEdit()->setPlaceholderText("Top of the map folder");
		folder->setFixedWidth(190);
		folder->setToolTip("The map folder the model is copied into");
		auto* map_folder = new ElidedLabel("Map folder: " + shown.map_folder, Qt::ElideMiddle);
		map_folder->setObjectName("importMapFolder");
		map_folder->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
		muted(map_folder);
		folder_layout->addWidget(new QLabel("Model folder"));
		folder_layout->addWidget(folder);
		folder_layout->addWidget(map_folder, 1);
		layout->addLayout(folder_layout);

		folder_timer = new QTimer(this);
		folder_timer->setSingleShot(true);
		folder_timer->setInterval(folder_delay_ms);
		connect(folder, &QComboBox::editTextChanged, this, [this] { folder_timer->start(); });
		connect(folder_timer, &QTimer::timeout, this, [this] {
			if (folder_changed) {
				folder_changed();
			}
		});

		file_table = new QTreeWidget;
		file_table->setObjectName("importFiles");
		file_table->setColumnCount(4);
		file_table->setHeaderLabels({ "Path in map", "Source", "State", "Action" });
		file_table->setRootIsDecorated(false);
		file_table->setIndentation(0);
		file_table->setItemsExpandable(false);
		file_table->setUniformRowHeights(true);
		file_table->setAlternatingRowColors(true);
		file_table->setSelectionBehavior(QAbstractItemView::SelectRows);
		file_table->setSelectionMode(QAbstractItemView::SingleSelection);
		file_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
		file_table->setTextElideMode(Qt::ElideMiddle);
		file_table->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
		file_table->setIconSize(QSize(14, 14));
		QHeaderView* header = file_table->header();
		header->setStretchLastSection(false);
		header->setSectionsMovable(false);
		header->setHighlightSections(false);
		header->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
		header->setSectionResizeMode(0, QHeaderView::Stretch);
		for (int column = 1; column < 4; ++column) {
			header->setSectionResizeMode(column, QHeaderView::Fixed);
		}
		file_table->setColumnHidden(3, true);
		layout->addWidget(file_table, 1);
	}

	notes_box = new QWidget;
	notes_layout = new QVBoxLayout(notes_box);
	notes_layout->setContentsMargins(0, 0, 0, 0);
	notes_layout->setSpacing(8);
	notes_box->hide();
	layout->addWidget(notes_box);

	auto* footer = new QHBoxLayout;
	footer->setContentsMargins(0, 2, 0, 0);
	footer->setSpacing(6);
	footer_label = new ElidedLabel({}, Qt::ElideRight);
	footer_label->setObjectName("importFooter");
	muted(footer_label);
	auto* buttons = new QDialogButtonBox;
	accept_button = buttons->addButton("Import", QDialogButtonBox::AcceptRole);
	accept_button->setObjectName("importAccept");
	accept_button->setEnabled(false);
	buttons->addButton(QDialogButtonBox::Cancel)->setObjectName("importCancel");
	footer->addWidget(footer_label, 1);
	footer->addWidget(buttons);
	layout->addLayout(footer);

	connect(buttons, &QDialogButtonBox::accepted, this, [this] {
		if (folder_timer) {
			folder_timer->stop(); // the caller reads the folder as it is now
		}
		if (accept_requested) {
			accept_requested();
		}
	});
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
	connect(files_only, &QRadioButton::toggled, this, [this](const bool on) {
		if (on) {
			show_destination(ImportDestination::files_only);
		}
	});
	connect(new_doodad, &QRadioButton::toggled, this, [this](const bool on) {
		if (on) {
			show_destination(ImportDestination::doodad);
		}
	});
	connect(new_destructible, &QRadioButton::toggled, this, [this](const bool on) {
		if (on) {
			show_destination(ImportDestination::destructible);
		}
	});

	if (copies) {
		resize(table_width, 690);
	}
	set_destination(!copies && start == ImportDestination::files_only ? ImportDestination::doodad : start);
	accept_button->setDefault(true);
	accept_button->setFocus();
}

ImportDestination ImportToMapDialog::destination() const {
	return current;
}

void ImportToMapDialog::set_destination(const ImportDestination destination) {
	QRadioButton* radio = destination == ImportDestination::files_only ? files_only
		: destination == ImportDestination::doodad                     ? new_doodad
																	   : new_destructible;
	if (!radio->isEnabled()) {
		return;
	}
	if (radio->isChecked()) {
		show_destination(destination);
	} else {
		radio->setChecked(true); // shows it
	}
}

ImportObjectValues ImportToMapDialog::object_values() const {
	return current == ImportDestination::files_only ? ImportObjectValues {} : object_form->values();
}

QString ImportToMapDialog::model_folder() const {
	return folder ? folder->currentText() : QString();
}

QWidget* ImportToMapDialog::id_field() const {
	return object_form->id_field();
}

ImportToMapDialog::ObjectState& ImportToMapDialog::object_state(const ImportDestination destination) {
	return objects[destination == ImportDestination::destructible ? 1 : 0];
}

void ImportToMapDialog::show_destination(const ImportDestination destination) {
	current = destination;

	const bool object = destination != ImportDestination::files_only;
	if (object) {
		object_form->show_object(destination == ImportDestination::doodad ? "doodad" : "destructible", object_state(destination).content);
	}
	object_form->setVisible(object);

	const QString text = !shown.no_copy_hint.isEmpty() ? shown.no_copy_hint
		: object                                        ? QString()
														: QString("For triggers and abilities. No object is created.");
	hint->setText(text);
	hint->setVisible(!text.isEmpty());

	// What the caller said about the other kind does not hold for this one.
	status.id_error.clear();
	status.can_import = false;
	apply_status();
	if (changed) {
		changed();
	}
}

void ImportToMapDialog::object_edited(const ImportObjectForm::Field field) {
	if (current == ImportDestination::files_only) {
		return;
	}
	ObjectState& state = object_state(current);
	state.content.values = object_form->values();
	if (field == ImportObjectForm::Field::category) {
		state.category_chosen = true;
	} else if (field == ImportObjectForm::Field::id) {
		state.id_typed = true;
	} else if (field == ImportObjectForm::Field::base && base_defaults) {
		const auto [category, id] = base_defaults(current, state.content.values.base);
		if (!state.category_chosen) {
			state.content.values.category = category;
		}
		if (!state.id_typed) {
			state.content.values.id = id;
		}
		object_form->set_defaults(state.content.values.category, state.content.values.id);
	}
	if (changed) {
		changed();
	}
}

void ImportToMapDialog::set_files(const QList<ImportFileRow>& files) {
	rows = files;
	if (!file_table) {
		return;
	}
	const bool has_actions = std::ranges::any_of(rows, [](const ImportFileRow& row) { return row.action != ImportFileRow::Action::none; });
	const bool first = file_table->topLevelItemCount() == 0;
	const int scrolled = file_table->verticalScrollBar()->value();
	const int selected = file_table->indexOfTopLevelItem(file_table->currentItem());
	file_table->clear();
	file_table->setColumnHidden(3, !has_actions);

	const QFontMetrics metrics = file_table->fontMetrics();
	int state_width = has_actions ? 112 : 128;
	for (const ImportFileRow& row : rows) {
		state_width = std::max(state_width, metrics.horizontalAdvance(row.state) + 38); // the icon and the cell's padding
	}
	QHeaderView* header = file_table->header();
	header->resizeSection(1, has_actions ? 96 : 100);
	header->resizeSection(2, state_width);
	header->resizeSection(3, 98);

	for (const ImportFileRow& row : rows) {
		auto* item = new QTreeWidgetItem(file_table, { row.path, row.source.isEmpty() ? QString("-") : row.source, row.state });
		const QString tip = plain_tooltip(row.detail.isEmpty() ? row.path : row.path + "\n" + row.detail);
		item->setToolTip(0, tip);
		item->setToolTip(2, tip);
		if (row.icon != ImportFileRow::Icon::none) {
			item->setIcon(2, state_icon(icon_name(row.icon)));
		}
		if (!has_actions) {
			continue;
		}
		item->setSizeHint(0, QSize(0, action_row_height));
		if (row.action == ImportFileRow::Action::none) {
			continue;
		}
		auto* choice = new QComboBox;
		choice->setObjectName("importAction");
		for (const ImportFileRow::Action action : { ImportFileRow::Action::rename, ImportFileRow::Action::replace, ImportFileRow::Action::skip }) {
			if (action != ImportFileRow::Action::rename || row.can_rename) {
				choice->addItem(action_name(action), static_cast<int>(action));
			}
		}
		choice->setCurrentIndex(choice->findData(static_cast<int>(row.action)));
		connect(choice, &QComboBox::currentIndexChanged, this, [this, choice, key = row.key] {
			const auto action = static_cast<ImportFileRow::Action>(choice->currentData().toInt());
			// Later: the answer rebuilds the table, which deletes this box.
			QTimer::singleShot(0, this, [this, key, action] {
				if (action_chosen) {
					action_chosen(key, action);
				}
			});
		});
		auto* cell = new QWidget;
		auto* cell_layout = new QHBoxLayout(cell);
		cell_layout->setContentsMargins(4, 2, 6, 2);
		cell_layout->addWidget(choice);
		file_table->setItemWidget(item, 3, cell);
	}

	if (first && has_actions) {
		resize(action_table_width, 748);
	} else if (has_actions && width() < action_table_width) {
		resize(action_table_width, height());
	}
	if (selected >= 0 && selected < file_table->topLevelItemCount()) {
		file_table->setCurrentItem(file_table->topLevelItem(selected));
	}
	file_table->doItemsLayout();
	file_table->verticalScrollBar()->setValue(scrolled);
	refresh_colors();
}

void ImportToMapDialog::set_status(const ImportDialogStatus& new_status) {
	status = new_status;
	apply_status();
}

void ImportToMapDialog::apply_status() {
	while (QLayoutItem* item = notes_layout->takeAt(0)) {
		delete item->widget();
		delete item;
	}
	for (const ImportNote& note : status.notes) {
		auto* line = new QWidget(notes_box);
		auto* line_layout = new QHBoxLayout(line);
		line_layout->setContentsMargins(0, 0, 0, 0);
		line_layout->setSpacing(6);
		auto* text = wrapped_label(note.text);
		text->setObjectName("importNote");
		if (note.kind == ImportNote::Kind::plain) {
			muted(text);
		} else {
			auto* icon = new QLabel;
			icon->setFixedSize(16, 16);
			const QString name = note.kind == ImportNote::Kind::warning ? "state-warning" : "state-error";
			icon->setPixmap(theme::icon(name).pixmap(QSize(16, 16), devicePixelRatioF()));
			line_layout->addWidget(icon, 0, Qt::AlignTop);
		}
		line_layout->addWidget(text, 1);
		notes_layout->addWidget(line);
		// A child added to a shown widget stays hidden until it is shown.
		line->show();
	}
	notes_box->setVisible(!status.notes.isEmpty());

	footer_label->setText(status.footer);
	footer_label->setToolTip(plain_tooltip(status.footer));

	const bool object = current != ImportDestination::files_only;
	if (object) {
		object_form->set_id_error(status.id_error);
		// With the Action column there is no room for the note (a-dialog-clash).
		object_form->set_note_visible(!std::ranges::any_of(rows, [](const ImportFileRow& row) {
			return row.action != ImportFileRow::Action::none;
		}));
	}
	accept_button->setEnabled(status.can_import && !(object && !status.id_error.isEmpty()));
	if (!file_table) {
		fit_height();
	}
}

void ImportToMapDialog::fit_height() {
	layout()->activate();
	const int height = layout()->hasHeightForWidth() ? layout()->totalHeightForWidth(compact_width) : layout()->totalSizeHint().height();
	resize(compact_width, height);
}

void ImportToMapDialog::refresh_colors() {
	if (!file_table) {
		return;
	}
	const QBrush color = file_table->palette().brush(QPalette::PlaceholderText);
	for (int i = 0; i < file_table->topLevelItemCount(); ++i) {
		file_table->topLevelItem(i)->setForeground(1, color);
	}
}

void ImportToMapDialog::changeEvent(QEvent* event) {
	if (event->type() == QEvent::PaletteChange) {
		refresh_colors();
	}
	QDialog::changeEvent(event);
}

bool ImportToMapDialog::set_object_value(const ImportObjectForm::Field field, const QString& value) {
	return current != ImportDestination::files_only && object_form->set_value(field, value);
}

bool ImportToMapDialog::set_model_folder(const QString& text) {
	if (!folder) {
		return false;
	}
	folder->setEditText(text);
	return true;
}

bool ImportToMapDialog::choose_action(const int row, const ImportFileRow::Action action) {
	if (!file_table || row < 0 || row >= file_table->topLevelItemCount()) {
		return false;
	}
	const QWidget* cell = file_table->itemWidget(file_table->topLevelItem(row), 3);
	auto* choice = cell ? cell->findChild<QComboBox*>("importAction") : nullptr;
	const int index = choice ? choice->findData(static_cast<int>(action)) : -1;
	if (index < 0) {
		return false;
	}
	choice->setCurrentIndex(index);
	return true;
}

QStringList ImportToMapDialog::qa_describe() const {
	QStringList lines;
	static constexpr const char* names[] = { "files only", "new doodad", "new destructible" };
	lines << QString("dialog '%1' %2x%3, name '%4', source '%5'")
				 .arg(windowTitle())
				 .arg(width())
				 .arg(height())
				 .arg(shown.file_name, shown.source);
	lines << QString("destination %1, files only enabled %2, hint '%3'")
				 .arg(names[static_cast<int>(current)])
				 .arg(files_only->isEnabled())
				 .arg(hint->isHidden() ? QString() : unbroken(hint->text()).replace('\n', ' '));
	if (!object_form->isHidden()) {
		const ImportObjectValues values = object_form->values();
		const ImportObjectContent& content = objects[current == ImportDestination::destructible ? 1 : 0].content;
		lines << QString("object name '%1', base '%2', category '%3', id '%4', id error '%5' (%6 bases, %7 categories)")
					 .arg(values.name, values.base, values.category, values.id, status.id_error)
					 .arg(content.bases.size())
					 .arg(content.categories.size());
	}
	if (file_table) {
		lines << QString("model folder '%1', map folder '%2', %3 file rows, action column %4")
					 .arg(model_folder(), shown.map_folder)
					 .arg(file_table->topLevelItemCount())
					 .arg(!file_table->isColumnHidden(3));
		for (qsizetype i = 0; i < rows.size(); ++i) {
			const ImportFileRow& row = rows[i];
			lines << QString("row[%1] '%2' | %3 | %4 | action %5%6 | %7")
						 .arg(i)
						 .arg(row.path, row.source.isEmpty() ? QString("-") : row.source, row.state, action_name(row.action))
						 .arg(row.action != ImportFileRow::Action::none && !row.can_rename ? " (no rename)" : "", row.detail);
		}
	}
	for (const ImportNote& note : status.notes) {
		lines << QString("note %1 '%2'").arg(static_cast<int>(note.kind)).arg(unbroken(note.text));
	}
	lines << QString("footer '%1', Import enabled %2").arg(unbroken(status.footer)).arg(accept_button->isEnabled());
	return lines;
}
