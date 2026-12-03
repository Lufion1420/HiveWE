#include "model_editor.h"

#include "model_editor_glwidget.h"
#include "animation_timeline.h"
#include "model_inspector.h"
#include "model_browser_panel.h"
#include "model_import_bar.h"

#include <QDockWidget>
#include <QStyle>
#include <QObject>
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QSlider>
#include <QTableView>
#include <QTextStream>
#include <QTimer>
#include <QCloseEvent>
#include <QComboBox>
#include <QDesktopServices>
#include <QLabel>
#include <QLocale>
#include <QVBoxLayout>
#include <QToolBar>
#include <QToolButton>
#include <QSettings>
#include <QFileDialog>
#include <QMessageBox>
#include <QMenuBar>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QStatusBar>
#include <QTextDocument>
#include <QUrl>

#include <DockAreaTitleBar.h>
#include <DockAreaTabBar.h>
#include <DockComponentsFactory.h>
#include <DockWidgetTab.h>

#include "browse_models_dialog.h" // qa_working_set_mb for the browser-browse hook
#include "hivewe.h"
#include "theme.h"

import std;
import BinaryReader;
import BinaryWriter;
import Hierarchy;
import MDX;
import GPUTexture;
import ModelFolder;
import PreviewView;
import ResourceManager;
import TileAnimation;
import Utilities;

class CCustomComponentsFactory: public ads::CDockComponentsFactory {
  public:
	using Super = ads::CDockComponentsFactory;

	explicit CCustomComponentsFactory(ModelEditor& model_editor) : Super(), model_editor(model_editor) {}

	ModelEditor& model_editor;

	ads::CDockAreaTitleBar* createDockAreaTitleBar(ads::CDockAreaWidget* dock_area) const override {
		const auto title_bar = new ads::CDockAreaTitleBar(dock_area);

		// Next to the tabs; ModelEditor::refresh_keep_tab shows it while the preview tab is on top.
		const auto keep = new QToolButton(title_bar);
		keep->setObjectName("modelKeepTab");
		keep->setToolTip("Keep this preview as a normal tab (Enter in the Model Browser)");
		keep->setText("Keep Tab");
		keep->setIconSize(QSize(16, 16));
		keep->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
		keep->setAutoRaise(true);
		keep->hide();

		const int index = title_bar->indexOf(title_bar->tabBar());
		title_bar->insertWidget(index + 1, keep);

		QObject::connect(keep, &QToolButton::clicked, &model_editor, [editor = &model_editor] {
			editor->keep_preview_tab();
		});

		return title_bar;
	}
};

/// A read the Model Browser asked for, running on a worker (load_browser_model touches neither GL nor Qt).
struct ModelEditor::PreviewLoad {
	QString path;
	std::future<std::expected<LoadedModel, std::string>> result;
	QElapsedTimer clock;
	std::shared_ptr<mdx::MDX> model; // filled when done
	ModelTextureSource textures; // of that model, from the same read
	QString error;
};

ModelEditor::~ModelEditor() {
	// The import dialog's handlers use members: it goes while they are still there. A running read is waited for by its future.
	discard_import();
}

ModelEditor::ModelEditor(QWidget* parent) : QMainWindow(parent) {
	setWindowTitle("Model Editor");
	setAttribute(Qt::WA_DeleteOnClose);
	resize(1280, 800);

	// setWindowFlag(Qt::ExpandedClientAreaHint, true);
	// setWindowFlag(Qt::NoTitleBarBackgroundHint, true);
	// setAttribute(Qt::WA_LayoutOnEntireRect, true);

	dock_manager = new ads::CDockManager;
	dock_manager->setStyleSheet("");
	dock_manager->setConfigFlag(ads::CDockManager::DockAreaHasCloseButton, false);
	dock_manager->setConfigFlag(ads::CDockManager::DockAreaHasTabsMenuButton, false);
	dock_manager->setConfigFlag(ads::CDockManager::DockAreaHasUndockButton, false);
	dock_manager->setConfigFlag(ads::CDockManager::DockAreaDynamicTabsMenuButtonVisibility, false);
	dock_manager->setConfigFlag(ads::CDockManager::AlwaysShowTabs, true);

	dock_manager->setComponentsFactory(new CCustomComponentsFactory(*this));

	// The model tabs sit above the view bar and the timeline strip.
	view_bar = new ModelViewBar;
	timeline = new AnimationTimeline;
	auto* central = new QWidget;
	auto* central_layout = new QVBoxLayout(central);
	central_layout->setContentsMargins(0, 0, 0, 0);
	central_layout->setSpacing(0);
	import_bar = new ModelImportBar;
	connect(import_bar, &ModelImportBar::show_object_requested, this, [this] { show_imported_object(); });
	if (HiveWE::qa_offscreen) {
		import_bar->copy_to = [this](const QString& text) { qa_clipboard = text; };
	}
	central_layout->addWidget(import_bar);
	central_layout->addWidget(dock_manager, 1);
	central_layout->addWidget(view_bar);
	central_layout->addWidget(timeline);
	setCentralWidget(central);

	QLabel* image = new QLabel("Pick a model in the Model Browser,<br>or press Open for a single file.");
	image->setObjectName("modelEditorEmpty");
	image->setAlignment(Qt::AlignCenter);

	const auto centraldock_widget = dock_manager->createDockWidget("CentralWidget");
	centraldock_widget->setWidget(image);
	centraldock_widget->setFeature(ads::CDockWidget::NoTab, true);
	dock_area = dock_manager->setCentralWidget(centraldock_widget);

	resources_at_open = resource_manager.snapshot_keys();
	preview_timer = new QTimer(this);
	preview_timer->setInterval(10);
	connect(preview_timer, &QTimer::timeout, this, &ModelEditor::poll_preview_load);

	build_browser();
	build_toolbar();
	build_status_bar();

	inspector = new ModelInspector(this);
	resizeDocks({ browser_dock }, { 320 }, Qt::Horizontal);
	connect(inspector, &ModelInspector::sequence_selected, this, [this](const int index) {
		if (active) {
			active->set_sequence(index);
		}
	});
	connect(inspector, &ModelInspector::geoset_visibility_changed, this, [this](const int geoset, const bool visible) {
		if (active) {
			active->set_geoset_visible(geoset, visible);
		}
	});

	load_view_settings();
	view_bar->set_overlays(view_settings);
	connect(view_bar, &ModelViewBar::view_requested, this, [this](const int view) {
		view_settings.view = view;
		// One setting for the editor: every open model turns to the view and is framed in it.
		for (const auto& widget : model_views) {
			if (widget) {
				widget->set_view(static_cast<PreviewViewKind>(view));
			}
		}
		save_view_settings();
		refresh_view_ui();
	});
	connect(view_bar, &ModelViewBar::overlays_changed, this,
		[this](const bool grid, const bool arrow, const bool figure, const int background) {
			view_settings.grid = grid;
			view_settings.arrow = arrow;
			view_settings.figure = figure;
			view_settings.background = background;
			apply_view_overlays();
			save_view_settings();
		});

	connect(timeline, &AnimationTimeline::play_toggled, this, [this](const bool playing) {
		if (active) {
			active->set_playing(playing);
		}
	});
	connect(timeline, &AnimationTimeline::restart_requested, this, [this] {
		if (active) {
			active->set_frame(active->sequence_start());
		}
	});
	connect(timeline, &AnimationTimeline::frame_scrubbed, this, [this](const double frame) {
		if (active) {
			active->set_frame(frame);
		}
	});
	connect(timeline, &AnimationTimeline::loop_toggled, this, [this](const bool loop) {
		if (active) {
			active->set_loop(loop);
		}
	});
	connect(timeline, &AnimationTimeline::speed_changed, this, [this](const double speed) {
		if (active) {
			active->set_speed(speed);
		}
	});

	// Same convention as the main window: geometry and dock layout in QSettings, never written by --qa-offscreen runs.
	if (!HiveWE::qa_offscreen) {
		const QSettings settings;
		restoreGeometry(settings.value("ModelEditor/geometry").toByteArray());
		restoreState(settings.value("ModelEditor/windowState").toByteArray());
	}

	set_active(nullptr);
	refresh_icons();
	show();
}

void ModelEditor::build_browser() {
	browser = new ModelBrowserPanel;
	browser_dock = new QDockWidget("Model Browser", this);
	browser_dock->setObjectName("dockModelBrowser");
	browser_dock->setWidget(browser);
	addDockWidget(Qt::LeftDockWidgetArea, browser_dock);

	connect(browser, &ModelBrowserPanel::model_selected, this, &ModelEditor::preview_model);
	connect(browser, &ModelBrowserPanel::keep_requested, this, &ModelEditor::keep_selected_preview);
	connect(browser, &ModelBrowserPanel::reload_requested, this, &ModelEditor::reload_preview);
	connect(browser, &ModelBrowserPanel::play_pause_requested, this, &ModelEditor::toggle_playback);
	connect(browser, &ModelBrowserPanel::import_requested, this, &ModelEditor::import_listed_model);
	browser->restore_settings();
}

void ModelEditor::recreate_browser() {
	ModelBrowserPanel* old = browser;
	old->stop_work();
	browser = new ModelBrowserPanel;
	browser->set_settings_file(qa_browser_settings);
	connect(browser, &ModelBrowserPanel::model_selected, this, &ModelEditor::preview_model);
	connect(browser, &ModelBrowserPanel::keep_requested, this, &ModelEditor::keep_selected_preview);
	connect(browser, &ModelBrowserPanel::reload_requested, this, &ModelEditor::reload_preview);
	connect(browser, &ModelBrowserPanel::play_pause_requested, this, &ModelEditor::toggle_playback);
	connect(browser, &ModelBrowserPanel::import_requested, this, &ModelEditor::import_listed_model);
	browser_dock->setWidget(browser);
	old->deleteLater();
	browser->restore_settings();
}

void ModelEditor::build_toolbar() {
	auto* toolbar = addToolBar("Model Editor");
	toolbar->setObjectName("modelEditorToolbar");
	toolbar->setMovable(false);
	toolbar->setIconSize(QSize(20, 20));
	toolbar->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);

	const auto add = [this, toolbar](const QString& text, const QString& icon, const QString& tooltip, const bool with_text) {
		QAction* action = toolbar->addAction(text);
		action->setToolTip(tooltip);
		toolbar_icons.push_back({ action, icon, with_text });
		return action;
	};

	connect(add("Open", "open", "Open a model file or effect pack (.mdx, .mdl or .wmpack)", true), &QAction::triggered, this, [this] { open_file(); });
	QAction* browser_action = browser_dock->toggleViewAction();
	browser_action->setToolTip("Show or hide the Model Browser panel");
	toolbar->addAction(browser_action);
	toolbar_icons.push_back({ browser_action, "model-editor", true });
	toolbar->addSeparator();

	wireframe_action = add("Wireframe", "view-wireframe", "Draw the model as wireframe", false);
	wireframe_action->setCheckable(true);
	connect(wireframe_action, &QAction::toggled, this, [this](const bool on) {
		if (active) {
			active->set_wireframe(on);
		}
	});

	reset_camera_action = add("Reset Camera", "frame-model", "Frame the whole model again", false);
	connect(reset_camera_action, &QAction::triggered, this, [this] {
		if (active) {
			active->reset_camera();
			if (const auto view = active->current_view()) {
				view_settings.view = static_cast<int>(*view); // Game after an orbit by hand
				save_view_settings();
			}
		}
	});
	toolbar->addSeparator();

	edit_mdl_action = add("Edit MDL", "description", "Write the model as MDL to a temporary file and open it", true);
	connect(edit_mdl_action, &QAction::triggered, this, [this] { edit_as_mdl(); });
	save_mdx_action = add("Save to MDX", "save", "Save a copy of the model as MDX", true);
	connect(save_mdx_action, &QAction::triggered, this, [this] { save_as_mdx(); });
	import_action = add("Import to Map...", "import-objects", {}, true);
	import_action->setIconText(import_action->text()); // a tool button drops the "..." otherwise
	import_action->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_I));
	connect(import_action, &QAction::triggered, this, [this] { import_to_map(); });
	toolbar->addSeparator();

	auto* label = new QLabel("Sequence", toolbar);
	label->setObjectName("toolbarLabel");
	toolbar->addWidget(label);
	sequence_box = new QComboBox(toolbar);
	sequence_box->setObjectName("sequenceCombo");
	sequence_box->setMinimumWidth(160);
	sequence_box->setToolTip("Sequence to play");
	toolbar->addWidget(sequence_box);
	connect(sequence_box, &QComboBox::activated, this, [this](const int index) {
		if (active) {
			active->set_sequence(index);
		}
	});
}

void ModelEditor::build_status_bar() {
	const auto add = [this](const QString& tooltip) {
		auto* label = new QLabel(statusBar());
		label->setObjectName("modelStatusItem");
		label->setToolTip(tooltip);
		statusBar()->addPermanentWidget(label);
		return label;
	};
	status_name = add("Model file");
	status_vertices = add("Vertices of the drawn geosets (LOD 0), as in the Info panel");
	status_triangles = add("Triangles of the drawn geosets (LOD 0), as in the Info panel");
	status_bones = add("Bones");
	status_textures = add("Textures the model names that were not found or could not be read");
	status_textures->setStyleSheet("color: #e0a030;");
	status_camera = add("Viewport camera");
	statusBar()->showMessage("Ready");
}

void ModelEditor::refresh_view_ui() {
	int view = view_settings.view;
	if (active && active->mdx) {
		const auto current = active->current_view();
		view = current ? static_cast<int>(*current) : -1;
	}
	view_bar->set_view(view);
	if (view < 0) {
		status_camera->setText("Camera: orbit");
	} else {
		const std::string_view name = preview_view_name(static_cast<PreviewViewKind>(view));
		status_camera->setText("Camera: " + QString::fromUtf8(name.data(), static_cast<qsizetype>(name.size())) + " view");
	}
}

static PreviewOptions preview_options_of(const ModelViewSettings& settings) {
	return { settings.grid, settings.arrow, settings.figure, static_cast<PreviewBackground>(settings.background) };
}

void ModelEditor::apply_view_overlays() {
	for (const auto& widget : model_views) {
		if (widget) {
			widget->set_preview_options(preview_options_of(view_settings));
		}
	}
}

