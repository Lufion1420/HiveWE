#include "model_browser_panel.h"

#include "model_thumbnail_cache.h"

#include <QAbstractTableModel>
#include <QApplication>
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QEvent>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPixmap>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollBar>
#include <QSet>
#include <QSettings>
#include <QSplitter>
#include <QStackedWidget>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QTabBar>
#include <QTimer>
#include <QToolButton>
#include <QTreeView>
#include <QTreeWidget>
#include <QVBoxLayout>

#include "hivewe.h"
#include "theme.h"

import std;
import Hierarchy;
import ModelCatalog;
import ModelFolder;
import TileAnimation;

namespace fs = std::filesystem;

namespace {
	constexpr int thumbnail_role = Qt::UserRole + 1;
	constexpr int folder_role = Qt::UserRole + 2;
	constexpr int failed_role = Qt::UserRole + 3;
	constexpr int thumbnail_row_height = 58;
	constexpr int thumbnail_side = 52;
	constexpr int max_recent_folders = 8;

	// Game tree keys besides the category labels ("" is "All models").
	const QString game_models_key = "*models";
	const QString game_effects_key = "*effects";

	QString native(const fs::path& path) {
		return QDir::toNativeSeparators(QString::fromStdWString(path.wstring()));
	}

	QString number(const std::size_t value) {
		return QLocale().toString(static_cast<qulonglong>(value));
	}

	/// Every game model the old Browse Models window listed, through the Hierarchy, sorted by category and then by path.
	ModelFolderScan list_game_models() {
		std::vector<std::string> game_files;
		for (const auto& source : game_category_sources) {
			auto names = hierarchy.game_data.find_files(std::string(source.glob));
			game_files.insert(game_files.end(), std::make_move_iterator(names.begin()), std::make_move_iterator(names.end()));
		}
		ModelCatalog catalog = build_model_catalog({}, game_files);
		std::vector<std::pair<std::string, ModelEntry>> keyed;
		keyed.reserve(catalog.entries.size());
		for (auto& entry : catalog.entries) {
			keyed.emplace_back(model_catalog_key(utf8_from_path(entry.path)), std::move(entry));
		}
		std::ranges::sort(keyed, [](const auto& a, const auto& b) { return std::tie(a.second.category, a.first) < std::tie(b.second.category, b.first); });
		ModelFolderScan scan;
		for (auto& [key, entry] : keyed) {
			scan.models.push_back(std::move(entry));
		}
		return scan;
	}

	/// The category and kind a Game tree key stands for.
	std::pair<std::optional<ModelCategory>, std::optional<ModelKind>> game_filter(const QString& key) {
		if (key == game_models_key) {
			return { std::nullopt, ModelKind::Model };
		}
		if (key == game_effects_key) {
			return { std::nullopt, ModelKind::Effect };
		}
		for (int i = 0; i < static_cast<int>(ModelCategory::Map); ++i) {
			const auto category = static_cast<ModelCategory>(i);
			if (key == QString::fromUtf8(model_category_label(category).data())) {
				return { category, std::nullopt };
			}
		}
		return { std::nullopt, std::nullopt };
	}

	/// `text` with every word (split at spaces and zero-width spaces) wider than `width` elided in its middle.
	QString fit_long_words(const QString& text, const QFontMetrics& metrics, const int width) {
		if (width <= 0) {
			return text;
		}
		QString result;
		QString word;
		const auto flush = [&] {
			result += metrics.horizontalAdvance(word) > width ? metrics.elidedText(word, Qt::ElideMiddle, width) : word;
			word.clear();
		};
		for (const QChar c : text) {
			if (c.isSpace() || c == QChar(0x200B)) {
				flush();
				result += c;
			} else {
				word += c;
			}
		}
		flush();
		return result;
	}

	/// A one-line label in `width`: its longest word loses its middle first, so "Search All of <long name>" keeps "Search All of".
	QString fit_label(const QString& text, const QFontMetrics& metrics, const int width) {
		if (width <= 0 || metrics.horizontalAdvance(text) <= width) {
			return text;
		}
		QStringList words = text.split(' ');
		const auto longest = std::ranges::max_element(words, {}, [&](const QString& word) { return metrics.horizontalAdvance(word); });
		const int rest = metrics.horizontalAdvance(text) - metrics.horizontalAdvance(*longest);
		*longest = metrics.elidedText(*longest, Qt::ElideMiddle, std::max(0, width - rest));
		return metrics.elidedText(words.join(' '), Qt::ElideRight, width);
	}

	void draw_failed_mark(QPainter* painter, const QRect& rect, const QWidget* widget) {
		const QStyle* style = widget ? widget->style() : QApplication::style();
		const int side = 14;
		const QRect icon(rect.right() - side - 4, rect.top() + (rect.height() - side) / 2, side, side);
		style->standardIcon(QStyle::SP_MessageBoxWarning, nullptr, widget).paint(painter, icon);
	}

	/// A thumbnail with the file name and its folder below it.
	class ThumbnailRowDelegate : public QStyledItemDelegate {
	  public:
		using QStyledItemDelegate::QStyledItemDelegate;

		void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
			QStyleOptionViewItem opt = option;
			initStyleOption(&opt, index);
			const QString name = opt.text;
			opt.text.clear();
			QStyle* style = opt.widget ? opt.widget->style() : QApplication::style();
			style->drawControl(QStyle::CE_ItemViewItem, &opt, painter, opt.widget);

			const bool selected = opt.state & QStyle::State_Selected;
			const QRect thumb(opt.rect.left() + 5, opt.rect.top() + (opt.rect.height() - thumbnail_side) / 2, thumbnail_side, thumbnail_side);
			const int left = thumb.right() + 9;
			const int width = std::max(0, opt.rect.right() - 12 - left);

			painter->save();
			painter->setRenderHint(QPainter::SmoothPixmapTransform);
			painter->drawPixmap(thumb, index.data(thumbnail_role).value<QPixmap>());

			const int middle = opt.rect.top() + opt.rect.height() / 2;
			painter->setFont(opt.font);
			painter->setPen(opt.palette.color(selected ? QPalette::HighlightedText : QPalette::Text));
			painter->drawText(QRect(left, middle - 18, width, 16), Qt::AlignVCenter | Qt::AlignLeft,
				QFontMetrics(opt.font).elidedText(name, Qt::ElideMiddle, width));

			QFont small = opt.font;
			if (small.pixelSize() > 0) {
				small.setPixelSize(small.pixelSize() - 1);
			} else {
				small.setPointSizeF(small.pointSizeF() - 1.0);
			}
			painter->setFont(small);
			painter->setPen(opt.palette.color(selected ? QPalette::HighlightedText : QPalette::PlaceholderText));
			painter->drawText(QRect(left, middle + 2, width, 16), Qt::AlignVCenter | Qt::AlignLeft,
				QFontMetrics(small).elidedText(index.data(folder_role).toString(), Qt::ElideMiddle, width));
			painter->restore();
		}

		QSize sizeHint(const QStyleOptionViewItem&, const QModelIndex&) const override {
			return { 0, thumbnail_row_height };
		}
	};

	/// The compact list's name column, with a warning mark on the right for a model that could not be read.
	class CompactNameDelegate : public QStyledItemDelegate {
	  public:
		using QStyledItemDelegate::QStyledItemDelegate;

		void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
			const bool failed = index.data(failed_role).toBool();
			QStyleOptionViewItem opt = option;
			if (failed) {
				opt.rect.adjust(0, 0, -20, 0);
			}
			QStyledItemDelegate::paint(painter, opt, index);
			if (failed) {
				draw_failed_mark(painter, option.rect, option.widget);
			}
		}
	};
} // namespace

