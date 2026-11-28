#include "model_view_bar.h"

#include <QAction>
#include <QActionGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPixmap>
#include <QSignalBlocker>
#include <QToolButton>

import std;
import PreviewView;
import <glm/glm.hpp>;

namespace {
	QIcon swatch(const PreviewBackground background, const QColor& border) {
		const glm::vec3 color = preview_background_color(background);
		QPixmap pixmap(12, 12);
		pixmap.fill(QColor::fromRgbF(color.r, color.g, color.b));
		QPainter painter(&pixmap);
		painter.setPen(border);
		painter.drawRect(0, 0, 11, 11);
		return QIcon(pixmap);
	}
}

ModelViewBar::ModelViewBar(QWidget* parent) : QWidget(parent) {
	setObjectName("modelViewBar");
	// A plain QWidget draws no background of its own, and the Flat sheet colours this strip by object name.
	setAttribute(Qt::WA_StyledBackground, true);

	auto* layout = new QHBoxLayout(this);
	layout->setContentsMargins(8, 4, 8, 4);
	layout->setSpacing(6);

	auto* label = new QLabel("View", this);
	label->setObjectName("viewBarLabel");
	layout->addWidget(label);

	auto* views = new QHBoxLayout;
	views->setSpacing(2);
	auto* group = new QActionGroup(this);
	group->setExclusionPolicy(QActionGroup::ExclusionPolicy::ExclusiveOptional);
	const std::array<const char*, 4> tooltips {
		"Game view: 56 degrees down, from the front",
		"Front view (from +X)",
		"Side view (from the model's right)",
		"Top view: forward points down",
	};
	for (int i = 0; i < static_cast<int>(view_actions.size()); ++i) {
		const std::string_view name = preview_view_name(static_cast<PreviewViewKind>(i));
		const QString text = QString::fromUtf8(name.data(), static_cast<qsizetype>(name.size()));
		QAction* action = new QAction(text, group);
		action->setCheckable(true);
		action->setToolTip(tooltips[i]);
		view_actions[i] = action;
		auto* button = new QToolButton(this);
		button->setObjectName("view" + text);
		button->setDefaultAction(action);
		views->addWidget(button);
		connect(action, &QAction::triggered, this, [this, action, i] {
			action->setChecked(true); // clicking the checked view frames it again, it does not uncheck it
			emit view_requested(i);
		});
	}
	layout->addLayout(views);

	layout->addSpacing(4);
	auto* separator = new QFrame(this);
	separator->setObjectName("viewBarSeparator");
	separator->setFrameShape(QFrame::VLine);
	separator->setFixedSize(1, 20);
	layout->addWidget(separator);
	layout->addSpacing(4);

	const auto add_box = [this, layout](const QString& text, const QString& name, const QString& tooltip) {
		auto* box = new QCheckBox(text, this);
		box->setObjectName(name);
		box->setToolTip(tooltip);
		box->setChecked(true);
		layout->addWidget(box);
		connect(box, &QCheckBox::toggled, this, &ModelViewBar::report_overlays);
		return box;
	};
	grid_box = add_box("Grid", "viewGrid", "Ground grid: a line every 64 units, brighter every 128");
	arrow_box = add_box("Arrow", "viewArrow", "Arrow pointing forward (+X)");
	figure_box = add_box("Figure", "viewFigure", "Figure 184 units high, for size");
	layout->addStretch(1);

	background_box = new QComboBox(this);
	background_box->setObjectName("viewportBackground");
	background_box->setToolTip("Background colour of the 3D view");
	background_box->setIconSize(QSize(12, 12));
	for (const auto& [background, name] : { std::pair { PreviewBackground::grey_green, "Grey-green" },
			 std::pair { PreviewBackground::dark_grey, "Dark grey" }, std::pair { PreviewBackground::grey, "Grey" } }) {
		// QPalette::Dark is the strong border colour of the Flat themes.
		background_box->addItem(swatch(background, palette().color(QPalette::Dark)), name);
	}
	background_box->setFixedWidth(124);
	layout->addWidget(background_box);
	connect(background_box, &QComboBox::currentIndexChanged, this, &ModelViewBar::report_overlays);
}

void ModelViewBar::set_view(const int view) {
	for (int i = 0; i < static_cast<int>(view_actions.size()); ++i) {
		view_actions[i]->setChecked(i == view); // setChecked does not trigger
	}
}

void ModelViewBar::set_overlays(const ModelViewSettings& settings) {
	const QSignalBlocker grid(grid_box);
	const QSignalBlocker arrow(arrow_box);
	const QSignalBlocker figure(figure_box);
	const QSignalBlocker background(background_box);
	grid_box->setChecked(settings.grid);
	arrow_box->setChecked(settings.arrow);
	figure_box->setChecked(settings.figure);
	background_box->setCurrentIndex(settings.background);
}

int ModelViewBar::checked_view() const {
	for (int i = 0; i < static_cast<int>(view_actions.size()); ++i) {
		if (view_actions[i]->isChecked()) {
			return i;
		}
	}
	return -1;
}

void ModelViewBar::report_overlays() {
	if (background_box && background_box->currentIndex() >= 0) {
		emit overlays_changed(
			grid_box->isChecked(), arrow_box->isChecked(), figure_box->isChecked(), background_box->currentIndex());
	}
}