void ModelEditor::load_view_settings() {
	// Same convention as the Model Browser: a --qa-offscreen run never touches the user's settings.
	if (HiveWE::qa_offscreen && qa_browser_settings.isEmpty()) {
		return;
	}
	const std::unique_ptr<QSettings> settings(
		HiveWE::qa_offscreen ? new QSettings(qa_browser_settings, QSettings::IniFormat) : new QSettings);
	const ModelViewSettings defaults;
	const auto view = parse_preview_view(settings->value("ModelEditor/view").toString().toStdString());
	const auto background = parse_preview_background(settings->value("ModelEditor/background").toString().toStdString());
	view_settings.view = view ? static_cast<int>(*view) : defaults.view;
	view_settings.background = background ? static_cast<int>(*background) : defaults.background;
	view_settings.grid = settings->value("ModelEditor/grid", defaults.grid).toBool();
	view_settings.arrow = settings->value("ModelEditor/arrow", defaults.arrow).toBool();
	view_settings.figure = settings->value("ModelEditor/figure", defaults.figure).toBool();
}

void ModelEditor::save_view_settings() const {
	if (HiveWE::qa_offscreen && qa_browser_settings.isEmpty()) {
		return;
	}
	const std::unique_ptr<QSettings> settings(
		HiveWE::qa_offscreen ? new QSettings(qa_browser_settings, QSettings::IniFormat) : new QSettings);
	const auto text = [](const std::string_view value) {
		return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size()));
	};
	settings->setValue("ModelEditor/view", text(preview_view_key(static_cast<PreviewViewKind>(view_settings.view))));
	settings->setValue(
		"ModelEditor/background", text(preview_background_key(static_cast<PreviewBackground>(view_settings.background))));
	settings->setValue("ModelEditor/grid", view_settings.grid);
	settings->setValue("ModelEditor/arrow", view_settings.arrow);
	settings->setValue("ModelEditor/figure", view_settings.figure);
}

void ModelEditor::refresh_icons() {
	const bool flat = theme::current_is_flat();
	for (const auto& [action, icon, with_text] : toolbar_icons) {
		action->setIcon(flat ? theme::icon(icon) : QIcon());
		auto* toolbar = findChild<QToolBar*>("modelEditorToolbar");
		if (auto* button = qobject_cast<QToolButton*>(toolbar ? toolbar->widgetForAction(action) : nullptr)) {
			// Without an icon (old themes) every button needs its text.
			button->setToolButtonStyle(!flat ? Qt::ToolButtonTextOnly : (with_text ? Qt::ToolButtonTextBesideIcon : Qt::ToolButtonIconOnly));
		}
	}
	for (auto* keep : dock_manager->findChildren<QToolButton*>("modelKeepTab")) {
		keep->setIcon(flat ? theme::icon("keep-tab") : QIcon());
	}
}

void ModelEditor::changeEvent(QEvent* event) {
	if (event->type() == QEvent::PaletteChange || event->type() == QEvent::StyleChange) {
		refresh_icons();
	}
	QMainWindow::changeEvent(event);
}

void ModelEditor::closeEvent(QCloseEvent* event) {
	// The window dies later: an import dialog left until then could write into the next map.
	discard_import();
	// Workers read through the Hierarchy: they must be done before a map change, which closes this window first.
	browser->stop_work();
	preview_timer->stop();
	if (preview_loading && preview_loading->result.valid()) {
		preview_loading->result.wait();
	}
	preview_loading.reset();
	preview_queued.clear();
	if (!HiveWE::qa_offscreen) {
		QSettings settings;
		settings.setValue("ModelEditor/geometry", saveGeometry());
		settings.setValue("ModelEditor/windowState", saveState());
	}
	QMainWindow::closeEvent(event);
}

void ModelEditor::set_active(ModelEditorGLWidget* widget) {
	active = widget;
	const bool has_model = widget != nullptr && widget->mdx != nullptr;

	view_bar->setEnabled(has_model);
	refresh_view_ui();
	timeline->setEnabled(has_model);
	sequence_box->setEnabled(has_model);
	for (QAction* action : { wireframe_action, reset_camera_action, edit_mdl_action, save_mdx_action }) {
		action->setEnabled(has_model);
	}
	refresh_import_action();

	{
		const QSignalBlocker blocker(sequence_box);
		sequence_box->clear();
		if (has_model) {
			for (const auto& sequence : widget->mdx->sequences) {
				// The file index is what SetUnitAnimationByIndex takes; the combo's own row can differ (see Sequence::file_index).
				sequence_box->addItem(QString("%1: %2").arg(sequence.file_index).arg(QString::fromStdString(sequence.name)));
			}
		}
	}

	std::vector<bool> hidden;
	if (has_model) {
		hidden.resize(widget->mdx->geosets.size());
		for (std::size_t i = 0; i < hidden.size(); ++i) {
			hidden[i] = !widget->geoset_visible(static_cast<int>(i));
		}
		timeline->set_loop(widget->loop());
		timeline->set_speed(widget->speed());
		timeline->set_playing(widget->playing());
	} else {
		timeline->set_playing(false);
	}
	inspector->set_model(has_model ? widget->mdx : nullptr, std::move(hidden));

	refresh_sequence_ui();
	refresh_status();
}

void ModelEditor::refresh_sequence_ui() {
	if (!active || active->sequence() < 0) {
		timeline->set_range(0.0, 0.0);
		return;
	}
	{
		const QSignalBlocker blocker(sequence_box);
		sequence_box->setCurrentIndex(active->sequence());
	}
	inspector->set_current_sequence(active->sequence());
	timeline->set_range(active->sequence_start(), active->sequence_end());
	timeline->set_frame(active->frame());
}

void ModelEditor::refresh_status() {
	// Missing textures leave the model drawn with placeholders, so this is a mark, not an error.
	QStringList missing;
	if (active && active->mdx && active->mesh) {
		for (std::size_t i = 0; i < active->mesh->textures.size() && i < active->mdx->textures.size(); ++i) {
			if (active->mesh->textures[i]->missing) {
				missing << QString::fromStdWString(active->mdx->textures[i].file_name.wstring());
			}
		}
	}
	status_textures->setText(missing.isEmpty() ? QString() : QString("! %1 textures not found").arg(missing.size()));
	status_textures->setToolTip(missing.join('\n'));
	status_textures->setVisible(!missing.isEmpty());

	if (!active || !active->mdx) {
		statusBar()->showMessage("Ready");
		for (QLabel* label : { status_name, status_vertices, status_triangles, status_bones }) {
			label->clear();
		}
		return;
	}

	const DrawnCounts counts = drawn_counts(*active->mdx);
	const QLocale locale;
	statusBar()->showMessage("Ready");
	status_name->setText(QString::fromStdString(active->mdx->name));
	status_vertices->setText("Vertices " + locale.toString(static_cast<qulonglong>(counts.vertices)));
	status_triangles->setText("Triangles " + locale.toString(static_cast<qulonglong>(counts.triangles)));
	status_bones->setText("Bones " + locale.toString(static_cast<qulonglong>(active->mdx->bones.size())));
}

void ModelEditor::toggle_playback() {
	if (active) {
		active->set_playing(!active->playing());
	}
}

void ModelEditor::edit_as_mdl() {
	if (!active || !active->mdx) {
		return;
	}

	auto mdl = active->mdx->to_mdl();
	QString name = QString::fromStdString(active->mdx->name);
	name.replace(QRegularExpression("[\\\\/:*?\"<>|]"), "_");
	if (name.isEmpty()) {
		name = "model";
	}
	const QString path = QStandardPaths::writableLocation(QStandardPaths::TempLocation) + "/" + name + ".mdl";

	std::ofstream file(fs::path(path.toStdWString()));
	if (file) {
		file.write(mdl.data(), mdl.size());
		file.close();
	}
	if (!file.good()) {
		// Do not hand a truncated file to the user's MDL editor.
		file.close();
		std::error_code ec;
		fs::remove(fs::path(path.toStdWString()), ec);
		QMessageBox::warning(this, "Edit MDL failed", "Could not write " + path);
		return;
	}

	QDesktopServices::openUrl(QUrl::fromLocalFile(path));
}

void ModelEditor::save_as_mdx() {
	if (!active || !active->mdx) {
		return;
	}

	const QString file_name = QFileDialog::getSaveFileName(
		this,
		"Save MDX",
		QStandardPaths::writableLocation(QStandardPaths::TempLocation),
		"MDX (*.mdx *.MDX)"
	);
	if (file_name.isEmpty()) {
		return;
	}

	if (const QString error = write_active_mdx(fs::path(file_name.toStdWString())); !error.isEmpty()) {
		QMessageBox::warning(this, "Error saving MDX file", error);
	}
}

/// Serializes the active model and writes it to `path`. Returns an empty string on success, otherwise the message to show.
QString ModelEditor::write_active_mdx(const fs::path& path) {
	if (!active || !active->mdx) {
		return "No model is open.";
	}

	// Save at the loaded version: a v1800 model keeps its u16 SKIN layout instead of being downgraded to v1200,
	// where the writer refuses bone indices above 255.
	BinaryWriter mdx_data;
	try {
		mdx_data = active->mdx->to_mdx(active->mdx->version);
	} catch (const std::exception& e) {
		return QString("Could not save the model: %1").arg(QString::fromStdString(e.what()));
	}
	std::ofstream file(path, std::ios::binary);
	if (file) {
		file.write(reinterpret_cast<const char*>(mdx_data.buffer.data()), mdx_data.buffer.size());
		file.close();
	}
	if (!file.good()) {
		return "Could not write " + QString::fromStdWString(path.wstring()) + ". The file may be incomplete.";
	}
	return {};
}

void ModelEditor::open_file() {
	const QSettings settings;

	const QString file_name = QFileDialog::getOpenFileName(
		this,
		"Open Model File",
		settings.value("openDirectory", QDir::current().path()).toString(),
		"Models (*.mdx *.mdl *.wmpack);;MDLX (*.mdl *.MDL *.mdx *.MDX);;Effect packs (*.wmpack)"
	);

	open_picked_file(file_name);
}

void ModelEditor::open_picked_file(const QString& file_name) {
	if (file_name.isEmpty()) {
		return;
	}
	open_path(fs::path(file_name.toStdWString()), true);
}

bool ModelEditor::open_path(const fs::path& path, const bool local_file, std::string* error) {
	// By the name alone: a relative one is no file on disk, and the loader refuses it as a bare pack path where that applies.
	if (path.is_absolute() && has_pack_extension(path)) {
		return open_pack_file(path, error);
	}
	return show_model(path, local_file, nullptr, error);
}

/// A message about opening a model. It holds names from files and packs: shown as plain text, with places where a long word may wrap.
static void show_open_message(QWidget* parent, const QString& title, const QString& text) {
	QString breakable;
	int run = 0;
	for (const QChar c : text) {
		breakable += c;
		run = c.isSpace() ? 0 : run + 1;
		if (c == '\\' || c == '/' || c == '_' || (run >= 40 && !c.isHighSurrogate())) {
			breakable += QChar(0x200B);
			run = 0;
		}
	}
	QMessageBox box(QMessageBox::Information, title, breakable, QMessageBox::Ok, parent);
	box.setTextFormat(Qt::PlainText);
	box.exec();
}

bool ModelEditor::open_pack_file(const fs::path& pack, std::string* error) {
	constexpr std::size_t max_pack_tabs = 16;
	constexpr qsizetype listed_failures = 5;
	const QString pack_name = QString::fromStdWString(pack.filename().wstring());
	const auto report = [&](const QString& title, const QString& text) {
		if (error) {
			*error += (error->empty() ? "" : "\n") + text.toStdString();
		} else {
			show_open_message(this, title, text);
		}
	};

	const auto names = list_pack_models(pack);
	if (!names) {
		report("Opening model failed",
			QString("%1 is not a readable effect pack: %2 (%3)")
				.arg(pack_name, QString::fromStdString(names.error().message), QString::fromStdString(names.error().code)));
		return false;
	}
	if (names->empty()) {
		report("Opening model failed", pack_name + " holds no model that can be opened");
		return false;
	}

	const std::size_t tried = std::min(names->size(), max_pack_tabs);
	QStringList failures;
	for (std::size_t i = 0; i < tried; ++i) {
		const std::string& name = (*names)[i];
		std::string why;
		if (!show_model(pack / fs::path(std::u8string(name.begin(), name.end())), true, nullptr, &why)) {
			const QString entry = QString::fromStdString(name);
			const QString reason = QString::fromStdString(why);
			failures << (reason.contains(entry) ? reason : entry + ": " + reason);
		}
	}
	if (!failures.isEmpty()) {
		QString text = QString("Some models of %1 could not be opened:\n\n").arg(pack_name) + failures.mid(0, listed_failures).join('\n');
		if (failures.size() > listed_failures) {
			text += QString("\nand %1 more").arg(failures.size() - listed_failures);
		}
		report("Opening model failed", text);
	}
	if (names->size() > tried) {
		report("Open effect pack",
			QString("%1 the first %2 of %3 models. Open the others from the Model Browser.")
				.arg(failures.isEmpty() ? "Opened" : "Tried")
				.arg(tried)
				.arg(names->size()));
	}
	return static_cast<std::size_t>(failures.size()) < tried;
}

/// For a model inside an effect pack on disk: the tab's title (the entry name) and tool tip ("<pack>\<entry>"). Nothing for any other path.
static std::optional<std::pair<QString, QString>> pack_tab_text(const fs::path& path) {
	if (!path.is_absolute()) {
		return std::nullopt;
	}
	const auto in_pack = resolve_disk_pack_path(path);
	if (!in_pack || !in_pack->has_value()) {
		return std::nullopt;
	}
	const QString entry = QString::fromStdString((*in_pack)->entry);
	QString tool_tip = QString::fromStdWString((*in_pack)->pack.filename().wstring()) + "\\" + entry;
	// A tool tip guesses its format, and the entry name comes from the pack.
	if (Qt::mightBeRichText(tool_tip)) {
		tool_tip = "<qt>" + tool_tip.toHtmlEscaped() + "</qt>";
	}
	return std::pair { entry, tool_tip };
}

/// The italic title of the preview tab (see the themes, ads--CDockWidgetTab[preview="true"]).
static void mark_preview(ads::CDockWidget* dock_tab, const bool preview) {
	QWidget* tab = dock_tab->tabWidget();
	tab->setProperty("preview", preview);
	QList<QWidget*> widgets = tab->findChildren<QWidget*>();
	widgets.prepend(tab);
	for (QWidget* widget : widgets) {
		widget->style()->unpolish(widget);
		widget->style()->polish(widget);
	}
	tab->updateGeometry();
}