/// The listed models: those that pass the tree selection, the check boxes and the search.
class FolderModelListModel : public QAbstractTableModel {
  public:
	using QAbstractTableModel::QAbstractTableModel;

	ModelThumbnailCache* cache = nullptr;
	QSet<QString> failed; // models the Model Editor could not read

	/// `hierarchy_paths`: the rows are Hierarchy paths (Game, Map), else absolute paths below `new_root` (Folder).
	void show(const fs::path& new_root, const bool hierarchy_paths, const std::vector<ModelEntry>& models, const std::vector<std::size_t>& indices) {
		beginResetModel();
		rows.clear();
		row_of.clear();
		rows.reserve(indices.size());
		for (const std::size_t i : indices) {
			const fs::path& relative = models[i].path;
			// A model inside an effect pack is listed in the folder of its pack.
			const fs::path parent = listing_folder(models[i]);
			Row row;
			row.path = QString::fromStdWString(hierarchy_paths ? relative.generic_wstring() : (new_root / relative).generic_wstring());
			row.name = native(listing_name(models[i]));
			row.folder = native(parent);
			row.top_folder = parent.empty() ? QString() : native(*parent.begin());
			row_of.insert(row.path, static_cast<int>(rows.size()));
			rows.push_back(std::move(row));
		}
		endResetModel();
	}

	QString path_at(const int row) const {
		return row >= 0 && row < static_cast<int>(rows.size()) ? rows[row].path : QString();
	}

	int row_for_path(const QString& path) const {
		return row_of.value(path, -1);
	}

	int row_for_name(const QString& name) const {
		for (std::size_t i = 0; i < rows.size(); ++i) {
			if (rows[i].name.compare(name, Qt::CaseInsensitive) == 0) {
				return static_cast<int>(i);
			}
		}
		return -1;
	}

	bool is_failed(const QString& path) const {
		return failed.contains(path) || (cache && cache->failed(path));
	}

	void row_changed(const QString& path) {
		if (const int row = row_for_path(path); row >= 0) {
			emit dataChanged(index(row, 0), index(row, 1));
		}
	}

	int rowCount(const QModelIndex& parent = {}) const override {
		return parent.isValid() ? 0 : static_cast<int>(rows.size());
	}

	int columnCount(const QModelIndex& parent = {}) const override {
		return parent.isValid() ? 0 : 2;
	}

	QVariant data(const QModelIndex& index, const int role) const override {
		if (!index.isValid() || index.row() >= static_cast<int>(rows.size())) {
			return {};
		}
		const Row& row = rows[index.row()];
		switch (role) {
			case Qt::DisplayRole:
				return index.column() == 0 ? row.name : row.top_folder;
			case Qt::ToolTipRole:
				return QDir::toNativeSeparators(row.path);
			case folder_role:
				return row.folder;
			case failed_role:
				return is_failed(row.path);
			case thumbnail_role: {
				if (cache) {
					if (const QPixmap frame = cache->animated_pixmap(row.path); !frame.isNull()) {
						return frame;
					}
				}
				const QPixmap pixmap = cache ? cache->pixmap(row.path) : QPixmap();
				return pixmap.isNull() ? ModelThumbnailCache::placeholder(is_failed(row.path)) : pixmap;
			}
			default:
				return {};
		}
	}

	QVariant headerData(const int section, const Qt::Orientation orientation, const int role) const override {
		if (orientation == Qt::Horizontal && role == Qt::DisplayRole) {
			return section == 0 ? QStringLiteral("Name") : QStringLiteral("Folder");
		}
		return {};
	}

  private:
	struct Row {
		QString path;
		QString name;
		QString folder;
		QString top_folder;
	};
	std::vector<Row> rows;
	QHash<QString, int> row_of;
};

/// One source's models: a walked folder (Folder, Map) or the game's model list (Game).
struct ModelBrowserPanel::Listing {
	/// The folder walked (Folder, Map). Empty for Game.
	fs::path root;
	/// The rows are Hierarchy paths (Game, Map), not files below `root`.
	bool hierarchy_paths = false;
	/// Folder: the chosen folder does not exist.
	bool missing = false;
	ModelFolderScan scan;
	/// The tree entry to select once the walk is done.
	QString reselect;
	std::atomic<bool> cancel = false;
	std::atomic<std::size_t> found = 0;
	/// Last, so it is destroyed first: it waits for the worker, which uses the members above.
	std::future<ModelFolderScan> running;

	bool done() const {
		return !missing && !running.valid();
	}

	~Listing() {
		cancel = true;
	}
};

ModelBrowserPanel::ModelBrowserPanel(QWidget* parent) : QWidget(parent) {
	setObjectName("modelBrowser");

	sources = new QTabBar;
	sources->setObjectName("modelBrowserSources");
	sources->setExpanding(false);
	sources->setDocumentMode(true);
	sources->addTab("Folder");
	sources->addTab("Game");
	sources->addTab("Map");
	sources->setTabToolTip(0, "Models in a folder on disk and its subfolders");
	sources->setTabToolTip(1, "The game's models");
	sources->setTabToolTip(2, "The models imported into the open map");

	folder_box = new QComboBox;
	folder_box->setObjectName("modelBrowserFolder");
	// A combo box is as wide as its longest item unless told otherwise.
	folder_box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
	folder_box->setMinimumContentsLength(8);
	folder_box->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
	folder_box->setToolTip("Recent folders");
	folder_box->installEventFilter(this);

	const auto tool_button = [](const QString& name, const QString& tooltip) {
		auto* button = new QToolButton;
		button->setObjectName(name);
		button->setToolTip(tooltip);
		button->setIconSize(QSize(16, 16));
		button->setMinimumSize(24, 24);
		button->setAutoRaise(true);
		return button;
	};
	choose_button = tool_button("modelBrowserChooseFolder", "Choose a folder");
	refresh_button = tool_button("modelBrowserRefresh", "Read the folder again");

	folder_row = new QWidget;
	auto* folder_layout = new QHBoxLayout(folder_row);
	folder_layout->setContentsMargins(0, 0, 0, 0);
	folder_layout->setSpacing(3);
	folder_layout->addWidget(folder_box, 1);
	folder_layout->addWidget(choose_button);
	folder_layout->addWidget(refresh_button);

	tree = new QTreeWidget;
	tree->setObjectName("modelBrowserFolders");
	tree->setColumnCount(2);
	tree->header()->hide();
	tree->header()->setStretchLastSection(false);
	tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
	tree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
	tree->setIndentation(16);
	tree->setIconSize(QSize(14, 14));
	tree->setUniformRowHeights(true);
	tree->setTextElideMode(Qt::ElideMiddle);
	tree->installEventFilter(this);

	search = new QLineEdit;
	search->setObjectName("modelBrowserSearch");
	search->setPlaceholderText("Search Models");
	search->setClearButtonEnabled(true);

	thumbnails_button = tool_button("modelBrowserThumbnails", "Thumbnails");
	compact_button = tool_button("modelBrowserCompact", "Compact list");
	auto* modes = new QButtonGroup(this);
	for (QToolButton* button : { thumbnails_button, compact_button }) {
		button->setCheckable(true);
		modes->addButton(button);
	}

	auto* search_row = new QHBoxLayout;
	search_row->setSpacing(3);
	search_row->addWidget(search, 1);
	search_row->addWidget(thumbnails_button);
	search_row->addWidget(compact_button);

	subfolders = new QCheckBox("Include subfolders");
	subfolders->setObjectName("modelBrowserSubfolders");
	subfolders->setChecked(true);
	underscore = new QCheckBox("Show _ folders");
	underscore->setObjectName("modelBrowserUnderscore");
	underscore->setToolTip("Folders whose name starts with _ (backups, builds)");

	option_row = new QWidget;
	auto* option_layout = new QHBoxLayout(option_row);
	option_layout->setContentsMargins(0, 0, 0, 0);
	option_layout->setSpacing(14);
	option_layout->addWidget(subfolders);
	option_layout->addWidget(underscore);
	option_layout->addStretch(1);

	progress = new QProgressBar;
	progress->setObjectName("modelBrowserProgress");
	progress->setRange(0, 0); // busy: the number of models is not known before the walk ends
	progress->setTextVisible(false);
	progress->setMaximumHeight(6);
	progress->hide();

	list_model = new FolderModelListModel(this);
	list = new QTreeView;
	list->setObjectName("modelBrowserList");
	list->setModel(list_model);
	list->setRootIsDecorated(false);
	list->setIndentation(0);
	list->setItemsExpandable(false);
	list->setUniformRowHeights(true);
	list->setAllColumnsShowFocus(true);
	list->setSelectionBehavior(QAbstractItemView::SelectRows);
	list->setSelectionMode(QAbstractItemView::SingleSelection);
	list->setEditTriggers(QAbstractItemView::NoEditTriggers);
	list->setTextElideMode(Qt::ElideMiddle);
	list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
	list->verticalScrollBar()->setSingleStep(20);
	list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	list->header()->setStretchLastSection(false);
	list->header()->setSectionResizeMode(0, QHeaderView::Stretch);
	list->header()->setSectionResizeMode(1, QHeaderView::Fixed);
	list->header()->resizeSection(1, 64);
	list->header()->setHighlightSections(false);
	list->header()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
	list->installEventFilter(this);

	// The message shown instead of the list (no folder, nothing found, no match).
	auto* message = new QWidget;
	message->setObjectName("modelBrowserMessage");
	auto* message_layout = new QVBoxLayout(message);
	message_layout->setContentsMargins(12, 12, 12, 12);
	message_layout->setSpacing(6);
	message_title = new QLabel;
	message_title->setObjectName("modelBrowserMessageTitle");
	message_title->setAlignment(Qt::AlignCenter);
	message_title->setWordWrap(true);
	QFont bold = message_title->font();
	bold.setBold(true);
	message_title->setFont(bold);
	message_body = new QLabel;
	message_body->setObjectName("modelBrowserMessageText");
	message_body->setAlignment(Qt::AlignCenter);
	message_body->setWordWrap(true);
	// Names and searched text can be long words: the message is clipped rather than widening the panel.
	message_title->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
	message_body->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
	auto* button_row = new QHBoxLayout;
	button_row->addStretch(1);
	for (int i = 0; i < 2; ++i) {
		message_buttons[i] = new QPushButton;
		message_buttons[i]->setObjectName(QString("modelBrowserMessageButton%1").arg(i + 1));
		connect(message_buttons[i], &QPushButton::clicked, this, [this, i] {
			if (const auto action = message_actions[i]) { // a copy: the action can replace the message
				action();
			}
		});
		button_row->addWidget(message_buttons[i]);
	}
	button_row->addStretch(1);
	message_layout->addStretch(1);
	message_layout->addWidget(message_title);
	message_layout->addWidget(message_body);
	message_layout->addSpacing(6);
	message_layout->addLayout(button_row);
	message_layout->addStretch(1);

	list_stack = new QStackedWidget;
	list_stack->addWidget(list);
	list_stack->addWidget(message);
	list_stack->installEventFilter(this); // the message's long words are fitted to its width

	auto* lower = new QWidget;
	auto* lower_layout = new QVBoxLayout(lower);
	lower_layout->setContentsMargins(0, 0, 0, 0);
	lower_layout->setSpacing(5);
	lower_layout->addLayout(search_row);
	lower_layout->addWidget(option_row);
	lower_layout->addWidget(progress);
	lower_layout->addWidget(list_stack, 1);

	auto* splitter = new QSplitter(Qt::Vertical);
	splitter->setObjectName("modelBrowserSplitter");
	splitter->setChildrenCollapsible(false);
	splitter->setHandleWidth(6);
	splitter->addWidget(tree);
	splitter->addWidget(lower);
	splitter->setStretchFactor(0, 0);
	splitter->setStretchFactor(1, 1);
	splitter->setSizes({ 250, 450 });

	status = new QLabel;
	status->setObjectName("modelBrowserStatus");
	status->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed); // the text is elided, it never widens the panel
	status->installEventFilter(this);

	auto* layout = new QVBoxLayout(this);
	layout->setContentsMargins(4, 4, 4, 4);
	layout->setSpacing(5);
	layout->addWidget(sources);
	layout->addWidget(folder_row);
	layout->addWidget(splitter, 1);
	layout->addWidget(status);

	scan_timer = new QTimer(this);
	scan_timer->setInterval(30);
	connect(scan_timer, &QTimer::timeout, this, &ModelBrowserPanel::poll_scan);

	connect(sources, &QTabBar::currentChanged, this, [this](const int index) { set_source(static_cast<Source>(index)); });
	connect(choose_button, &QToolButton::clicked, this, &ModelBrowserPanel::choose_folder);
	connect(refresh_button, &QToolButton::clicked, this, [this] {
		// Files may have been repaired or replaced: forget what failed, here, in the thumbnails and in the preview.
		list_model->failed.clear();
		if (cache) {
			cache->forget();
		}
		emit reload_requested();
		if (source == Source::Folder && listing()) {
			set_folder(QString::fromStdWString(listing()->root.wstring()));
		} else if (source == Source::Map) {
			listings[static_cast<int>(Source::Map)].reset();
			start_map_listing();
		}
		apply_filter(); // also the Game source, whose list is not read again: the cleared marks and thumbnails are drawn afresh
	});
	connect(folder_box, &QComboBox::activated, this, [this](const int index) {
		const QString chosen = folder_box->itemData(index).toString();
		if (!chosen.isEmpty()) {
			set_folder(chosen);
		}
	});
	connect(tree, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* current) {
		if (current && listing() && listing()->done()) {
			tree_selection[static_cast<int>(source)] = tree_key(current);
			save_settings();
		}
		apply_filter();
	});
	connect(search, &QLineEdit::textChanged, this, [this] { apply_filter(); });
	connect(subfolders, &QCheckBox::toggled, this, [this] {
		save_settings();
		apply_filter();
	});
	connect(underscore, &QCheckBox::toggled, this, [this] {
		save_settings();
		refresh_tree();
		apply_filter();
	});
	connect(thumbnails_button, &QToolButton::clicked, this, [this] { set_thumbnail_list(true); });
	connect(compact_button, &QToolButton::clicked, this, [this] { set_thumbnail_list(false); });
	list->viewport()->installEventFilter(this);
	// The selection, not the current index: a view that gets focus makes its first row current without the user choosing it.
	connect(list->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this] {
		const QModelIndexList rows = list->selectionModel()->selectedRows();
		if (rows.isEmpty()) {
			return;
		}
		const QString path = list_model->path_at(rows.front().row());
		update_status();
		if (path != selected) {
			selected = path;
			emit model_selected(path);
		}
		if (thumbnail_timer) {
			thumbnail_timer->start(60); // the selected tile animates first
		}
	});
	// A click on the model already selected shows it again (the selection does not change, so the handler above stays quiet): its
	// preview tab may have been closed since.
	connect(list, &QTreeView::clicked, this, [this](const QModelIndex& index) {
		const QString path = list_model->path_at(index.row());
		if (!path.isEmpty() && path == selected) {
			emit model_selected(path);
		}
	});
	// Enter or a double click: show the selected model (again, if its preview was closed) and keep it in a tab.
	connect(list, &QTreeView::activated, this, [this](const QModelIndex& index) {
		if (const QString path = list_model->path_at(index.row()); !path.isEmpty() && path == selected) {
			emit model_selected(path);
		}
		emit keep_requested();
	});
	list->setContextMenuPolicy(Qt::CustomContextMenu);
	connect(list, &QWidget::customContextMenuRequested, this, [this](const QPoint& position) {
		const QModelIndex index = list->indexAt(position);
		if (!index.isValid()) {
			return;
		}
		list->setCurrentIndex(index); // selects, and so previews, the row the menu is for
		if (QMenu* menu = create_model_menu(index.row())) {
			menu->setAttribute(Qt::WA_DeleteOnClose);
			menu->popup(list->viewport()->mapToGlobal(position));
		}
	});

	thumbnail_timer = new QTimer(this);
	thumbnail_timer->setSingleShot(true);
	connect(thumbnail_timer, &QTimer::timeout, this, &ModelBrowserPanel::request_thumbnails);
	// Scrolling pauses the animated tiles; the request that settles it picks the new visible set.
	connect(list->verticalScrollBar(), &QScrollBar::valueChanged, this, [this] {
		scrolling = true;
		if (cache) {
			cache->pause_animation();
		}
		thumbnail_timer->start(60);
	});

	tree_selection[static_cast<int>(Source::Game)] = "Units"; // what most people come for, as in the old Browse Models window
	fill_folder_box();
	set_thumbnail_list(true);
	refresh_theme();
	update_controls();
	update_view_state();
	update_status();
}