/// The message over a preview tab's view (loading, unreadable), made on first use. Empty text hides it.
static void set_view_message(ModelEditorGLWidget* widget, const QString& html) {
	auto* label = widget->findChild<QLabel*>("modelViewMessage");
	if (!label) {
		if (html.isEmpty()) {
			return;
		}
		label = new QLabel(widget);
		label->setObjectName("modelViewMessage");
		label->setAlignment(Qt::AlignCenter);
		label->setWordWrap(true);
		label->setTextFormat(Qt::RichText);
		label->setAttribute(Qt::WA_TransparentForMouseEvents);
		// The view's background is dark in every theme (ModelEditorGLWidget), so the text colour is fixed too.
		label->setStyleSheet("color: #e6e6e6; background: transparent;");
		auto* layout = new QVBoxLayout(widget); // the layout keeps the label over the whole view
		layout->addWidget(label);
	}
	label->setText(html);
	label->setVisible(!html.isEmpty());
}

void ModelEditor::preview_model(const QString& path) {
	if (path.isEmpty()) {
		return;
	}
	if (path != preview_wanted) {
		keep_when_shown = false; // Enter was meant for the model picked before
		import_when_shown = false;
	}
	preview_wanted = path;
	// A model already kept in a tab is shown there; nothing is read again.
	if (ads::CDockWidget* kept = tab_showing(path)) {
		preview_queued.clear();
		kept->setAsCurrentTab();
		return;
	}
	if (preview_loading) {
		preview_queued = path; // the latest pick wins; the running read is dropped when it ends
		return;
	}
	if (preview_tab && preview_path == path) {
		preview_tab->setAsCurrentTab();
		return;
	}
	start_preview_load(path);
}

void ModelEditor::start_preview_load(const QString& path) {
	preview_loading = std::make_unique<PreviewLoad>();
	preview_loading->path = path;
	preview_loading->clock.start();
	preview_loading->result = std::async(std::launch::async, [file = fs::path(path.toStdWString())] { return load_browser_model(file); });
	preview_timer->start();
}

void ModelEditor::poll_preview_load() {
	if (!preview_loading) {
		preview_timer->stop();
		return;
	}
	PreviewLoad& load = *preview_loading;
	if (load.result.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
		// A quick read shows no message at all.
		if (load.clock.elapsed() >= 150 && preview_tab) {
			const QString name = QString::fromStdWString(fs::path(load.path.toStdWString()).filename().wstring());
			set_view_message(qobject_cast<ModelEditorGLWidget*>(preview_tab->widget()), "<b>Loading " + name.toHtmlEscaped() + "</b>");
			statusBar()->showMessage("Loading...");
		}
		return;
	}
	auto result = load.result.get();
	if (result) {
		load.model = std::move(result->mdx);
		load.textures = std::move(result->textures);
	} else {
		load.error = QString::fromStdString(result.error());
	}
	const std::unique_ptr<PreviewLoad> done = std::move(preview_loading);
	preview_timer->stop();

	if (!preview_queued.isEmpty() && preview_queued != done->path) {
		reread_when_done = false; // the newer pick is read now anyway
		preview_model(std::exchange(preview_queued, QString())); // a newer pick: this read is dropped
		return;
	}
	preview_queued.clear();
	if (preview_wanted != done->path) {
		// A model kept in a tab was picked while this one was read: that tab stays in front, the read is dropped.
		reread_when_done = false;
		if (!done->model) {
			browser->mark_failed(done->path);
		}
		return;
	}
	show_preview(*done);
	if (std::exchange(reread_when_done, false) && !preview_path.isEmpty()) {
		start_preview_load(preview_path); // Reload was pressed while this read ran: it may have read the old file
	}
}

void ModelEditor::keep_selected_preview() {
	if (preview_loading || !preview_queued.isEmpty()) {
		// The preview still shows the model picked before: keep the selected one once it is shown.
		keep_when_shown = preview_wanted == (preview_queued.isEmpty() ? preview_loading->path : preview_queued);
		return;
	}
	if (preview_tab && preview_path == preview_wanted) {
		keep_preview_tab();
	}
}

void ModelEditor::reload_preview() {
	if (preview_loading) {
		reread_when_done = true;
		return;
	}
	// Only while the preview shows the selection: a kept tab in front stays in front.
	if (preview_tab && !preview_path.isEmpty() && preview_wanted == preview_path) {
		start_preview_load(preview_path);
	}
}

void ModelEditor::show_preview(PreviewLoad& load) {
	const fs::path file(load.path.toStdWString());
	const QString name = QString::fromStdWString(file.filename().wstring());
	const auto pack_text = pack_tab_text(file);
	const QString title = pack_text ? pack_text->first : name;

	// load.textures is the source the model was read with: its folder or its pack, none for map and game models.
	ModelEditorGLWidget* widget = nullptr;
	if (preview_tab) {
		widget = qobject_cast<ModelEditorGLWidget*>(preview_tab->widget());
		widget->set_model(load.model, load.textures);
		preview_tab->setWindowTitle(title);
	} else {
		widget = new ModelEditorGLWidget(nullptr, load.model, false, load.textures);
		preview_tab = create_tab(widget, title);
		mark_preview(preview_tab, true);
		dock_manager->addDockWidget(ads::CenterDockWidgetArea, preview_tab, dock_area);
	}
	preview_tab->setTabToolTip(pack_text ? pack_text->second : QString());
	preview_tab->setProperty("modelPath", load.path);
	preview_path = load.path;

	// "Stand" first, one-shot effects loop, and every model is framed afresh.
	widget->set_wireframe(wireframe_action->isChecked());
	widget->set_loop(true);
	widget->set_playing(true);
	if (load.model) {
		std::vector<SequenceCandidate> candidates;
		for (const mdx::Sequence& sequence : load.model->sequences) {
			candidates.push_back({ sequence.name, true });
		}
		widget->set_sequence(preferred_preview_sequence(candidates)); // ignored when there is none
	}
	widget->set_view(static_cast<PreviewViewKind>(view_settings.view));

	if (load.model) {
		set_view_message(widget, {});
	} else {
		set_view_message(widget,
			QString("<p style='font-size:22px'>&#9888;</p><p><b>%1<br>is not a readable model</b></p><p>%2</p><p>Press Down for the next model.</p>")
				.arg(name.toHtmlEscaped(), load.error.toHtmlEscaped()));
	}

	preview_tab->setAsCurrentTab();
	set_active(widget);
	refresh_keep_tab();
	release_unused_resources(widget);
	if (!load.model) {
		statusBar()->showMessage("Could not load " + name);
		browser->mark_failed(load.path);
	}
	if (std::exchange(keep_when_shown, false) && load.model) {
		keep_preview_tab(); // Enter was pressed while this model was read
	}
	if (std::exchange(import_when_shown, false) && load.model) {
		import_to_map();
	}
}

ads::CDockWidget* ModelEditor::tab_showing(const QString& path) const {
	const QString wanted = QDir::fromNativeSeparators(path);
	// Through the areas, not the manager's widget map: that is keyed by object name, which the model tabs do not set.
	for (int i = 0; i < dock_manager->dockAreaCount(); ++i) {
		for (ads::CDockWidget* tab : dock_manager->dockArea(i)->openedDockWidgets()) {
			if (tab != preview_tab && QDir::fromNativeSeparators(tab->property("modelPath").toString()).compare(wanted, Qt::CaseInsensitive) == 0) {
				return tab;
			}
		}
	}
	return nullptr;
}

void ModelEditor::release_unused_resources(ModelEditorGLWidget* widget) {
	// GPU objects are destroyed on this thread, so a context that shares them must be current. Before its first paint the view has none;
	// what the previous model left is then released with the next one.
	if (!widget->isValid()) {
		return;
	}
	widget->makeCurrent();
	resource_manager.evict_unused_since(resources_at_open);
	widget->doneCurrent();
}

void ModelEditor::keep_preview_tab() {
	if (!preview_tab) {
		return;
	}
	mark_preview(preview_tab, false);
	preview_tab = nullptr;
	preview_path.clear();
	refresh_keep_tab();
}

void ModelEditor::refresh_keep_tab() {
	for (auto* keep : dock_manager->findChildren<QToolButton*>("modelKeepTab")) {
		QWidget* title_bar = keep->parentWidget();
		const auto* area = title_bar ? qobject_cast<ads::CDockAreaWidget*>(title_bar->parentWidget()) : nullptr;
		keep->setVisible(preview_tab && area && preview_tab->dockAreaWidget() == area && area->currentDockWidget() == preview_tab);
	}
}

bool ModelEditor::show_model(const fs::path& path, const bool local_file, ads::CDockAreaWidget* area, std::string* error) {
	const auto result = open_model(path, local_file);
	if (!result.has_value()) {
		if (error) {
			*error = result.error();
		} else {
			show_open_message(this, "Opening model failed", QString::fromStdString(result.error()));
		}
		return false;
	}
	dock_manager->addDockWidget(ads::CenterDockWidgetArea, result.value(), area ? area : dock_area);
	return true;
}

std::expected<ads::CDockWidget*, std::string> ModelEditor::open_model(const fs::path& path, const bool local_file) {
	LoadedModel model;
	// path::string() throws for characters the system code page cannot hold.
	const QString file_name = QString::fromStdWString(path.filename().wstring());
	const QString extension = QString::fromStdWString(path.extension().wstring()).toLower();
	// A .mdl is always read from disk.
	if (local_file || extension != ".mdx") {
		auto loaded = load_model_from_disk(path);
		if (!loaded.has_value()) {
			return std::unexpected(loaded.error());
		}
		model = std::move(*loaded);
	} else {
		auto loaded = load_browser_model(path); // a Hierarchy path; catches what the reader throws
		if (!loaded.has_value()) {
			return std::unexpected(loaded.error());
		}
		model = std::move(*loaded);
	}

	// A model from disk looks for its textures in its own folder or its effect pack first; map and game models resolve through the
	// Hierarchy alone (also a relative .mdl, which is read from disk without being a model from disk).
	const bool from_disk = local_file || path.is_absolute();
	auto* gl_widget = new ModelEditorGLWidget(nullptr, model.mdx, false, from_disk ? std::move(model.textures) : ModelTextureSource {});
	gl_widget->set_wireframe(wireframe_action->isChecked());

	// A pack path may spell its entry .mdl, but the .mdx entry is what was read: the tab names that one, and Import to Map takes it.
	fs::path shown = path;
	if (extension == ".mdl" && pack_tab_text(path)) {
		shown.replace_extension(".mdx");
	}
	const auto pack_text = pack_tab_text(shown);
	ads::CDockWidget* dock_tab = create_tab(gl_widget, pack_text ? pack_text->first : file_name);
	if (pack_text) {
		dock_tab->setTabToolTip(pack_text->second);
	}
	// The Model Browser brings this tab forward instead of reading the model again (see tab_showing).
	dock_tab->setProperty("modelPath", QString::fromStdWString(from_disk ? fs::absolute(shown).generic_wstring() : shown.generic_wstring()));
	return dock_tab;
}

ads::CDockWidget* ModelEditor::create_tab(ModelEditorGLWidget* gl_widget, const QString& title) {
	std::erase_if(model_views, [](const QPointer<ModelEditorGLWidget>& widget) { return widget.isNull(); });
	model_views.emplace_back(gl_widget);
	gl_widget->set_preview_options(preview_options_of(view_settings));
	gl_widget->set_view(static_cast<PreviewViewKind>(view_settings.view));
	connect(gl_widget, &ModelEditorGLWidget::view_changed, this, [this, gl_widget] {
		if (active == gl_widget) {
			refresh_view_ui();
		}
	});
	// Only the tab that is on top drives the timeline, inspector and status bar.
	connect(gl_widget, &ModelEditorGLWidget::sequence_changed, this, [this, gl_widget] {
		if (active == gl_widget) {
			refresh_sequence_ui();
			refresh_status(); // the scene (and its textures) is built on the first paint
		}
	});
	connect(gl_widget, &ModelEditorGLWidget::frame_changed, this, [this, gl_widget](const double frame) {
		if (active == gl_widget) {
			timeline->set_frame(frame);
		}
	});
	connect(gl_widget, &ModelEditorGLWidget::playing_changed, this, [this, gl_widget](const bool playing) {
		if (active == gl_widget) {
			timeline->set_playing(playing);
		}
	});
	auto* dock_tab = dock_manager->createDockWidget("");
	dock_tab->setFeature(ads::CDockWidget::DockWidgetFeature::DockWidgetDeleteOnClose, true);
	dock_tab->setWidget(gl_widget);
	dock_tab->setWindowTitle(title);
	// Closing the last tab leaves nothing to take over, so the panels are cleared here (another tab's visibilityChanged has already run otherwise).
	connect(dock_tab, &ads::CDockWidget::closed, this, [this, gl_widget, dock_tab] {
		if (preview_tab == dock_tab) {
			preview_tab = nullptr;
			preview_path.clear();
		}
		if (active == gl_widget) {
			set_active(nullptr);
		}
		refresh_keep_tab();
	});
	connect(dock_tab, &ads::CDockWidget::visibilityChanged, this, [this, gl_widget](const bool visible) {
		if (visible && active != gl_widget) {
			set_active(gl_widget);
		}
		refresh_keep_tab();
	});

	return dock_tab;
}