ModelBrowserPanel::~ModelBrowserPanel() = default;

std::unique_ptr<QSettings> ModelBrowserPanel::settings() const {
	if (!settings_file.isEmpty()) {
		return std::make_unique<QSettings>(settings_file, QSettings::IniFormat);
	}
	if (HiveWE::qa_offscreen) {
		return nullptr; // never the user's settings
	}
	return std::make_unique<QSettings>();
}

void ModelBrowserPanel::save_settings() const {
	if (restoring) {
		return;
	}
	const auto store = settings();
	if (!store) {
		return;
	}
	store->beginGroup("ModelBrowser");
	store->setValue("source", static_cast<int>(source));
	store->setValue("folder", recent_folders.value(0));
	store->setValue("recentFolders", recent_folders);
	store->setValue("folderTree", tree_selection[static_cast<int>(Source::Folder)]);
	store->setValue("gameTree", tree_selection[static_cast<int>(Source::Game)]);
	store->setValue("mapTree", tree_selection[static_cast<int>(Source::Map)]);
	store->setValue("thumbnails", thumbnails_button->isChecked());
	store->setValue("subfolders", subfolders->isChecked());
	store->setValue("underscoreFolders", underscore->isChecked());
	store->endGroup();
}

void ModelBrowserPanel::restore_settings() {
	const auto store = settings();
	if (!store) {
		return;
	}
	restoring = true;
	store->beginGroup("ModelBrowser");
	const int stored_source = std::clamp(store->value("source", 0).toInt(), 0, 2);
	const QString folder = store->value("folder").toString();
	recent_folders = store->value("recentFolders").toStringList();
	recent_folders.removeAll(QString());
	while (recent_folders.size() > max_recent_folders) {
		recent_folders.removeLast();
	}
	tree_selection[static_cast<int>(Source::Folder)] = store->value("folderTree").toString();
	tree_selection[static_cast<int>(Source::Game)] = store->value("gameTree", "Units").toString();
	tree_selection[static_cast<int>(Source::Map)] = store->value("mapTree").toString();
	const bool thumbnails = store->value("thumbnails", true).toBool();
	{
		const QSignalBlocker block_subfolders(subfolders);
		const QSignalBlocker block_underscore(underscore);
		subfolders->setChecked(store->value("subfolders", true).toBool());
		underscore->setChecked(store->value("underscoreFolders", false).toBool());
	}
	store->endGroup();

	set_thumbnail_list(thumbnails);
	if (!folder.isEmpty()) {
		set_folder(folder);
	} else {
		fill_folder_box();
	}
	set_source(static_cast<Source>(stored_source));
	restoring = false;
}

void ModelBrowserPanel::choose_folder() {
	const QString current = recent_folders.value(0);
	const QString chosen = QFileDialog::getExistingDirectory(window(), "Choose Model Folder", current);
	if (!chosen.isEmpty()) {
		set_folder(chosen);
	}
}

void ModelBrowserPanel::add_recent(const QString& folder) {
	for (qsizetype i = recent_folders.size(); i-- > 0;) {
		if (QDir::cleanPath(recent_folders[i]).compare(folder, Qt::CaseInsensitive) == 0) {
			recent_folders.removeAt(i);
		}
	}
	recent_folders.prepend(folder);
	while (recent_folders.size() > max_recent_folders) {
		recent_folders.removeLast();
	}
}

void ModelBrowserPanel::fill_folder_box() {
	const QSignalBlocker blocker(folder_box);
	folder_box->clear();
	if (recent_folders.isEmpty()) {
		folder_box->addItem("No folder chosen");
	}
	for (const QString& folder : recent_folders) {
		const QString shown = QDir::toNativeSeparators(folder);
		folder_box->addItem(shown, folder);
		folder_box->setItemData(folder_box->count() - 1, shown, Qt::ToolTipRole);
	}
	folder_box->setCurrentIndex(0);
	elide_labels();
}

void ModelBrowserPanel::set_folder(const QString& path) {
	const QString clean = QDir::cleanPath(path);
	const fs::path root = fs::path(clean.toStdWString());
	auto& slot = listings[static_cast<int>(Source::Folder)];
	if (!restoring && (!slot || slot->root != root)) {
		tree_selection[static_cast<int>(Source::Folder)].clear(); // another folder: start at its root
	}

	slot.reset(); // cancels a running walk and waits for it
	slot = std::make_unique<Listing>();
	slot->root = root;
	slot->reselect = tree_selection[static_cast<int>(Source::Folder)];
	add_recent(clean);
	fill_folder_box();

	std::error_code ec;
	if (!fs::is_directory(root, ec)) {
		slot->missing = true;
	} else {
		Listing* running = slot.get();
		slot->running = std::async(std::launch::async, [running] {
			// A folder the user picked also lists the models inside its effect packs.
			return scan_model_folder(running->root, &running->cancel, &running->found, true);
		});
		scan_timer->start();
	}
	save_settings();

	if (source != Source::Folder) {
		set_source(Source::Folder);
		return;
	}
	build_tree();
}

void ModelBrowserPanel::start_map_listing() {
	auto& slot = listings[static_cast<int>(Source::Map)];
	slot = std::make_unique<Listing>();
	slot->hierarchy_paths = true;
	slot->reselect = tree_selection[static_cast<int>(Source::Map)];
	slot->root = hierarchy.map_directory;
	std::error_code ec;
	if (slot->root.empty() || !fs::is_directory(slot->root, ec)) {
		return; // nothing imported: an empty, finished listing
	}
	Listing* running = slot.get();
	slot->running = std::async(std::launch::async, [running] {
		ModelFolderScan scan = scan_model_folder(running->root, &running->cancel, &running->found);
		keep_map_models(scan);
		return scan;
	});
	scan_timer->start();
}

void ModelBrowserPanel::start_game_listing() {
	auto& slot = listings[static_cast<int>(Source::Game)];
	slot = std::make_unique<Listing>();
	slot->hierarchy_paths = true;
	slot->reselect = tree_selection[static_cast<int>(Source::Game)];
	try {
		slot->scan = list_game_models();
	} catch (const std::exception& e) {
		slot->scan.error = e.what();
	}
}

void ModelBrowserPanel::set_source(const Source new_source) {
	source = new_source;
	{
		const QSignalBlocker blocker(sources);
		sources->setCurrentIndex(static_cast<int>(source));
	}
	if (!listing() && source == Source::Map) {
		start_map_listing();
	} else if (!listing() && source == Source::Game) {
		start_game_listing();
	}
	save_settings();
	build_tree();
}

void ModelBrowserPanel::poll_scan() {
	bool still_running = false;
	for (int i = 0; i < static_cast<int>(listings.size()); ++i) {
		Listing* each = listings[i].get();
		if (!each || !each->running.valid()) {
			continue;
		}
		if (each->running.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
			still_running = true;
			continue;
		}
		each->scan = each->running.get();
		if (i == static_cast<int>(source)) {
			build_tree();
		}
	}
	if (!still_running) {
		scan_timer->stop();
	}
	update_status();
}

void ModelBrowserPanel::build_tree() {
	{
		const QSignalBlocker blocker(tree);
		tree->clear();
	}
	Listing* current = listing();
	update_controls();
	if (!current || !current->done()) {
		apply_filter();
		return;
	}

	{
		const QSignalBlocker blocker(tree);
		if (source == Source::Game) {
			const auto add = [this](const QString& text, const QString& key) {
				auto* item = new QTreeWidgetItem(tree, { text });
				item->setData(0, Qt::UserRole, key);
				return item;
			};
			add("All models", QString());
			add("Models", game_models_key);
			add("VFX/SFX", game_effects_key);
			for (int i = 0; i < static_cast<int>(ModelCategory::Map); ++i) {
				const QString label = QString::fromUtf8(model_category_label(static_cast<ModelCategory>(i)).data());
				add(label, label);
			}
			tree->setRootIsDecorated(false);
			tree->setCurrentItem(tree->topLevelItem(0));
		} else {
			QString root_name = source == Source::Map ? QString("Map (imported)") : QString::fromStdWString(current->root.filename().wstring());
			if (root_name.isEmpty()) {
				root_name = native(current->root); // a drive root
			}
			auto* root = new QTreeWidgetItem(tree, { root_name });
			root->setData(0, Qt::UserRole, QString());
			root->setToolTip(0, native(current->root));

			// Parents come before their children in the walk.
			QHash<QString, QTreeWidgetItem*> items { { QString(), root } };
			for (const fs::path& relative : current->scan.folders) {
				QTreeWidgetItem* parent = items.value(QString::fromStdWString(relative.parent_path().generic_wstring()), root);
				auto* item = new QTreeWidgetItem(parent, { QString::fromStdWString(relative.filename().wstring()) });
				const QString key = QString::fromStdWString(relative.generic_wstring());
				item->setData(0, Qt::UserRole, key);
				item->setToolTip(0, native(relative));
				items.insert(key, item);
			}
			tree->setRootIsDecorated(true);
			root->setExpanded(true);
			tree->setCurrentItem(root);
		}
	}
	refresh_tree();
	refresh_theme();
	const QString wanted = current->reselect;
	current->reselect.clear();
	if (!wanted.isEmpty() && select_folder(wanted)) {
		return;
	}
	apply_filter();
}

QString ModelBrowserPanel::tree_key(const QTreeWidgetItem* item) const {
	return item ? item->data(0, Qt::UserRole).toString() : QString();
}

void ModelBrowserPanel::refresh_tree() {
	Listing* current = listing();
	if (!current || !current->done() || tree->topLevelItemCount() == 0) {
		return;
	}
	if (source == Source::Game) {
		const auto& models = current->scan.models;
		for (QTreeWidgetItemIterator it(tree); *it; ++it) {
			const auto [category, kind] = game_filter(tree_key(*it));
			(*it)->setText(1, number(filter_model_entries(models, category, "", kind).size()));
			(*it)->setTextAlignment(1, Qt::AlignRight | Qt::AlignVCenter);
		}
		return;
	}
	const auto counts = folder_model_counts(current->scan, underscore->isChecked());
	QTreeWidgetItem* current_hidden = nullptr;
	for (QTreeWidgetItemIterator it(tree); *it; ++it) {
		QTreeWidgetItem* item = *it;
		const fs::path relative(tree_key(item).toStdWString());
		const bool hidden = !underscore->isChecked() && is_underscore_folder(relative);
		item->setHidden(hidden);
		if (hidden && item == tree->currentItem()) {
			current_hidden = item;
		}
		const auto count = counts.find(utf8_from_path(relative));
		item->setText(1, number(count == counts.end() ? 0 : count->second));
		item->setTextAlignment(1, Qt::AlignRight | Qt::AlignVCenter);
	}
	if (current_hidden) {
		tree->setCurrentItem(tree->topLevelItem(0));
	}
}

bool ModelBrowserPanel::select_folder(const QString& relative) {
	const QString wanted = source == Source::Game ? relative : QDir::fromNativeSeparators(relative);
	for (QTreeWidgetItemIterator it(tree); *it; ++it) {
		const bool match = tree_key(*it).compare(wanted, Qt::CaseInsensitive) == 0
			|| (source == Source::Game && (*it)->text(0).compare(wanted, Qt::CaseInsensitive) == 0);
		if (match && !(*it)->isHidden()) {
			tree->setCurrentItem(*it); // filters through currentItemChanged
			tree->scrollToItem(*it);
			return true;
		}
	}
	return false;
}

bool ModelBrowserPanel::select_model(const QString& file_name) {
	return select_row(list_model->row_for_name(file_name));
}

bool ModelBrowserPanel::select_row(const int row) {
	if (row < 0 || row >= list_model->rowCount()) {
		return false;
	}
	list->setCurrentIndex(list_model->index(row, 0));
	list->scrollTo(list_model->index(row, 0), QAbstractItemView::PositionAtCenter);
	thumbnail_timer->start(0);
	return true;
}

int ModelBrowserPanel::selected_row() const {
	const QModelIndexList rows = list->selectionModel()->selectedRows();
	return rows.isEmpty() ? -1 : rows.front().row();
}

void ModelBrowserPanel::set_search(const QString& text) {
	search->setText(text);
}

void ModelBrowserPanel::set_include_subfolders(const bool on) {
	subfolders->setChecked(on);
}

void ModelBrowserPanel::set_show_underscore(const bool on) {
	underscore->setChecked(on);
}