// --- --qa-model-editor-script -------------------------------------------------------------------------------------------------------------
// Steps ("<command>[:<argument>]", separated by ';') act on the real widgets, so the same slots run as for a click:
//   wait:<ms>  play  pause  restart  loop:on|off  speed:<0.25|0.5|1|1.5|2>  wireframe:on|off  geoset:<n>:on|off
//   seq-combo:<n>  seq-list:<n>  slider:<0..1000>  mark  state  shot:<png of the window>  viewshot:<png of the viewport>
//   save-mdx:<name.mdx>  (runs the Save to MDX write path into a plain file name beside the result file, re-parses it, compares counts)  quit
//   open:<model file>  (opens a second model from disk in a new tab, as File > Open does; follow with wait. A .wmpack file opens a
//            tab for each of its models, a path into a pack ("<pack>.wmpack\<entry>") that model; messages go to the result file)
//   dialog-open-model:<file, empty for a cancelled dialog>  (what the accepted Open dialog runs, with its real message boxes: each is
//            logged, checked for cut off text, saved as <result file>.step<n>-box<m>.png and closed from a timer)
//   preview:<absolute model path>  (what a Model Browser pick does with that path; follow with preview-wait)
//   tabs  (one INFO line per model tab: title, model path, tool tip, preview, shown)  tab:<n> (shows tab n of that list)
//   seq:<sequence name>  (case-insensitive, whole name)
//   at:<ms>  (pause <ms> into the sequence with a fresh camera, particles and global sequences stepped from its start: repeatable)
//   textures  (one INFO line per model texture with the file used, then FAIL if any shows a placeholder or did not decode)
//   camera:<yaw>,<pitch>  (perspective orbit angles in degrees after at:, which leaves the camera on the fixed view; -90,-56 is in
//            front of the model; -90,-89 looks down from above)
//   view:Game|Front|Side|Top (clicks the view bar button)  overlay:Grid|Arrow|Figure=0|1  background:Grey-green|Dark grey|Grey
//   orbit:<dx>,<dy>  pan:<dx>,<dy> (camera moves by a mouse distance in pixels, handed to the camera in-process)
//   reset-camera (the toolbar action)  view-state (view bar, status item and camera; also without a model)
//   mouse-check (needs a model; drives what the mouse handlers call, without input events: wheel zoom and left, middle, right and
//            Ctrl + right drags in every fixed view, in perspective, and on a compact preview that is never shown; PASS/FAIL per check;
//            leaves the view on the remembered fixed view)
//   expect:view=Game|Front|Side|Top|orbit  (button, status item and projection agree)
//   viewshot pixel counts (viewmin, viewfewer) include the grid, arrow and figure: switch them off to count the model alone.
//   The view settings are remembered in the browser-settings file and read back by editor-reopen.
//   layers  (one INFO line per geoset layer in draw order at the current time: geoset, layer, filter, plane, centre Z, pass,
//            current texture id, UV transform t(u,v) r(z,w) s(u,v), geoset/layer alpha, visible, hidden)
//   billboard-check  (paints the view, then one PASS/FAIL line per camera-facing node with the cosine between its turned axis and
//            the camera of that paint, PASS above 0.999; SKIP when the node is scaled unevenly or to nothing; INFO with the GL storage
//            buffer limits the bone buffer relies on)
//   expect:advanced | same | time=<ms>[/tol] | timefrac=<0..1> | rate=<x> | playing=0|1 | loop=0|1 | speed=<x> | wireframe=0|1
//          | hidden=<n>/0|1 | sequence=<n> | viewfewer | viewdifferent | viewmin=<pixels>
//          | order=<g>[.<l>],<g>[.<l>],...  (every geoset layer in draw order; <g> = index into the model's geosets, <l> = layer, default 0)
//          | texture=<g>[.<l>]/<texture id>  (the layer's current texture after the flipbook)
//          | uv=<g>[.<l>]/<tu>,<tv>[,<rz>,<rw>,<su>,<sv>]  (the layer's current UV transform, each within 0.001)
// "mark" remembers the playhead and the clock; advanced, same and rate compare against it.
// VFX effect steps (need an open model; model_editor_vfx_qa.cpp). A VFX Sandbox effect is drawn into a framebuffer of its own (black
// background, no grid) in the shown view's context; the view's skeleton is not touched.
//   fx-view:<png>,t=<s>[,x=,y=,z=,scale=,facing=,pitch=,roll=,opacity=,r=,g=,b=,speed=,delay=,remove=<s>,anim=<name>]
//            (an effect of the shown model at composition time t with the view's camera; logs phase, sequence, mesh and particle
//            pixel counts, live particles, step counts, picture hash and GL error)
//   fx-check:<s>  (PASS/FAIL/SKIP checks at that time: a any seek path gives the same effect, b the default tint changes nothing,
//            c opacity 0, d opacity 0.5, e red tint, f offset, scale and facing, g opaque layers blend, h seek to 600 s, i no GL error)
//   fx-repeat:<rounds>[,<model>]  (10 to 10000 rounds of loading the shown model, or <model> (a game path, a file or a pack entry),
//            and building, drawing and ending effects and meshes in every way; PASS/FAIL on GL object counts, cached resources and
//            private memory. Textures are only released between rounds when no open tab uses them, so give a model that is not open)
//   fx-folder:<absolute folder>[,t=<s>]  (every .mdx, .mdl and .wmpack below it is loaded as an effect and run through the fx-check
//            checks; refusals are listed; progress goes to <result file>.progress as it runs)
// Model Browser steps (they work without an open model):
//   size:<W>x<H> (the Model Editor window)  browser-folder:<absolute folder>  browser-wait:<ms> (until the folder walk and thumbnails are
//   done; FAIL after <ms>)  browser-tree:<folder below the chosen one, empty for the root>  browser-select:<file name>
//   browser-search:<text, empty clears>  browser-view:thumbs|compact  browser-keep (clicks Keep Tab)
//   browser-state (INFO: source, listed models, selected row, failed and animated rows, message, status line, tabs with the preview one
//   marked)  shot: also works without an open model
//   browser-source:folder|game|map  browser-option:subfolders=0|1 / underscore=0|1  browser-button:1|2 (the message's buttons)
//   browser-key:space|down|up|enter (a key press handed to the list in-process)  browser-close  browser-open (the panel's dock)
//   browser-settings:<absolute INI file> (remember there instead of the user's settings)  browser-recreate (a new panel that restores
//   what it remembered, as when the Model Editor opens again)  browser-row:<n>  preview-wait:<ms> (until the preview read is done)
//   browser-browse:<n> (selects rows 0..n-1 one by one, each read and drawn, and samples memory and cached resources)
//   browser-expect:<key>=<value> (listed, failed, tabs exact; animated, missing-textures minimums; message, status, view-message
//   current (shown tab title), primary (the accent message button) substrings, empty for none; playing, loading, tree (folder tree
//   shown), preview-tab 0 or 1)
//   browser-click:<row>  browser-dclick:<row> (a left click / double click handed to the list's viewport in-process, no window message)
//   browser-reload (presses Reload)  browser-combo:<n> (picks entry n of the recent-folders box, as from its drop-down)
//   browser-rows (INFO: name, folder, failed mark, thumbnail in memory and tooltip of every listed row)
//   browser-thumb-key:<row>[=changed|same] (logs the thumbnail file name the row was stamped with; with a value it is compared with
//   the one logged before for that path)  fs-touch:<absolute file below the result file's folder> (moves its modification time on)
//   preview-close (closes the preview tab, as its close button does)
//   tab-float  tab-dock (floats the shown model's tab, then docks it back where it was, as a drag out and a drop do)
//   tab-close (closes the shown model's tab, as its close button does). All three log an INFO with private memory and cached resources.
//   fs-rename:<absolute from>|<absolute to> (both below the result file's folder: plants a folder that goes missing and comes back)
//   editor-reopen (closes this Model Editor, reads running or not, and goes on in a new one; the result lines carry over)
//   editor-map-change (loads the open map again through the main window, which closes this Model Editor first; goes on in a new one)
//   editor-map-change:<absolute map folder below the result file's folder> (the same, but opens that map copy; recent maps are not written)
//   A new Model Editor has no model open, and reads browser-settings back when that was set.
// Import to Map (writes into the open map's folder: only on a map copy below the result file's folder; see model_editor_import.cpp):
//   import-map:<folder> (the same as editor-map-change:<folder>)
//   import-open or import (the toolbar action: the dialog, or "Save the map first" without a map saved in its own folder)
//   import-kind:files|doodad|destructible  import-field:name|base|category|id|folder=<value> (the widgets' setters; base is an object
//   id, category its key)  import-action:<row>=rename|replace|skip  import-accept  import-accept-twice  import-cancel
//   import-box:<button text> (clicks that button of the message, which is never shown)
//   import-dump or import-info (INFO lines: action, dialog, box, strip, status)  import-expect:<key>=<value> (dialog, box-open, enabled
//   0|1; footer, note, row, id-error, box, strip, status substrings; empty id-error: none)
//   import-copy (clicks Copy Script Path)  import-clipboard (what it copied; the user's clipboard is not touched)
//   import-show-object (clicks Show in Object Editor, logs the shown fields, closes the Object Editor)
//   import-object:<id> (the object's fields)  import-unsaved[:0|1] (both unsaved checks; with a value the unsaved mark must have it)
//   import-place:<id> (places one in the middle of the map and checks its viewport mesh)
//   import-placed:<id> (the same checks for placed ones)  import-save (the main window's Save)
//   import-new-map (the open map copy forgets its folder, as a new map has none)
//   import-save-folder:<empty or absent folder below the result file's folder> (what Save As picks)  import-save-as:<folder> (that, then
//   Save As)  import-fail:move=<n>[,delete]|delete-old|object|throw|none (a file call or the object step of the next import fails, or
//   an exception follows the copied files)
//   import-hd:0|1 (the HD setting in memory, then plans again)  import-extract:<game path>|<file below the result file's folder>
//   (writes the game's SD file, logs both views)  import-shortcuts (who takes Ctrl+I)  import-quit (closes the main window, ends the run)
//   import-menu:<row> (the model list's menu for the next picture, never shown)  import-menu-pick:<row> (runs its Import to Map entry)
//   import-tip:toolbar|copy|id (that tool tip for the next picture)
//   import-shot:<png> (the box, else the dialog, else the window with opaque viewports, plus the menu or tool tip)
//   editor-delete (destroys this Model Editor without closing it, goes on in a new one)

void ModelEditor::run_qa_script(const QString& steps, const QString& out_file) {
	if (out_file.isEmpty()) {
		std::println(stderr, "--qa-model-editor-script needs --qa-script-out <file>.");
		QApplication::exit(2);
		return;
	}
	qa_steps = steps.split(';', Qt::SkipEmptyParts);
	qa_index = 0;
	qa_out = out_file;
	qa_log.clear();
	qa_view_counts.clear();
	// The model opens from the event loop (see the hook), so give its GL widget time to initialise.
	QTimer::singleShot(0, this, &ModelEditor::qa_continue);
}

void ModelEditor::resume_qa_script(const QStringList& steps, const QStringList& log, const QString& out_file, const QString& settings_file) {
	qa_steps = steps;
	qa_index = 0;
	qa_out = out_file;
	qa_log = log;
	qa_view_counts.clear();
	if (!settings_file.isEmpty()) {
		qa_browser_settings = settings_file;
		recreate_browser(); // what the closed panel remembered, read back from the same file
		load_view_settings();
		view_bar->set_overlays(view_settings);
		refresh_view_ui();
	}
	qa_log << QString("INFO [resume] a new Model Editor goes on, source %1, status '%2'")
				  .arg(static_cast<int>(browser->current_source()))
				  .arg(browser->status_text());
	qa_continue();
}

/// An offscreen window is never exposed, so Qt stops its frameSwapped repaint loop; paint by hand while waiting so playback time advances.
void ModelEditor::qa_tick() {
	if (active) {
		(void)active->grabFramebuffer(); // renders through paintGL even when the window is never exposed (repaint() does not)
	}
	const bool browser_done = !qa_browser_wait.isEmpty() && (qa_wait_preview ? !preview_loading && preview_queued.isEmpty() : browser->idle());
	if (browser_done || qa_wait_timer.elapsed() >= qa_wait_ms) {
		if (!qa_browser_wait.isEmpty()) {
			qa_log << QString("%1 [%2] after %3 ms, %4 listed, status '%5'")
						  .arg(browser_done ? "PASS" : "FAIL", qa_browser_wait)
						  .arg(qa_wait_timer.elapsed())
						  .arg(browser->shown_models())
						  .arg(browser->status_text());
			qa_browser_wait.clear();
			qa_wait_preview = false;
		}
		qa_continue();
	} else {
		QTimer::singleShot(16, this, &ModelEditor::qa_tick);
	}
}

/// browser-browse:<n>: selects the listed rows one after the other, each once its read is done and it was drawn, and samples memory and
/// the ResourceManager's size. Browsing must not grow either without bound (textures of models no longer shown are released).
void ModelEditor::qa_browse_tick() {
	if (preview_loading || !preview_queued.isEmpty()) {
		QTimer::singleShot(10, this, &ModelEditor::qa_browse_tick);
		return;
	}
	if (active) {
		(void)active->grabFramebuffer(); // builds the scene and loads its textures, as on screen
	}
	const auto sample = [&](const QString& when) {
		qa_log << QString("INFO [%1] %2: %3 models, working set %4 MB, private %5 MB, %6 cached resources")
					  .arg(qa_browse_step, when)
					  .arg(qa_browse_done)
					  .arg(BrowseModelsDialog::qa_working_set_mb(false), 0, 'f', 1)
					  .arg(BrowseModelsDialog::qa_working_set_mb(true), 0, 'f', 1)
					  .arg(resource_manager.snapshot_keys().size());
	};
	if (qa_browse_done == 10) {
		qa_browse_ws_first = BrowseModelsDialog::qa_working_set_mb(true);
		qa_browse_resources_first = resource_manager.snapshot_keys().size();
		sample("after 10");
	} else if (qa_browse_done > 0 && qa_browse_done % 50 == 0) {
		sample("progress");
	}
	// Past the last row it starts again at the top, so a long browse can run over a short list.
	if (qa_browse_left > 0 && browser->shown_models() > 0 && browser->select_row(qa_browse_row % browser->shown_models())) {
		++qa_browse_row;
		--qa_browse_left;
		++qa_browse_done;
		QTimer::singleShot(10, this, &ModelEditor::qa_browse_tick);
		return;
	}
	sample("end");
	if (qa_browse_done > 10) {
		// The preview holds one model; a few textures shared between neighbours may stay. 64 is far below one per model browsed.
		const std::size_t resources = resource_manager.snapshot_keys().size();
		const double growth = BrowseModelsDialog::qa_working_set_mb(true) - qa_browse_ws_first;
		qa_log << QString("%1 [%2] %3 models browsed, cached resources %4 -> %5, private bytes +%6 MB after the first 10")
					  .arg(resources <= qa_browse_resources_first + 64 ? "PASS" : "FAIL", qa_browse_step)
					  .arg(qa_browse_done)
					  .arg(qa_browse_resources_first)
					  .arg(resources)
					  .arg(growth, 0, 'f', 1);
	}
	qa_continue();
}

void ModelEditor::qa_finish() {
	qa_log << "DONE";
	QFile file(qa_out);
	if (file.open(QIODevice::WriteOnly | QIODevice::Text | QIODevice::Truncate)) {
		QTextStream(&file) << qa_log.join('\n') << '\n';
	} else {
		std::println(stderr, "--qa-script-out: cannot write {}", qa_out.toStdString());
	}
	QApplication::quit();
}