int ModelBrowserPanel::shown_models() const {
	return list_model->rowCount();
}

void ModelBrowserPanel::set_thumbnail_list(const bool thumbnails) {
	(thumbnails ? thumbnails_button : compact_button)->setChecked(true);
	list->setProperty("thumbnails", thumbnails);
	list->style()->unpolish(list);
	list->style()->polish(list);
	QAbstractItemDelegate* previous = list->itemDelegateForColumn(0);
	list->setItemDelegateForColumn(0, thumbnails ? static_cast<QStyledItemDelegate*>(new ThumbnailRowDelegate(list)) : new CompactNameDelegate(list));
	delete previous;
	list->setColumnHidden(1, thumbnails);
	list->setHeaderHidden(thumbnails);
	list->setAlternatingRowColors(!thumbnails);
	list->doItemsLayout();
	if (const QModelIndexList rows = list->selectionModel()->selectedRows(); !rows.isEmpty()) {
		list->scrollTo(rows.front(), QAbstractItemView::PositionAtCenter);
	}
	if (!thumbnails && cache) {
		cache->stop_animation(); // the compact list shows no tiles: release the playing models
	}
	if (thumbnail_timer) {
		thumbnail_timer->start(0);
	}
	save_settings();
}

void ModelBrowserPanel::apply_filter() {
	Listing* current = listing();
	if (cache) {
		cache->pause_animation(); // the request after the new list picks its tiles
	}
	if (!current || !current->done() || !tree->currentItem()) {
		list_model->show({}, false, {}, {});
		update_view_state();
		update_status();
		return;
	}
	const QString key = tree_key(tree->currentItem());
	std::vector<std::size_t> indices;
	if (source == Source::Game) {
		const auto [category, kind] = game_filter(key);
		indices = filter_model_entries(current->scan.models, category, search->text().toStdString(), kind);
	} else {
		indices = filter_folder_models(
			current->scan.models, fs::path(key.toStdWString()), subfolders->isChecked(), underscore->isChecked(), search->text().toStdString()
		);
	}
	if (!cache) {
		// The offscreen QA run keeps the real cache folder untouched and draws every thumbnail itself.
		cache = new ModelThumbnailCache(!HiveWE::qa_offscreen, this);
		list_model->cache = cache;
		connect(cache, &ModelThumbnailCache::thumbnail_ready, this, [this](const QString& ready) { list_model->row_changed(ready); });
		connect(cache, &ModelThumbnailCache::animation_frame, this, [this](const QString& frame) { list_model->row_changed(frame); });
	}
	list_model->show(current->root, current->hierarchy_paths, current->scan.models, indices);
	// Selecting the same model again is not reported (see the selection handler).
	if (const int row = list_model->row_for_path(selected); row >= 0) {
		list->setCurrentIndex(list_model->index(row, 0));
		list->scrollTo(list_model->index(row, 0), QAbstractItemView::PositionAtCenter);
	} else {
		list->scrollToTop();
	}
	update_view_state();
	update_status();
	thumbnail_timer->start(0);
}

void ModelBrowserPanel::show_list() {
	list_stack->setCurrentIndex(0);
}

void ModelBrowserPanel::show_message(const QString& title, const QString& text, const QString& first, std::function<void()> first_action,
	const QString& second, std::function<void()> second_action) {
	message_title_full = title;
	message_body_full = text;
	message_path.clear();
	message_body->setVisible(!text.isEmpty());
	message_labels = { first, second };
	message_actions = { std::move(first_action), std::move(second_action) };
	for (int i = 0; i < 2; ++i) {
		const bool choose = message_labels[i] == "Choose Folder...";
		message_buttons[i]->setIcon(theme::current_is_flat() && choose ? theme::icon("folder") : QIcon());
		// Choose Folder is the primary action of the states that offer it (the accent button of QPushButton:default in the themes).
		message_buttons[i]->setDefault(choose);
		message_buttons[i]->setVisible(!message_labels[i].isEmpty());
	}
	list_stack->setCurrentIndex(1);
	elide_labels();
}

QString ModelBrowserPanel::message_text() const {
	if (list_stack->currentIndex() == 0) {
		return {};
	}
	QString text = message_title_full;
	if (!message_body->isHidden()) {
		text += " / " + (message_path.isEmpty() ? QString() : message_path + ' ') + QString(message_body_full).replace('\n', ' ');
	}
	return text;
}

QString ModelBrowserPanel::primary_button() const {
	for (const QPushButton* button : message_buttons) {
		if (list_stack->currentIndex() == 1 && !button->isHidden() && button->isDefault()) {
			return button->text();
		}
	}
	return {};
}

bool ModelBrowserPanel::tree_shown() const {
	return !tree->isHidden();
}

bool ModelBrowserPanel::press_message_button(const int index) {
	if (list_stack->currentIndex() != 1 || index < 0 || index > 1 || message_buttons[index]->isHidden()) {
		return false;
	}
	message_buttons[index]->click();
	return true;
}

void ModelBrowserPanel::update_view_state() {
	const Listing* current = listing();
	progress->setVisible(current && current->running.valid());
	const auto choose = [this] { choose_folder(); };
	// Without a folder to show there is no tree: the message takes the whole panel (the approved states).
	tree->setVisible(!(source == Source::Folder && (!current || current->missing)));

	if (source == Source::Folder && !current) {
		show_message("No folder chosen", "Pick a folder with .mdx or .mdl files.\nSubfolders are included.", "Choose Folder...", choose);
		return;
	}
	if (source == Source::Folder && current->missing) {
		const QString path = native(current->root);
		show_message("Folder not found", "It was moved, or its drive is not connected.", "Choose Folder...", choose, "Retry", [this, path] {
			set_folder(path);
		});
		// One line above the text, cut at the front as in the folder box: the end of a path says the most.
		message_path = path;
		elide_labels();
		return;
	}
	if (!current || !current->done()) {
		show_list(); // empty until the walk ends; the progress bar runs
		return;
	}
	if (current->scan.models.empty()) {
		if (source == Source::Map) {
			show_message("This map has no imported models", "Add them with the Asset Manager,\nor pick Folder or Game.");
		} else if (source == Source::Game) {
			show_message("No game models found", "The game data could not be listed.");
		} else {
			const QString root_name = tree->topLevelItemCount() > 0 ? tree->topLevelItem(0)->text(0) : native(current->root);
			show_message("No models here", "No .mdx or .mdl files in " + root_name + "\nor its subfolders.");
		}
		return;
	}
	if (list_model->rowCount() > 0 || !tree->currentItem()) {
		show_list();
		return;
	}

	const QTreeWidgetItem* item = tree->currentItem();
	const QString name = item->text(0);
	const bool at_root = item == tree->topLevelItem(0);
	const QString scope = source == Source::Game ? "in " + name : subfolders->isChecked() ? "in " + name + " and its subfolders" : "directly in " + name;
	if (!search->text().isEmpty()) {
		const QString root_name = tree->topLevelItem(0)->text(0);
		show_message(QString("No model matches \"%1\"").arg(search->text()), scope + ".", at_root ? QString() : "Search All of " + root_name, [this] {
			tree->setCurrentItem(tree->topLevelItem(0));
		});
		return;
	}
	if (source != Source::Game && !subfolders->isChecked()) {
		const std::size_t below = filter_folder_models(listing()->scan.models, fs::path(tree_key(item).toStdWString()), true, underscore->isChecked(), "").size();
		if (below > 0) {
			show_message("No models directly in " + name, QString("%1 are in its subfolders.").arg(number(below)), "Include Subfolders", [this] {
				subfolders->setChecked(true);
			});
			return;
		}
	}
	show_message("No models here", source == Source::Game ? "No models in " + name + "." : "No .mdx or .mdl files in " + name + "\nor its subfolders.");
}