QList<ads::CDockWidget*> ModelEditor::qa_model_tabs() const {
	QList<ads::CDockWidget*> tabs;
	for (int i = 0; i < dock_manager->dockAreaCount(); ++i) {
		for (ads::CDockWidget* tab : dock_manager->dockArea(i)->openedDockWidgets()) {
			if (qobject_cast<ModelEditorGLWidget*>(tab->widget())) {
				tabs << tab;
			}
		}
	}
	return tabs;
}

void ModelEditor::qa_open_picked_file(const QString& file_name, const std::function<void(const QString&, const QString&)>& log) {
	const qsizetype before = qa_model_tabs().size();
	int boxes = 0;
	// The boxes are modal: this timer runs inside their event loops.
	QTimer answer;
	connect(&answer, &QTimer::timeout, this, [&] {
		auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
		if (!box || !box->isVisible()) {
			return;
		}
		++boxes;
		log("INFO",
			QString("box %1 '%2': '%3'").arg(boxes).arg(box->windowTitle(), box->text().remove(QChar(0x200B)).replace('\n', " / ")));
		const auto* label = box->findChild<QLabel*>("qt_msgbox_label");
		const bool fits = label && label->minimumSizeHint().width() <= label->width()
			&& label->heightForWidth(label->width()) <= label->height();
		log(fits && box->textFormat() == Qt::PlainText ? "PASS" : "FAIL", QString("box %1 shows its whole text as plain text").arg(boxes));
		box->grab().save(QString("%1.step%2-box%3.png").arg(qa_out).arg(qa_index).arg(boxes));
		box->button(QMessageBox::Ok)->click();
	});
	answer.start(100);
	open_picked_file(file_name);
	answer.stop();
	log("INFO", QString("%1 boxes, %2 tabs opened").arg(boxes).arg(qa_model_tabs().size() - before));
}

/// --qa-model-editor-script "mouse-check": calls what the view's mouse handlers call, on plain values and without input events.
/// `view` is the shown Model Editor view; the compact preview is made here and never shown. `ui_shows` tells whether the view bar
/// and the status item show that fixed view (empty: orbit).
static void qa_check_mouse_routing(
	ModelEditorGLWidget& view,
	const std::function<bool(std::optional<PreviewViewKind>)>& ui_shows,
	const std::function<void(bool, const QString&)>& check
) {
	constexpr float dx = 30.f;
	constexpr float dy = -20.f;
	constexpr int notch = 120;

	struct Pose {
		glm::vec3 position;
		float distance;
		float yaw;
		float pitch;
		bool orthographic;
	};
	const auto pose = [](const ModelEditorGLWidget& widget) {
		const ModelEditorCamera& camera = widget.camera;
		return Pose { camera.position, camera.distance, camera.horizontal_angle, camera.vertical_angle, camera.orthographic };
	};
	const auto close = [](const float a, const float b) {
		return std::abs(a - b) <= 0.0001f * std::max({ 1.f, std::abs(a), std::abs(b) });
	};
	const auto same_place = [&](const glm::vec3& a, const glm::vec3& b) {
		return close(a.x, b.x) && close(a.y, b.y) && close(a.z, b.z);
	};
	const auto same_angles = [&](const Pose& a, const Pose& b) {
		return close(a.yaw, b.yaw) && close(a.pitch, b.pitch);
	};
	const auto untouched = [&](const Pose& a, const Pose& b) {
		return same_place(a.position, b.position) && close(a.distance, b.distance) && same_angles(a, b) && a.orthographic == b.orthographic;
	};
	const auto zoomed = [&](const Pose& a, const Pose& b, const int delta) {
		const bool direction = delta > 0 ? b.distance < a.distance : b.distance > a.distance;
		return direction && close(b.distance, a.distance * std::pow(0.999f, static_cast<float>(delta)))
			&& same_place(a.position, b.position) && same_angles(a, b) && a.orthographic == b.orthographic;
	};
	const auto orbited = [&](const Pose& a, const Pose& b) {
		return !b.orthographic && close(b.yaw, a.yaw + dx * 0.01f) && close(b.pitch, a.pitch - dy * 0.01f)
			&& same_place(a.position, b.position) && close(a.distance, b.distance);
	};
	// Perspective: the orbit centre slides over the ground.
	const auto panned_on_ground = [&](const ModelEditorGLWidget& widget, const Pose& a, const Pose& b) {
		const float step = 0.025f * (a.distance / 30.f);
		const glm::vec3 expected = a.position + widget.camera.X * (-dx * step) + widget.camera.forward * (-dy * step);
		return !b.orthographic && same_place(b.position, expected) && !same_place(b.position, a.position) && close(a.distance, b.distance)
			&& same_angles(a, b);
	};
	// Fixed view: the picture follows the mouse, so the old orbit centre moves from the middle of the view by the drag, in pixels.
	const auto panned_on_screen = [&](const ModelEditorGLWidget& widget, const Pose& a, const Pose& b) {
		const glm::vec4 clip = widget.camera.projection_view * glm::vec4(a.position, 1.f);
		const float x = clip.x / clip.w * 0.5f * widget.width();
		const float y = -clip.y / clip.w * 0.5f * widget.height();
		return b.orthographic && std::abs(x - dx) < 0.5f && std::abs(y - dy) < 0.5f && close(a.distance, b.distance) && same_angles(a, b);
	};
	const auto report = [&](const QString& where, const QString& what, const bool passed, const ModelEditorGLWidget& widget) {
		const Pose now = pose(widget);
		check(passed, QString("%1: %2 (orthographic=%3 distance=%4 centre=(%5,%6,%7) yaw=%8 pitch=%9)")
						  .arg(where, what)
						  .arg(now.orthographic)
						  .arg(now.distance)
						  .arg(now.position.x)
						  .arg(now.position.y)
						  .arg(now.position.z)
						  .arg(now.yaw)
						  .arg(now.pitch));
	};

	for (const PreviewViewKind kind : { PreviewViewKind::game, PreviewViewKind::front, PreviewViewKind::side, PreviewViewKind::top }) {
		const QString name = QString::fromStdString(std::string(preview_view_name(kind)));
		const auto kept = [&] {
			return view.current_view() == kind && view.camera.orthographic && ui_shows(kind);
		};
		const auto left_for_orbit = [&] {
			return !view.current_view() && ui_shows(std::nullopt);
		};

		view.set_view(kind);
		report(name, "fixed view set", kept(), view);

		Pose before = pose(view);
		view.drag_by(Qt::NoButton, Qt::NoModifier, dx, dy);
		report(name, "a move without buttons does nothing", untouched(before, pose(view)) && kept(), view);

		view.drag_by(Qt::LeftButton, Qt::NoModifier, 0.f, 0.f);
		report(name, "a left drag of no distance does nothing", untouched(before, pose(view)) && kept(), view);

		view.wheel_by(notch);
		report(name, "wheel up zooms in and keeps the view", zoomed(before, pose(view), notch) && kept(), view);

		before = pose(view);
		view.wheel_by(-notch);
		report(name, "wheel down zooms out and keeps the view", zoomed(before, pose(view), -notch) && kept(), view);

		before = pose(view);
		view.press_button(Qt::RightButton);
		view.drag_by(Qt::RightButton, Qt::NoModifier, dx, dy);
		view.release_button(Qt::RightButton);
		report(name, "right drag pans with the mouse and keeps the view", panned_on_screen(view, before, pose(view)) && kept(), view);

		view.set_view(kind);
		before = pose(view);
		view.press_button(Qt::LeftButton);
		view.drag_by(Qt::LeftButton, Qt::NoModifier, dx, dy);
		view.release_button(Qt::LeftButton);
		report(name, "left drag orbits into perspective", orbited(before, pose(view)) && left_for_orbit(), view);

		before = pose(view);
		view.drag_by(Qt::RightButton, Qt::NoModifier, dx, dy);
		report(name, "then right drag pans in perspective", panned_on_ground(view, before, pose(view)) && left_for_orbit(), view);

		before = pose(view);
		view.wheel_by(notch);
		report(name, "then the wheel zooms in perspective", zoomed(before, pose(view), notch) && left_for_orbit(), view);

		view.set_view(kind);
		before = pose(view);
		view.drag_by(Qt::RightButton, Qt::ControlModifier, dx, dy);
		report(name, "Ctrl + right drag orbits into perspective", orbited(before, pose(view)) && left_for_orbit(), view);

		view.set_view(kind);
		before = pose(view);
		view.press_button(Qt::MiddleButton);
		view.drag_by(Qt::MiddleButton, Qt::NoModifier, dx, dy);
		view.release_button(Qt::MiddleButton);
		report(name, "middle drag orbits into perspective", orbited(before, pose(view)) && left_for_orbit(), view);

		view.set_view(kind);
		before = pose(view);
		view.drag_by(Qt::MiddleButton, Qt::NoModifier, dx, dy);
		report(name, "the middle button's release ends its drag", untouched(before, pose(view)) && kept(), view);
	}

	// The sidebar and Browse Models previews: perspective throughout, and the fixed views do not apply.
	ModelEditorGLWidget compact(nullptr, nullptr, true);
	const QString name = "compact preview";

	Pose before = pose(compact);
	compact.set_view(PreviewViewKind::front);
	report(name, "a fixed view is ignored", untouched(before, pose(compact)) && !before.orthographic, compact);

	compact.drag_by(Qt::NoButton, Qt::NoModifier, dx, dy);
	report(name, "a move without buttons does nothing", untouched(before, pose(compact)), compact);

	compact.wheel_by(notch);
	report(name, "wheel up zooms in", zoomed(before, pose(compact), notch), compact);

	before = pose(compact);
	compact.wheel_by(-notch);
	report(name, "wheel down zooms out", zoomed(before, pose(compact), -notch), compact);

	before = pose(compact);
	compact.drag_by(Qt::RightButton, Qt::NoModifier, dx, dy);
	report(name, "right drag pans over the ground", panned_on_ground(compact, before, pose(compact)), compact);

	before = pose(compact);
	compact.drag_by(Qt::LeftButton, Qt::NoModifier, dx, dy);
	report(name, "left drag orbits", orbited(before, pose(compact)), compact);

	before = pose(compact);
	compact.press_button(Qt::MiddleButton);
	compact.drag_by(Qt::MiddleButton, Qt::NoModifier, dx, dy);
	compact.release_button(Qt::MiddleButton);
	report(name, "middle drag orbits", orbited(before, pose(compact)), compact);

	before = pose(compact);
	compact.drag_by(Qt::MiddleButton, Qt::NoModifier, dx, dy);
	report(name, "the middle button's release ends its drag", untouched(before, pose(compact)), compact);
}