void ModelBrowserPanel::update_controls() {
	const Listing* current = listing();
	const bool usable = current && current->done() && !current->scan.models.empty();
	folder_row->setVisible(source == Source::Folder);
	option_row->setVisible(source != Source::Game);
	refresh_button->setEnabled(current != nullptr);
	for (QWidget* widget : std::initializer_list<QWidget*> { search, thumbnails_button, compact_button, subfolders, underscore }) {
		widget->setEnabled(usable);
	}
}

void ModelBrowserPanel::update_status() {
	const Listing* current = listing();
	if (source == Source::Folder && !current) {
		set_status("No folder chosen");
		return;
	}
	if (current && current->missing) {
		set_status("Folder not found");
		return;
	}
	if (current && current->running.valid()) {
		set_status(QString("Scanning... %1 models found").arg(number(current->found.load())));
		return;
	}
	const QTreeWidgetItem* item = tree->currentItem();
	if (!current || !item) {
		set_status(source == Source::Map ? "0 models in Map (imported)" : QString());
		return;
	}
	const std::size_t shown = list_model->rowCount();
	const int row = selected_row();
	const QString key = tree_key(item);
	QString text;
	if (source == Source::Game) {
		const auto [category, kind] = game_filter(key);
		text = QString("%1 models in %2, %3 shown").arg(number(filter_model_entries(current->scan.models, category, "", kind).size()), item->text(0), number(shown));
	} else if (!search->text().isEmpty()) {
		const std::size_t in_folder =
			filter_folder_models(current->scan.models, fs::path(key.toStdWString()), subfolders->isChecked(), underscore->isChecked(), "").size();
		text = QString("%1 of %2 shown").arg(number(shown), number(in_folder));
	} else if (row >= 0) {
		text = QString("%1 of %2 in %3").arg(number(row + 1), number(shown), item->text(0));
	} else {
		text = QString("%1 models in %2").arg(number(shown), item->text(0));
	}
	if (!current->scan.error.empty()) {
		text = "Could not read the whole folder: " + QString::fromLocal8Bit(current->scan.error.c_str());
	}
	// The keys are in the tooltip: the line itself stays as short as in the approved states, so it is not cut in a narrow panel.
	set_status(text, row >= 0 ? QString("Up/Down: browse, Enter: keep tab, Space: play/pause") : QString());
}

void ModelBrowserPanel::set_status(const QString& text, const QString& hint) {
	status_full = text;
	status->setToolTip(hint.isEmpty() ? text : text + '\n' + hint);
	elide_labels();
}

void ModelBrowserPanel::elide_labels() {
	status->setText(status->fontMetrics().elidedText(status_full, Qt::ElideRight, status->width()));

	// The message wraps at spaces; a word too long for a line (a long folder name, a searched text) loses its middle instead of being
	// clipped at both ends, and a button label too wide for the panel loses the middle of its longest word, so its words stay.
	const int text_width = std::max(0, list_stack->width() - 24); // the message's margins
	message_title->setText(fit_long_words(message_title_full, message_title->fontMetrics(), text_width));
	const QString path_line =
		message_path.isEmpty() ? QString() : message_body->fontMetrics().elidedText(message_path, Qt::ElideLeft, text_width) + '\n';
	message_body->setText(path_line + fit_long_words(message_body_full, message_body->fontMetrics(), text_width));
	for (int i = 0; i < 2; ++i) {
		const QPushButton* other = message_buttons[1 - i];
		const int beside = other->isHidden() ? 0 : other->sizeHint().width() + 6;
		message_buttons[i]->setText(fit_label(message_labels[i], message_buttons[i]->fontMetrics(), text_width - beside - 32)); // 32: the padding
	}
	list_stack->widget(1)->layout()->activate(); // the buttons take their new width now, not on the next layout pass
	// The end of a path says the most, so it is cut at the front. 36: the arrow button and the padding.
	const int width = std::max(0, folder_box->width() - 36);
	for (int i = 0; i < folder_box->count(); ++i) {
		const QString full = folder_box->itemData(i).toString();
		if (!full.isEmpty()) {
			folder_box->setItemText(i, folder_box->fontMetrics().elidedText(QDir::toNativeSeparators(full), Qt::ElideLeft, width));
		}
	}
}

/// Asks for the rows in view plus a margin below them. Anything queued earlier is dropped.
void ModelBrowserPanel::request_thumbnails() {
	scrolling = false;
	if (!cache) {
		return;
	}
	const int count = list_model->rowCount();
	if (count == 0 || !thumbnails_button->isChecked() || !isVisible() || list_stack->currentIndex() != 0) {
		cache->request({});
		update_animation();
		return;
	}
	const QRect port = list->viewport()->rect();
	const int first = std::max(0, list->indexAt(QPoint(4, 2)).row());
	const int last = std::min(count - 1, first + port.height() / thumbnail_row_height + 8);
	QStringList paths;
	for (int row = first; row <= last; ++row) {
		paths << list_model->path_at(row);
	}
	cache->request(paths);
	update_animation();
}

void ModelBrowserPanel::update_animation() {
	if (!cache || !animate_browse_tiles) {
		return;
	}
	const QWidget* top = window();
	const bool can_play = thumbnails_button->isChecked() && isVisible() && list_stack->currentIndex() == 0 && !scrolling
		&& !top->isMinimized() && (top->isActiveWindow() || HiveWE::qa_offscreen); // the offscreen QA run never has an active window
	if (!can_play) {
		cache->pause_animation();
		return;
	}
	std::vector<int> visible;
	const QRect port = list->viewport()->rect();
	for (int row = std::max(0, list->indexAt(QPoint(4, 2)).row()); row < list_model->rowCount(); ++row) {
		const QRect rect = list->visualRect(list_model->index(row, 0));
		if (rect.top() > port.bottom()) {
			break;
		}
		if (rect.intersects(port)) {
			visible.push_back(row);
		}
	}
	QStringList paths;
	for (const int row : choose_animated_rows(visible, -1, selected_row(), max_animated_tiles)) {
		paths << list_model->path_at(row);
	}
	cache->animate(paths);
}

bool ModelBrowserPanel::idle() const {
	for (const auto& each : listings) {
		if (each && each->running.valid()) {
			return false;
		}
	}
	return !thumbnail_timer->isActive() && (!cache || cache->pending() == 0);
}

int ModelBrowserPanel::failed_rows() const {
	int count = 0;
	for (int row = 0; row < list_model->rowCount(); ++row) {
		count += list_model->is_failed(list_model->path_at(row));
	}
	return count;
}

int ModelBrowserPanel::animated_tiles() const {
	return cache ? cache->animated_tiles() : 0;
}