void ModelEditor::qa_continue() {
	while (qa_index < qa_steps.size()) {
		const QString step = qa_steps[qa_index++].trimmed();
		const int colon = step.indexOf(':');
		const QString command = colon < 0 ? step : step.left(colon);
		const QString argument = colon < 0 ? QString() : step.mid(colon + 1);

		const auto log = [&](const QString& kind, const QString& text) { qa_log << QString("%1 [%2] %3").arg(kind, step, text); };
		const auto check = [&](const bool condition, const QString& text) { log(condition ? "PASS" : "FAIL", text); };
		// PNG names are plain file names next to the result file: no folders, no drive letters, no "..".
		const auto png_path = [&](const QString& name) -> QString {
			const bool plain = !name.isEmpty() && name.endsWith(".png", Qt::CaseInsensitive) && !name.contains("..") && !name.contains('/')
				&& !name.contains('\\')&& !name.contains(':') && !QFileInfo(name).isAbsolute();
			if (!plain) {
				log("FAIL", "refused: a PNG name must be a plain file name ending in .png");
				return {};
			}
			return QFileInfo(qa_out).absoluteDir().filePath(name);
		};

		if (command == "wait") {
			qa_wait_ms = argument.toInt();
			qa_wait_timer.start();
			qa_tick();
			return;
		}
		if (command == "quit") {
			break;
		}
		if (command == "size") {
			const int width = argument.section('x', 0, 0).toInt();
			const int height = argument.section('x', 1).toInt();
			if (width < 200 || height < 200) {
				log("FAIL", "needs <width>x<height>");
			} else {
				resize(width, height);
				log("INFO", QString("window %1x%2").arg(this->width()).arg(this->height()));
			}
			continue;
		}
		if (command == "browser-folder") {
			const std::filesystem::path folder(argument.toStdWString());
			std::error_code ec;
			if (!folder.is_absolute()) {
				log("FAIL", "needs an absolute folder");
			} else {
				browser->set_folder(argument); // a missing one shows the Folder not found state
				log("INFO", std::filesystem::is_directory(folder, ec) ? "scan started" : "folder does not exist");
			}
			continue;
		}
		if (command == "browser-wait" || command == "preview-wait") {
			qa_wait_ms = argument.toInt();
			qa_browser_wait = step;
			qa_wait_preview = command == "preview-wait";
			qa_wait_timer.start();
			qa_tick();
			return;
		}
		if (command == "browser-source") {
			const QStringList names { "folder", "game", "map" };
			const int index = static_cast<int>(names.indexOf(argument.toLower()));
			if (index < 0) {
				log("FAIL", "needs folder, game or map");
			} else {
				browser->set_source(static_cast<ModelBrowserPanel::Source>(index));
				log("INFO", QString("%1 listed, status '%2'").arg(browser->shown_models()).arg(browser->status_text()));
			}
			continue;
		}
		if (command == "browser-option") {
			const QString name = argument.section('=', 0, 0);
			const bool on = argument.section('=', 1) == "1";
			if (name == "subfolders") {
				browser->set_include_subfolders(on);
			} else if (name == "underscore") {
				browser->set_show_underscore(on);
			} else {
				log("FAIL", "needs subfolders=0|1 or underscore=0|1");
				continue;
			}
			log("INFO", QString("%1 listed").arg(browser->shown_models()));
			continue;
		}
		if (command == "browser-button") {
			check(browser->press_message_button(argument.toInt() - 1), "message button pressed");
			continue;
		}
		if (command == "browser-key") {
			// Delivered to the list widget in this process (no window message): the same handlers as a key press with the list focused.
			const QHash<QString, int> keys { { "space", Qt::Key_Space }, { "down", Qt::Key_Down }, { "up", Qt::Key_Up }, { "enter", Qt::Key_Return } };
			if (!keys.contains(argument)) {
				log("FAIL", "needs space, down, up or enter");
			} else {
				const bool was_playing = active && active->playing();
				browser->send_list_key(keys.value(argument));
				log("INFO", QString("row %1, playing %2 -> %3").arg(browser->selected_row()).arg(was_playing).arg(active && active->playing()));
			}
			continue;
		}
		if (command == "browser-close" || command == "browser-open") {
			const bool open = command == "browser-open";
			if (open) {
				browser_dock->show();
			} else {
				browser_dock->close();
			}
			check(browser_dock->isVisible() == open && browser_dock->toggleViewAction()->isChecked() == open, open ? "panel shown" : "panel closed");
			continue;
		}
		if (command == "browser-settings") {
			// QA only: remember in this INI file (the user's settings are never read or written offscreen).
			if (!QFileInfo(argument).isAbsolute()) {
				log("FAIL", "needs an absolute INI file path");
			} else {
				qa_browser_settings = argument;
				browser->set_settings_file(argument);
				log("INFO", "settings file set");
			}
			continue;
		}
		if (command == "browser-recreate") {
			recreate_browser();
			log("INFO", QString("source %1, status '%2'").arg(static_cast<int>(browser->current_source())).arg(browser->status_text()));
			continue;
		}
		if (command == "browser-row") {
			check(browser->select_row(argument.toInt()), "row selected");
			continue;
		}
		if (command == "browser-click" || command == "browser-dclick") {
			check(browser->click_row(argument.toInt(), command == "browser-dclick"), "mouse events handed to the row");
			continue;
		}
		if (command == "browser-reload") {
			browser->press_reload();
			log("INFO", QString("loading %1, status '%2'").arg(preview_loading ? 1 : 0).arg(browser->status_text()));
			continue;
		}
		if (command == "browser-combo") {
			check(browser->choose_recent_folder(argument.toInt()), "recent folder chosen");
			continue;
		}
		if (command == "preview-close") {
			const bool had = preview_tab != nullptr;
			if (preview_tab) {
				preview_tab->closeDockWidget(); // as its tab's close button does
			}
			check(had && !preview_tab, "preview tab closed");
			continue;
		}
		if (command == "tab-float" || command == "tab-dock" || command == "tab-close") {
			// Moves the shown model's tab out of the window and back, as dragging its tab out and dropping it on the window does: ADS
			// re-parents the view into a floating container (setFloating, which the tab's float button and a drag start call) and back
			// into a dock area (the re-parent a drop ends in). Each move gives the view a new GL context and runs its release_gl.
			ads::CDockWidget* tab = nullptr;
			for (QWidget* widget = active; widget && !tab; widget = widget->parentWidget()) {
				tab = qobject_cast<ads::CDockWidget*>(widget);
			}
			if (!tab) {
				log("FAIL", "no model tab is shown");
				continue;
			}
			if (command == "tab-close") {
				const QPointer<ads::CDockWidget> closing = tab;
				tab->closeDockWidget(); // as its tab's close button does; the tab deletes itself
				check(!closing || closing->isClosed(), "tab closed");
			} else if (command == "tab-float") {
				qa_float_home = tab->dockAreaWidget();
				tab->setFloating();
				check(tab->isFloating(), "tab floated");
			} else {
				ads::CDockAreaWidget* home = qa_float_home && qa_float_home->dockContainer() == dock_manager ? qa_float_home.data() : nullptr;
				if (!home && dock_manager->centralWidget()) {
					home = dock_manager->centralWidget()->dockAreaWidget();
				}
				if (!tab->isFloating() || !home) {
					log("FAIL", "the tab is not floating, or there is no dock area to return it to");
					continue;
				}
				dock_manager->addDockWidgetTabToArea(tab, home);
				tab->setAsCurrentTab();
				check(!tab->isFloating(), "tab docked back");
			}
			log("INFO", QString("private %1 MB, %2 cached resources")
							.arg(BrowseModelsDialog::qa_working_set_mb(true), 0, 'f', 1)
							.arg(resource_manager.snapshot_keys().size()));
			continue;
		}
		if (command == "fs-rename") {
			// Plants a state (a folder that goes missing and comes back). Both paths must lie below the result file's folder.
			// The error_code overloads: an exception must not leave this slot.
			std::error_code ec;
			const fs::path base = fs::weakly_canonical(fs::path(QFileInfo(qa_out).absolutePath().toStdWString()), ec);
			const fs::path from = fs::weakly_canonical(fs::path(argument.section('|', 0, 0).toStdWString()), ec);
			const fs::path to = fs::weakly_canonical(fs::path(argument.section('|', 1).toStdWString()), ec);
			const auto inside = [&](const fs::path& path) {
				const auto [end, ignored] = std::mismatch(base.begin(), base.end(), path.begin(), path.end());
				return !base.empty() && end == base.end() && path != base;
			};
			if (ec || !inside(from) || !inside(to)) {
				log("FAIL", "refused: both paths must lie below the result file's folder");
			} else {
				fs::rename(from, to, ec);
				check(!ec, ec ? QString::fromStdString(ec.message()) : QString("renamed"));
			}
			continue;
		}
		if (command == "browser-rows") {
			log("INFO", QString("%1 listed").arg(browser->shown_models()));
			for (int row = 0; row < browser->shown_models(); ++row) {
				log("INFO", browser->describe_row(row));
			}
			continue;
		}
		if (command == "browser-thumb-key") {
			const int row = argument.section('=', 0, 0).toInt();
			const QString wanted = argument.section('=', 1);
			const QString description = browser->describe_row(row);
			const QString key = browser->thumbnail_key(row);
			if (description.isEmpty() || key.isEmpty()) {
				log("FAIL", "no such row, or its thumbnail was not requested");
				continue;
			}
			const QString path = description.section("tooltip '", 1);
			const QString before = qa_thumb_keys.value(path);
			qa_thumb_keys.insert(path, key);
			if (wanted.isEmpty()) {
				log("INFO", QString("key %1 for %2").arg(key, path));
			} else {
				check((wanted == "changed" || wanted == "same") && !before.isEmpty() && (before != key) == (wanted == "changed"),
					QString("key %1 -> %2").arg(before, key));
			}
			continue;
		}
		if (command == "fs-touch") {
			// Plants a rewritten file. It must lie below the result file's folder; no exception may leave this slot.
			std::error_code ec;
			const fs::path base = fs::weakly_canonical(fs::path(QFileInfo(qa_out).absolutePath().toStdWString()), ec);
			const fs::path file = fs::weakly_canonical(fs::path(argument.toStdWString()), ec);
			const auto [end, ignored] = std::mismatch(base.begin(), base.end(), file.begin(), file.end());
			if (ec || base.empty() || end != base.end() || !fs::is_regular_file(file, ec)) {
				log("FAIL", "refused: it must be a file below the result file's folder");
				continue;
			}
			const auto time = fs::last_write_time(file, ec);
			if (!ec) {
				fs::last_write_time(file, time + std::chrono::seconds(5), ec);
			}
			check(!ec, ec ? QString::fromStdString(ec.message()) : QString("touched"));
			continue;
		}
		if (command == "import-shot") {
			if (const QString path = png_path(argument); !path.isEmpty()) {
				const QString size = qa_import_shot(path);
				check(!size.isEmpty(), "picture saved " + size);
			}
			continue;
		}
		if (command == "import-quit") {
			// The result is written first: closing the main window closes this editor, with whatever is open, and ends the run.
			qa_log << QString("INFO [%1] dialog open %2, box open %3, closing the main window")
						  .arg(step)
						  .arg(!import_dialog.isNull())
						  .arg(!import_box.isNull())
				   << "DONE";
			QFile file(qa_out);
			if (file.open(QIODevice::WriteOnly | QIODevice::Text | QIODevice::Truncate)) {
				QTextStream(&file) << qa_log.join('\n') << '\n';
			}
			qa_steps.clear();
			for (QWidget* widget : QApplication::topLevelWidgets()) {
				if (auto* main_window = qobject_cast<HiveWE*>(widget)) {
					QTimer::singleShot(0, main_window, [main_window] { main_window->close(); });
				}
			}
			return;
		}
		if (command == "import" || (command.startsWith("import-") && command != "import-map")) {
			if (const int delay = qa_import_step(command, argument, log); delay > 0) {
				QTimer::singleShot(delay, this, &ModelEditor::qa_continue);
				return;
			}
			continue;
		}
		if (command == "editor-reopen" || command == "editor-delete" || command == "editor-map-change" || command == "import-map") {
			// The Model Editor closes while reads may run (and, for editor-map-change, the map is loaded again, as Open Map does); a new
			// Model Editor goes on with the remaining steps once this one is gone.
			const bool changes_map = command == "editor-map-change" || command == "import-map";
			fs::path other_map;
			if (changes_map && !argument.isEmpty()) {
				std::error_code ec;
				const fs::path base = fs::weakly_canonical(fs::path(QFileInfo(qa_out).absolutePath().toStdWString()), ec);
				const fs::path wanted = fs::weakly_canonical(fs::path(argument.toStdWString()), ec);
				const auto [end, ignored] = std::mismatch(base.begin(), base.end(), wanted.begin(), wanted.end());
				if (ec || base.empty() || end != base.end() || wanted == base || !fs::is_directory(wanted, ec)) {
					log("FAIL", "refused: the map must be a folder below the result file's folder");
					continue;
				}
				other_map = wanted;
			}
			log("INFO", QString("closing with preview loading %1, browser idle %2, import dialog %3, box %4")
							.arg(preview_loading ? 1 : 0)
							.arg(browser->idle())
							.arg(!import_dialog.isNull())
							.arg(!import_box.isNull()));
			const QStringList rest = qa_steps.mid(qa_index);
			const QStringList carried = qa_log;
			const QString out = qa_out;
			const QString settings_file = qa_browser_settings;
			qa_steps.clear(); // nothing more runs in this window
			connect(this, &QObject::destroyed, qApp, [rest, carried, out, settings_file] {
				bool created = false;
				auto* editor = window_handler.create_or_raise<ModelEditor>(nullptr, created);
				QTimer::singleShot(0, editor, [editor, rest, carried, out, settings_file] { editor->resume_qa_script(rest, carried, out, settings_file); });
			});
			if (command == "editor-delete") {
				// Destroyed without closeEvent, as when its owner goes away.
				deleteLater();
			} else if (changes_map) {
				HiveWE* main_window = nullptr;
				for (QWidget* widget : QApplication::topLevelWidgets()) {
					main_window = main_window ? main_window : qobject_cast<HiveWE*>(widget);
				}
				if (!main_window) {
					qa_log << QString("FAIL [%1] no main window").arg(step);
					qa_finish();
					return;
				}
				// From the event loop, as a menu command: load_map closes every tool window (this one) before the map changes.
				const fs::path map_folder = other_map.empty() ? hierarchy.map_directory : other_map;
				HiveWE::qa_skip_recent_maps = true; // the user's recent-maps list stays as it is
				QTimer::singleShot(0, main_window, [main_window, map_folder] { main_window->load_map(map_folder); });
			} else {
				close();
			}
			return;
		}
		if (command == "browser-browse") {
			qa_browse_step = step;
			qa_browse_left = std::max(1, argument.toInt());
			qa_browse_row = 0;
			qa_browse_done = 0;
			qa_browse_tick();
			return;
		}
		if (command == "browser-expect") {
			// <key>=<value>: listed, failed and tabs are exact; animated and missing-textures are minimums; message, status and
			// view-message and current (the shown tab's title) are substrings (empty: none shown); playing and loading are 0 or 1.
			const QString key = argument.section('=', 0, 0);
			const QString value = argument.section('=', 1);
			int tabs = 0;
			for (int i = 0; i < dock_manager->dockAreaCount(); ++i) {
				for (const ads::CDockWidget* tab : dock_manager->dockArea(i)->openedDockWidgets()) {
					tabs += tab->windowTitle() != "CentralWidget";
				}
			}
			QString current;
			for (int i = 0; i < dock_manager->dockAreaCount(); ++i) {
				for (const ads::CDockWidget* tab : dock_manager->dockArea(i)->openedDockWidgets()) {
					if (active && tab->widget() == active) {
						current = tab->windowTitle();
					}
				}
			}
			int missing = 0;
			if (active && active->mesh) {
				for (const auto& texture : active->mesh->textures) {
					missing += texture->missing;
				}
			}
			const QHash<QString, QString> actual {
				{ "listed", QString::number(browser->shown_models()) },
				{ "failed", QString::number(browser->failed_rows()) },
				{ "tabs", QString::number(tabs) },
				{ "current", current },
				{ "missing-textures", QString::number(missing) },
				{ "animated", QString::number(browser->animated_tiles()) },
				{ "message", browser->message_text() },
				{ "status", browser->status_text() },
				{ "playing", QString::number(active && active->playing() ? 1 : 0) },
				{ "loading", QString::number(preview_loading ? 1 : 0) },
				{ "tree", QString::number(browser->tree_shown() ? 1 : 0) },
				{ "primary", browser->primary_button() },
				{ "preview-tab", QString::number(preview_tab ? 1 : 0) },
				{ "view-message", active ? [&] {
					const auto* label = active->findChild<QLabel*>("modelViewMessage");
					return label && !label->isHidden() ? label->text() : QString();
				}() : QString() },
			};
			if (!actual.contains(key)) {
				log("FAIL", "unknown key");
				continue;
			}
			const QString got = actual.value(key);
			bool ok = false;
			if (key == "message" || key == "status" || key == "view-message" || key == "current" || key == "primary") {
				ok = value.isEmpty() ? got.isEmpty() : got.contains(value, Qt::CaseInsensitive);
			} else if (key == "animated" || key == "missing-textures") {
				ok = got.toInt() >= value.toInt();
			} else {
				ok = got == value;
			}
			check(ok, QString("%1 is '%2'").arg(key, got));
			continue;
		}
		if (command == "browser-tree") {
			check(browser->select_folder(argument), "folder selected");
			continue;
		}
		if (command == "browser-select") {
			check(browser->select_model(argument), "model selected");
			continue;
		}
		if (command == "browser-search") {
			browser->set_search(argument);
			log("INFO", QString("%1 listed").arg(browser->shown_models()));
			continue;
		}
		if (command == "browser-view") {
			browser->set_thumbnail_list(argument != "compact");
			log("INFO", argument == "compact" ? "compact list" : "thumbnails");
			continue;
		}
		if (command == "browser-keep") {
			QToolButton* shown = nullptr;
			for (auto* keep : dock_manager->findChildren<QToolButton*>("modelKeepTab")) {
				if (!keep->isHidden()) {
					shown = keep;
				}
			}
			if (shown) {
				shown->click();
			}
			check(shown != nullptr && !preview_tab, "Keep Tab clicked, no preview tab left");
			continue;
		}
		if (command == "browser-state") {
			QStringList tabs;
			// Through the areas, not the manager's widget map: that is keyed by object name, which the model tabs do not set.
			for (int i = 0; i < dock_manager->dockAreaCount(); ++i) {
				for (const ads::CDockWidget* tab : dock_manager->dockArea(i)->openedDockWidgets()) {
					if (tab->windowTitle() != "CentralWidget") {
						tabs << tab->windowTitle() + (tab == preview_tab ? " (preview)" : "");
					}
				}
			}
			log("INFO", QString("source %1, %2 listed, row %3, failed %4, animated %5, message '%6', status '%7', tabs: %8")
							.arg(static_cast<int>(browser->current_source()))
							.arg(browser->shown_models())
							.arg(browser->selected_row())
							.arg(browser->failed_rows())
							.arg(browser->animated_tiles())
							.arg(browser->message_text(), browser->status_text(), tabs.join(", ")));
			continue;
		}
		if (command == "shot") {
			if (const QString path = png_path(argument); !path.isEmpty()) {
				check(grab().save(path), "window saved");
			}
			continue;
		}
		// The view bar, the status bar's camera item and the shown view's camera.
		const auto view_state = [&] {
			QString text = QString("bar=%1 enabled=%2 status='%3' options grid=%4 arrow=%5 figure=%6 background=%7")
							   .arg(view_bar->checked_view())
							   .arg(view_bar->isEnabled())
							   .arg(status_camera->text())
							   .arg(view_settings.grid)
							   .arg(view_settings.arrow)
							   .arg(view_settings.figure)
							   .arg(view_settings.background);
			if (active) {
				const ModelEditorCamera& camera = active->camera;
				text += QString(" orthographic=%1 distance=%2 centre=(%3,%4,%5) yaw=%6 pitch=%7 view=%8x%9")
							.arg(camera.orthographic)
							.arg(camera.distance, 0, 'f', 1)
							.arg(camera.position.x, 0, 'f', 1)
							.arg(camera.position.y, 0, 'f', 1)
							.arg(camera.position.z, 0, 'f', 1)
							.arg(camera.horizontal_angle * 180.0 / std::numbers::pi, 0, 'f', 1)
							.arg(camera.vertical_angle * 180.0 / std::numbers::pi, 0, 'f', 1)
							.arg(active->width())
							.arg(active->height());
			}
			return text;
		};
		if (command == "view-state") {
			log("INFO", view_state());
			continue;
		}
		if (command == "open") {
			std::string error;
			const bool opened = open_path(fs::path(argument.toStdWString()), true, &error);
			const QString message = QString::fromStdString(error).replace('\n', " / ");
			check(opened, opened ? QString("opened in a new tab") : message);
			if (opened && !message.isEmpty()) {
				log("INFO", message);
			}
			continue;
		}
		if (command == "dialog-open-model") {
			qa_open_picked_file(argument, log);
			continue;
		}
		if (command == "preview") {
			preview_model(argument);
			log("INFO", QString("loading %1").arg(preview_loading ? 1 : 0));
			continue;
		}
		if (command == "tabs") {
			const QList<ads::CDockWidget*> tabs = qa_model_tabs();
			for (qsizetype i = 0; i < tabs.size(); ++i) {
				const ads::CDockWidget* tab = tabs[i];
				log("INFO",
					QString("%1 title='%2' path='%3' tooltip='%4'%5%6")
						.arg(i)
						.arg(tab->windowTitle(), tab->property("modelPath").toString(), tab->tabWidget()->toolTip(),
							tab == preview_tab ? " preview" : "", active && tab->widget() == active ? " shown" : ""));
			}
			log("INFO", QString("%1 model tabs").arg(tabs.size()));
			continue;
		}
		if (command == "tab") {
			const QList<ads::CDockWidget*> tabs = qa_model_tabs();
			bool number = false;
			const int index = argument.toInt(&number);
			if (!number || index < 0 || index >= tabs.size()) {
				log("FAIL", "no such tab");
				continue;
			}
			tabs[index]->setAsCurrentTab();
			check(active && active == tabs[index]->widget(), "shows '" + tabs[index]->windowTitle() + "'");
			continue;
		}
		if (!active) {
			log("FAIL", "no model is open");
			continue;
		}

		const double start = active->sequence_start();
		const double length = active->sequence_end() - start;
		const QString state = QString("sequence=%1 frame=%2 time=%3/%4 playing=%5 loop=%6 speed=%7 wireframe=%8 combo=%9 list=%10 slider=%11 readout='%12'")
			.arg(active->sequence())
			.arg(active->frame(), 0, 'f', 1)
			.arg(active->frame() - start, 0, 'f', 1)
			.arg(length)
			.arg(active->playing())
			.arg(active->loop())
			.arg(active->speed())
			.arg(active->wireframe_enabled())
			.arg(sequence_box->currentIndex())
			.arg(inspector->sequence_table()->currentIndex().row())
			.arg(timeline->findChild<QSlider*>("timelineSlider")->value())
			.arg(timeline->findChild<QLabel*>("timelineReadout")->text());

		if (command == "play" || command == "pause") {
			auto* button = timeline->findChild<QToolButton*>("timelinePlay");
			if (active->playing() != (command == "play")) {
				button->click();
			}
			log("INFO", QString("playing=%1").arg(active->playing()));
		} else if (command == "restart") {
			timeline->findChild<QToolButton*>("timelineRestart")->click();
			log("INFO", QString("frame=%1").arg(active->frame()));
		} else if (command == "loop") {
			timeline->findChild<QCheckBox*>("timelineLoop")->setChecked(argument == "on");
			log("INFO", QString("loop=%1").arg(active->loop()));
		} else if (command == "speed") {
			auto* combo = timeline->findChild<QComboBox*>("timelineSpeed");
			const int index = combo->findData(argument.toDouble());
			if (index < 0) {
				log("FAIL", "no such speed");
			} else {
				combo->setCurrentIndex(index);
				log("INFO", QString("speed=%1").arg(active->speed()));
			}
		} else if (command == "wireframe") {
			wireframe_action->setChecked(argument == "on");
			log("INFO", QString("wireframe=%1").arg(active->wireframe_enabled()));
		} else if (command == "geoset") {
			const QStringList parts = argument.split(':');
			auto* model = inspector->geoset_table()->model();
			const bool shown = parts.value(1) == "on";
			if (parts.size() != 2 || !model->setData(model->index(parts[0].toInt(), 3), shown ? Qt::Checked : Qt::Unchecked, Qt::CheckStateRole)) {
				log("FAIL", "geoset row refused the change");
			} else {
				log("INFO", QString("geoset %1 shown=%2").arg(parts[0]).arg(active->geoset_visible(parts[0].toInt())));
			}
		} else if (command == "seq-combo") {
			sequence_box->setCurrentIndex(argument.toInt());
			emit sequence_box->activated(argument.toInt());
			log("INFO", state);
		} else if (command == "seq-index") {
			// What the Sequences panel and the toolbar combo show per row, against the indices the reader recorded.
			const auto& sequences = active->mdx->sequences;
			const auto* model = inspector->sequence_table()->model();
			bool ok = model->headerData(0, Qt::Horizontal).toString() == "#" && model->rowCount() == static_cast<int>(sequences.size())
				&& sequence_box->count() == static_cast<int>(sequences.size());
			std::vector<bool> seen(sequences.size(), false);
			for (int row = 0; ok && row < model->rowCount(); ++row) {
				const uint32_t index = sequences[row].file_index;
				const QString name = QString::fromStdString(sequences[row].name);
				const QString cell = model->index(row, 0).data().toString();
				const QString entry = sequence_box->itemText(row);
				log("INFO", QString("row %1: # '%2' name '%3' combo '%4'").arg(row).arg(cell, model->index(row, 1).data().toString(), entry));
				ok = index < seen.size() && !seen[index] && cell == QString::number(index) && model->index(row, 1).data().toString() == name
					&& entry == QString("%1: %2").arg(index).arg(name);
				if (ok) {
					seen[index] = true;
				}
			}
			check(ok, QString("%1 sequences show their file index").arg(sequences.size()));
		} else if (command == "seq-list") {
			auto* table = inspector->sequence_table();
			table->setCurrentIndex(table->model()->index(argument.toInt(), 0));
			log("INFO", state);
		} else if (command == "seq") {
			const auto& sequences = active->mdx->sequences;
			const auto found = std::ranges::find_if(sequences, [&](const auto& sequence) {
				return QString::fromStdString(sequence.name).compare(argument, Qt::CaseInsensitive) == 0;
			});
			if (found == sequences.end()) {
				log("FAIL", "no sequence with that name");
			} else {
				const int index = static_cast<int>(found - sequences.begin());
				sequence_box->setCurrentIndex(index);
				emit sequence_box->activated(index);
				check(active->sequence() == index, QString("sequence=%1").arg(active->sequence()));
			}
		} else if (command == "at") {
			bool number = false;
			const double ms = argument.toDouble(&number);
			if (!number || !active->show_exact_time(ms)) {
				log("FAIL", "needs a time in ms and a shown sequence (wait first)");
			} else {
				active->reset_camera(); // framed on this sequence, whichever one the editor picked when it opened the model
				log("INFO", QString("sequence=%1 time=%2 ms").arg(active->sequence()).arg(active->frame() - active->sequence_start()));
			}
		} else if (command == "textures") {
			if (!active->mesh) {
				log("FAIL", "nothing is shown (wait first)");
				continue;
			}
			int missing = 0;
			for (std::size_t i = 0; i < active->mesh->textures.size(); ++i) {
				const auto& texture = *active->mesh->textures[i];
				const mdx::Texture& wanted = active->mdx->textures[i];
				missing += texture.missing;
				log(texture.missing ? "FAIL" : "INFO",
					QString("%1 replaceable=%2 '").arg(i).arg(wanted.replaceable_id) + QString::fromStdWString(wanted.file_name.wstring()) + "' <- "
						+ QString::fromStdString(texture.source) + (texture.missing ? " (MISSING)" : ""));
			}
			check(missing == 0, QString("%1 textures, %2 missing").arg(active->mesh->textures.size()).arg(missing));
		} else if (command == "camera") {
			// Orbit angles in degrees, after at: (which resets the camera). Pitch -90 (straight down) is refused: the camera's up axis.
			const QStringList parts = argument.split(',');
			bool yaw_ok = false;
			bool pitch_ok = false;
			const double yaw = parts.value(0).toDouble(&yaw_ok);
			const double pitch = parts.value(1).toDouble(&pitch_ok);
			if (parts.size() != 2 || !yaw_ok || !pitch_ok || std::abs(pitch) >= 90.0) {
				log("FAIL", "needs <yaw>,<pitch> in degrees, pitch between -90 and 90 exclusive");
				continue;
			}
			active->set_orbit_angles(
				static_cast<float>(yaw * std::numbers::pi / 180.0), static_cast<float>(pitch * std::numbers::pi / 180.0));
			log("INFO", QString("camera yaw=%1 pitch=%2").arg(yaw).arg(pitch));
		} else if (command == "view") {
			auto* button = view_bar->findChild<QToolButton*>("view" + argument);
			if (!button) {
				log("FAIL", "needs Game, Front, Side or Top");
			} else {
				button->click();
				log("INFO", view_state());
			}
		} else if (command == "overlay") {
			auto* box = view_bar->findChild<QCheckBox*>("view" + argument.section('=', 0, 0));
			if (!box) {
				log("FAIL", "needs Grid=0|1, Arrow=0|1 or Figure=0|1");
			} else {
				box->setChecked(argument.section('=', 1) == "1");
				log("INFO", view_state());
			}
		} else if (command == "background") {
			auto* combo = view_bar->findChild<QComboBox*>("viewportBackground");
			const int index = combo->findText(argument);
			if (index < 0) {
				log("FAIL", "needs Grey-green, Dark grey or Grey");
			} else {
				combo->setCurrentIndex(index);
				log("INFO", view_state());
			}
		} else if (command == "orbit" || command == "pan") {
			// A mouse distance in pixels, handed to the view's camera in-process.
			const float dx = argument.section(',', 0, 0).toFloat();
			const float dy = argument.section(',', 1).toFloat();
			command == "orbit" ? active->orbit_by(dx, dy) : active->pan_by(dx, dy);
			log("INFO", view_state());
		} else if (command == "reset-camera") {
			reset_camera_action->trigger();
			log("INFO", view_state());
		} else if (command.startsWith("fx-")) {
			qa_vfx_step(command, argument, log, png_path);
		} else if (command == "mouse-check") {
			if (!active->mdx) {
				log("FAIL", "nothing is shown (wait first)");
				continue;
			}
			const auto ui_shows = [&](const std::optional<PreviewViewKind> shown) {
				const QString text = shown
					? "Camera: " + QString::fromStdString(std::string(preview_view_name(*shown))) + " view"
					: QString("Camera: orbit");
				return view_bar->checked_view() == (shown ? static_cast<int>(*shown) : -1) && status_camera->text() == text;
			};
			qa_check_mouse_routing(*active, ui_shows, check);
			active->set_view(static_cast<PreviewViewKind>(view_settings.view));
		} else if (command == "billboard-check") {
			if (!active->mesh) {
				log("FAIL", "nothing is shown (wait first)");
				continue;
			}
			// grabFramebuffer runs paintGL, which poses the skeleton for this view's camera: check the pose that was drawn.
			(void)active->grabFramebuffer();
			active->makeCurrent();
			GLint bindings = 0;
			GLint vertex_blocks = 0;
			glGetIntegerv(GL_MAX_SHADER_STORAGE_BUFFER_BINDINGS, &bindings);
			glGetIntegerv(GL_MAX_VERTEX_SHADER_STORAGE_BLOCKS, &vertex_blocks);
			check(bindings > static_cast<GLint>(EditableMesh::bone_binding) && vertex_blocks >= 1,
				QString("storage buffer bindings %1, vertex shader storage blocks %2, bones at binding %3 for %4 nodes")
					.arg(bindings)
					.arg(vertex_blocks)
					.arg(EditableMesh::bone_binding)
					.arg(active->mesh->node_count));
			const SkeletalModelInstance& skeleton = active->skeleton;
			check(skeleton.camera_basis.has_value(), "the view set its camera basis");
			static constexpr std::array<const char*, 5> modes = { "none", "full", "lock X", "lock Y", "lock Z" };
			int checked = 0;
			int skipped = 0;
			int failed = 0;
			for (std::size_t i = 0; i < skeleton.render_nodes.size(); ++i) {
				const mdx::Node* node = skeleton.render_nodes[i].node;
				if (!node || billboard_mode(node->flags) == BillboardMode::none) {
					continue;
				}
				const QString name = QString("node %1 '%2' %3")
										 .arg(i)
										 .arg(QString::fromStdString(node->name))
										 .arg(modes[static_cast<int>(billboard_mode(node->flags))]);
				const std::optional<float> facing = skeleton.billboard_facing(i);
				if (!facing) {
					++skipped;
					log("SKIP", name + ": scaled unevenly or to nothing, or the locked axis points at the camera");
					continue;
				}
				++checked;
				const bool ok = *facing > 0.999f;
				failed += !ok;
				log(ok ? "PASS" : "FAIL", name + QString(" facing %1").arg(*facing, 0, 'f', 5));
			}
			check(failed == 0, QString("%1 camera-facing nodes checked, %2 skipped, %3 failed").arg(checked).arg(skipped).arg(failed));
		} else if (command == "layers") {
			if (!active->mesh) {
				log("FAIL", "nothing is shown (wait first)");
				continue;
			}
			static constexpr std::array<const char*, 7> filters = { "None", "Transparent", "Blend", "Additive", "AddAlpha", "Modulate", "Modulate2x" };
			const auto& mesh = *active->mesh;
			for (std::size_t i = 0; i < mesh.draw_items.size(); ++i) {
				const auto layer = mesh.layer_state(i, active->skeleton);
				log("INFO",
					QString("draw %1: geoset=%2 layer=%3 filter=%4 plane=%5 z=%6 pass=%7 texture=%8 uv=t(%9,%10) r(%11,%12) s(%13,%14) "
							"alpha=%15/%16 visible=%17 hidden=%18")
						.arg(i)
						.arg(layer.geoset)
						.arg(layer.layer)
						.arg(layer.blend_mode < filters.size() ? QString(filters[layer.blend_mode]) : QString::number(layer.blend_mode))
						.arg(static_cast<std::int32_t>(layer.priority_plane))
						.arg(layer.depth_key, 0, 'f', 2)
						.arg(layer.opaque ? "opaque" : "translucent")
						.arg(layer.texture ? QString::number(*layer.texture) : QString("none"))
						.arg(layer.uv.translation.x, 0, 'g', 6)
						.arg(layer.uv.translation.y, 0, 'g', 6)
						.arg(layer.uv.rotation.x, 0, 'g', 6)
						.arg(layer.uv.rotation.y, 0, 'g', 6)
						.arg(layer.uv.scale.x, 0, 'g', 6)
						.arg(layer.uv.scale.y, 0, 'g', 6)
						.arg(layer.geoset_alpha, 0, 'f', 3)
						.arg(layer.layer_alpha, 0, 'f', 3)
						.arg(layer.visible)
						.arg(layer.hidden));
			}
			log("INFO", QString("%1 layers, %2 opaque").arg(mesh.draw_items.size()).arg(mesh.opaque_draw_count));
		} else if (command == "slider") {
			timeline->findChild<QSlider*>("timelineSlider")->setValue(argument.toInt());
			log("INFO", state);
		} else if (command == "mark") {
			qa_mark_frame = active->frame();
			qa_mark_timer.start();
			log("INFO", QString("frame=%1").arg(qa_mark_frame));
		} else if (command == "state") {
			log("INFO", state);
		} else if (command == "viewshot") {
			const QString path = png_path(argument);
			if (path.isEmpty()) {
				continue;
			}
			const QImage image = active->grabFramebuffer();
			long long drawn = 0;
			if (!image.isNull()) {
				const QRgb background = image.pixel(0, 0);
				for (int y = 0; y < image.height(); ++y) {
					for (int x = 0; x < image.width(); ++x) {
						const QRgb pixel = image.pixel(x, y);
						drawn += (std::abs(qRed(pixel) - qRed(background)) + std::abs(qGreen(pixel) - qGreen(background))
									 + std::abs(qBlue(pixel) - qBlue(background)))
							> 24;
					}
				}
			}
			qa_view_counts.push_back(drawn);
			check(!image.isNull() && image.save(path), QString("viewport saved, %1 pixels differ from the background").arg(drawn));
		} else if (command == "save-mdx") {
			// Same write path as the Save to MDX button, into a plain .mdx name next to the result file, then re-parsed.
			const bool plain = argument.endsWith(".mdx", Qt::CaseInsensitive) && !argument.contains("..") && !argument.contains('/')
				&& !argument.contains('\\') && !argument.contains(':') && !QFileInfo(argument).isAbsolute();
			if (!plain) {
				log("FAIL", "refused: an MDX name must be a plain file name ending in .mdx");
				continue;
			}
			const fs::path path = fs::path(QFileInfo(qa_out).absoluteDir().filePath(argument).toStdWString());
			if (const QString error = write_active_mdx(path); !error.isEmpty()) {
				log("FAIL", error);
				continue;
			}
			auto reader = read_file(path);
			if (!reader) {
				log("FAIL", "re-read failed: " + QString::fromStdString(reader.error()));
				continue;
			}
			const qsizetype bytes = static_cast<qsizetype>(reader->buffer.size());
			try {
				const mdx::MDX reparsed(*reader);
				check(
					reparsed.geosets.size() == active->mdx->geosets.size() && reparsed.sequences.size() == active->mdx->sequences.size()
						&& reparsed.bones.size() == active->mdx->bones.size(),
					QString("saved %1 bytes, re-parsed: geosets %2/%3, sequences %4/%5, bones %6/%7 (re-parsed/original)")
						.arg(bytes)
						.arg(reparsed.geosets.size()).arg(active->mdx->geosets.size())
						.arg(reparsed.sequences.size()).arg(active->mdx->sequences.size())
						.arg(reparsed.bones.size()).arg(active->mdx->bones.size())
				);
			} catch (const std::exception& e) {
				log("FAIL", QString("re-parse failed: %1").arg(e.what()));
			}
		} else if (command == "expect") {
			const QString key = argument.section('=', 0, 0);
			const QString value = argument.section('=', 1);
			const double elapsed_ms = static_cast<double>(qa_mark_timer.nsecsElapsed()) / 1e6;
			if (key == "advanced") {
				check(std::abs(active->frame() - qa_mark_frame) > 1.0, QString("frame %1 -> %2").arg(qa_mark_frame).arg(active->frame()));
			} else if (key == "same") {
				check(std::abs(active->frame() - qa_mark_frame) < 1.0, QString("frame %1 -> %2").arg(qa_mark_frame).arg(active->frame()));
			} else if (key == "time") {
				const double tolerance = value.contains('/') ? value.section('/', 1).toDouble() : 60.0;
				check(
					std::abs((active->frame() - start) - value.section('/', 0, 0).toDouble()) <= tolerance,
					QString("time into sequence %1 ms").arg(active->frame() - start)
				);
			} else if (key == "timefrac") {
				const double fraction = length > 0 ? (active->frame() - start) / length : 0.0;
				check(std::abs(fraction - value.toDouble()) <= 0.02, QString("fraction %1").arg(fraction));
			} else if (key == "rate") {
				const double rate = elapsed_ms > 0 ? (active->frame() - qa_mark_frame) / elapsed_ms : 0.0;
				check(
					std::abs(rate - value.toDouble()) <= value.toDouble() * 0.3,
					QString("measured %1 sequence-ms per ms over %2 ms").arg(rate).arg(elapsed_ms)
				);
			} else if (key == "playing") {
				check(active->playing() == (value == "1"), QString("playing=%1").arg(active->playing()));
			} else if (key == "loop") {
				check(active->loop() == (value == "1"), QString("loop=%1").arg(active->loop()));
			} else if (key == "speed") {
				check(std::abs(active->speed() - value.toDouble()) < 1e-9, QString("speed=%1").arg(active->speed()));
			} else if (key == "wireframe") {
				check(active->wireframe_enabled() == (value == "1"), QString("wireframe=%1").arg(active->wireframe_enabled()));
			} else if (key == "view") {
				// "Game", "Front", "Side", "Top" or "orbit": the button, the status text and the projection must all agree.
				const bool orbit = value == "orbit";
				const auto current = active->current_view();
				const QString shown = current ? QString::fromStdString(std::string(preview_view_name(*current))) : QString("orbit");
				const int checked = current ? static_cast<int>(*current) : -1;
				check(
					shown == value && view_bar->checked_view() == checked && active->camera.orthographic == !orbit
						&& status_camera->text() == (orbit ? QString("Camera: orbit") : "Camera: " + value + " view"),
					view_state()
				);
			} else if (key == "hidden") {
				const int geoset = value.section('/', 0, 0).toInt();
				const bool want_hidden = value.section('/', 1) == "1";
				if (geoset < 0 || geoset >= static_cast<int>(active->mdx->geosets.size())) {
					log("FAIL", QString("geoset %1 is out of range (0..%2)").arg(geoset).arg(active->mdx->geosets.size()));
					continue;
				}
				const bool mesh_hidden = active->mesh && geoset < static_cast<int>(active->mesh->hidden_geosets.size()) && active->mesh->hidden_geosets[geoset];
				check(
					!active->geoset_visible(geoset) == want_hidden && mesh_hidden == want_hidden,
					QString("widget hidden=%1, render mask hidden=%2").arg(!active->geoset_visible(geoset)).arg(mesh_hidden)
				);
			} else if (key == "sequence") {
				const int want = value.toInt();
				if (want < 0 || want >= static_cast<int>(active->mdx->sequences.size())) {
					log("FAIL", QString("sequence %1 is out of range (0..%2)").arg(want).arg(active->mdx->sequences.size()));
					continue;
				}
				const auto readout = timeline->findChild<QLabel*>("timelineReadout")->text();
				const QString want_length = QString("/ %1 ms").arg(active->mdx->sequences[want].end_frame - active->mdx->sequences[want].start_frame);
				check(
					active->sequence() == want && sequence_box->currentIndex() == want && inspector->sequence_table()->currentIndex().row() == want
						&& readout.endsWith(want_length),
					state
				);
			} else if (key == "viewfewer" || key == "viewdifferent") {
				if (qa_view_counts.size() < 2) {
					log("FAIL", "needs two viewshots");
				} else {
					const long long before = qa_view_counts[qa_view_counts.size() - 2];
					const long long after = qa_view_counts.back();
					check(key == "viewfewer" ? after < before : after != before, QString("drawn pixels %1 -> %2").arg(before).arg(after));
				}
			} else if (key == "viewmin") {
				bool number = false;
				const long long minimum = value.toLongLong(&number);
				if (!number || minimum <= 0) {
					log("FAIL", "viewmin needs a pixel count above 0");
				} else if (qa_view_counts.empty()) {
					log("FAIL", "needs a viewshot");
				} else {
					check(qa_view_counts.back() >= minimum, QString("drawn pixels %1").arg(qa_view_counts.back()));
				}
			} else if (key == "order" || key == "texture" || key == "uv") {
				if (!active->mesh) {
					log("FAIL", "nothing is shown (wait first)");
					continue;
				}
				const auto& mesh = *active->mesh;
				// "<g>" or "<g>.<l>": geoset index into the model's geosets and layer index (default 0).
				const auto parse_layer = [](const QString& text, int& geoset, int& layer) {
					bool geoset_ok = false;
					bool layer_ok = true;
					geoset = text.section('.', 0, 0).toInt(&geoset_ok);
					layer = text.contains('.') ? text.section('.', 1).toInt(&layer_ok) : 0;
					return geoset_ok && layer_ok;
				};
				if (key == "order") {
					QStringList actual;
					for (std::size_t i = 0; i < mesh.draw_items.size(); ++i) {
						const auto layer = mesh.layer_state(i, active->skeleton);
						actual << (layer.layer == 0 ? QString::number(layer.geoset) : QString("%1.%2").arg(layer.geoset).arg(layer.layer));
					}
					QStringList wanted;
					bool parsed = true;
					for (const QString& token : value.split(',', Qt::SkipEmptyParts)) {
						int geoset = 0;
						int layer = 0;
						parsed = parsed && parse_layer(token.trimmed(), geoset, layer);
						wanted << (layer == 0 ? QString::number(geoset) : QString("%1.%2").arg(geoset).arg(layer));
					}
					if (!parsed || wanted.isEmpty()) {
						log("FAIL", "order needs <g>[.<l>] tokens separated by ','");
					} else {
						check(actual == wanted, QString("draw order %1").arg(actual.join(',')));
					}
					continue;
				}
				int geoset = 0;
				int layer_index = 0;
				if (!parse_layer(value.section('/', 0, 0), geoset, layer_index) || !value.contains('/')) {
					log("FAIL", QString("%1 needs <g>[.<l>]/<value>").arg(key));
					continue;
				}
				std::optional<EditableMesh::LayerState> found;
				for (std::size_t i = 0; i < mesh.draw_items.size() && !found; ++i) {
					const auto layer = mesh.layer_state(i, active->skeleton);
					if (layer.geoset == geoset && layer.layer == layer_index) {
						found = layer;
					}
				}
				if (!found) {
					log("FAIL", QString("geoset %1 layer %2 is not drawn by this model").arg(geoset).arg(layer_index));
					continue;
				}
				const QString wanted = value.section('/', 1);
				if (key == "texture") {
					bool number = false;
					const uint wanted_id = wanted.toUInt(&number);
					check(number && found->texture && *found->texture == wanted_id,
						QString("texture %1").arg(found->texture ? QString::number(*found->texture) : QString("none")));
				} else {
					const QStringList parts = wanted.split(',');
					const std::array<float, 6> actual = {
						found->uv.translation.x, found->uv.translation.y, found->uv.rotation.x,
						found->uv.rotation.y,    found->uv.scale.x,       found->uv.scale.y,
					};
					bool matches = parts.size() == 2 || parts.size() == 6;
					for (qsizetype i = 0; matches && i < parts.size(); ++i) {
						bool number = false;
						const double part = parts[i].toDouble(&number);
						matches = number && std::abs(part - actual[static_cast<std::size_t>(i)]) <= 0.001;
					}
					check(matches,
						QString("uv t(%1,%2) r(%3,%4) s(%5,%6)").arg(actual[0]).arg(actual[1]).arg(actual[2]).arg(actual[3]).arg(actual[4]).arg(actual[5]));
				}
			} else {
				log("FAIL", "unknown expectation");
			}
		} else {
			log("FAIL", "unknown command");
		}
	}
	qa_finish();
}