QString ModelBrowserPanel::describe_row(const int row) const {
	if (row < 0 || row >= list_model->rowCount()) {
		return {};
	}
	const QModelIndex index = list_model->index(row, 0);
	const QString path = list_model->path_at(row);
	return QString("row %1 name '%2' folder '%3' column '%4' failed %5 thumbnail %6 tooltip '%7'")
		.arg(row)
		.arg(index.data(Qt::DisplayRole).toString(), index.data(folder_role).toString())
		.arg(list_model->index(row, 1).data(Qt::DisplayRole).toString())
		.arg(list_model->is_failed(path) ? 1 : 0)
		.arg(cache && !cache->pixmap(path).isNull() ? 1 : 0)
		.arg(index.data(Qt::ToolTipRole).toString());
}

QString ModelBrowserPanel::thumbnail_key(const int row) const {
	return cache ? cache->key_of(list_model->path_at(row)) : QString();
}

void ModelBrowserPanel::mark_failed(const QString& path) {
	list_model->failed.insert(path);
	list_model->row_changed(path);
}

void ModelBrowserPanel::send_list_key(const int key) {
	QKeyEvent press(QEvent::KeyPress, key, Qt::NoModifier);
	QApplication::sendEvent(list, &press);
	QKeyEvent release(QEvent::KeyRelease, key, Qt::NoModifier);
	QApplication::sendEvent(list, &release);
}

bool ModelBrowserPanel::click_row(const int row, const bool double_click) {
	if (row < 0 || row >= list_model->rowCount() || list_stack->currentIndex() != 0) {
		return false;
	}
	const QModelIndex index = list_model->index(row, 0);
	list->scrollTo(index);
	const QPointF at = list->visualRect(index).center();
	const QPointF global = list->viewport()->mapToGlobal(at);
	// The events a real click delivers to the viewport, sent straight to it (no window message, nothing queued in the system).
	const auto send = [&](const QEvent::Type type, const Qt::MouseButtons buttons) {
		QMouseEvent event(type, at, global, Qt::LeftButton, buttons, Qt::NoModifier);
		QApplication::sendEvent(list->viewport(), &event);
	};
	send(QEvent::MouseButtonPress, Qt::LeftButton);
	send(QEvent::MouseButtonRelease, Qt::NoButton);
	if (double_click) {
		send(QEvent::MouseButtonDblClick, Qt::LeftButton);
		send(QEvent::MouseButtonRelease, Qt::NoButton);
	}
	return true;
}

QMenu* ModelBrowserPanel::create_model_menu(const int row) {
	const QString path = list_model->path_at(row);
	if (path.isEmpty()) {
		return nullptr;
	}
	auto* menu = new QMenu(this);
	menu->setObjectName("modelBrowserMenu");
	const bool flat = theme::current_is_flat();
	// The text after the tab is drawn as the shortcut. Both keys belong to the Model Editor, not to these entries.
	QAction* import_entry = menu->addAction(flat ? theme::icon("import-objects") : QIcon(), "Import to Map...\tCtrl+I");
	import_entry->setEnabled(path.endsWith(".mdx", Qt::CaseInsensitive) && !list_model->is_failed(path));
	connect(import_entry, &QAction::triggered, this, [this, path] { emit import_requested(path); });
	QAction* keep_entry = menu->addAction(flat ? theme::icon("keep-tab") : QIcon(), "Keep Tab\tEnter");
	connect(keep_entry, &QAction::triggered, this, [this] { emit keep_requested(); });
	return menu;
}

QRect ModelBrowserPanel::row_rect(const int row, const QWidget* relative_to) const {
	const QRect rect = list->visualRect(list_model->index(row, 0));
	return { list->viewport()->mapTo(relative_to, rect.topLeft()), rect.size() };
}

bool ModelBrowserPanel::choose_recent_folder(const int index) {
	if (index < 0 || index >= folder_box->count() || folder_box->itemData(index).toString().isEmpty()) {
		return false;
	}
	folder_box->setCurrentIndex(index);
	emit folder_box->activated(index); // what picking the entry from the open drop-down emits
	return true;
}

void ModelBrowserPanel::press_reload() {
	refresh_button->click();
}

void ModelBrowserPanel::stop_work() {
	scan_timer->stop();
	thumbnail_timer->stop();
	for (auto& each : listings) {
		each.reset(); // cancels and waits for the walk
	}
	if (cache) {
		list_model->cache = nullptr;
		delete cache; // waits for its parse workers and releases its animated models
		cache = nullptr;
	}
	list_model->show({}, false, {}, {});
}

void ModelBrowserPanel::refresh_theme() {
	const bool flat = theme::current_is_flat();
	const auto set_icon = [flat](QToolButton* button, const QString& icon, const QString& text) {
		button->setIcon(flat ? theme::icon(icon) : QIcon());
		button->setText(text);
		button->setToolButtonStyle(flat ? Qt::ToolButtonIconOnly : Qt::ToolButtonTextOnly);
	};
	set_icon(choose_button, "folder", "Folder...");
	set_icon(refresh_button, "refresh", "Reload");
	set_icon(thumbnails_button, "view-thumbnails", "Thumbs");
	set_icon(compact_button, "view-compact", "List");

	// One search icon, redrawn on a theme change.
	for (QAction* action : search->findChildren<QAction*>("modelBrowserSearchIcon")) {
		delete action;
	}
	if (flat) {
		search->addAction(theme::icon("search"), QLineEdit::LeadingPosition)->setObjectName("modelBrowserSearchIcon");
	}

	const QIcon folder_icon = flat && source != Source::Game ? theme::icon("folder") : QIcon();
	const QBrush muted = palette().brush(QPalette::PlaceholderText);
	for (QTreeWidgetItemIterator it(tree); *it; ++it) {
		(*it)->setIcon(0, folder_icon);
		(*it)->setForeground(1, muted);
	}
	message_body->setStyleSheet(QString("color: %1;").arg(palette().color(QPalette::PlaceholderText).name()));
}

void ModelBrowserPanel::showEvent(QShowEvent* event) {
	QWidget::showEvent(event);
	if (thumbnail_timer) {
		thumbnail_timer->start(0);
	}
}

void ModelBrowserPanel::hideEvent(QHideEvent* event) {
	if (cache) {
		cache->cancel();
		cache->stop_animation(); // a closed panel keeps no models loaded
	}
	QWidget::hideEvent(event);
}

void ModelBrowserPanel::changeEvent(QEvent* event) {
	QWidget::changeEvent(event);
	if (!thumbnail_timer) {
		return;
	}
	if (event->type() == QEvent::PaletteChange || event->type() == QEvent::StyleChange) {
		refresh_theme();
		elide_labels();
	} else if (event->type() == QEvent::ActivationChange || event->type() == QEvent::WindowStateChange) {
		update_animation(); // pauses while another window is active or the editor is minimized
	}
}

bool ModelBrowserPanel::eventFilter(QObject* watched, QEvent* event) {
	if (!thumbnail_timer) {
		return QWidget::eventFilter(watched, event);
	}
	if (event->type() == QEvent::Resize) {
		if (watched == folder_box || watched == status || watched == list_stack) {
			elide_labels();
		} else if (watched == list->viewport()) {
			thumbnail_timer->start(60); // more or fewer rows fit
		}
	}
	// Space plays or pauses the model; the views would use it to select the current row.
	if (event->type() == QEvent::KeyPress && (watched == list || watched == tree)) {
		const auto* key = static_cast<QKeyEvent*>(event);
		if (key->key() == Qt::Key_Space && key->modifiers() == Qt::NoModifier) {
			if (!key->isAutoRepeat()) {
				emit play_pause_requested();
			}
			return true;
		}
	}
	return QWidget::eventFilter(watched, event);
}
