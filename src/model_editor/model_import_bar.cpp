#include "model_import_bar.h"

#include <QApplication>
#include <QClipboard>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QTextDocument>
#include <QToolButton>
#include <QVBoxLayout>

#include "theme.h"

ModelImportBar::ModelImportBar(QWidget* parent) : QFrame(parent) {
	setObjectName("modelImportBar");
	setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);

	auto* icon = new QLabel;
	icon->setFixedSize(16, 16);
	icon->setPixmap(theme::icon("state-ok").pixmap(QSize(16, 16), 2.0));

	message = new QLabel;
	message->setObjectName("modelImportBarText");
	message->setTextFormat(Qt::RichText);
	message->setWordWrap(true);

	copy = new QPushButton("Copy Script Path");
	copy->setObjectName("importCopyScriptPath");
	show_object = new QPushButton("Show in Object Editor");
	show_object->setObjectName("importShowObject");
	auto* buttons = new QHBoxLayout;
	buttons->setSpacing(6);
	for (QPushButton* button : { copy, show_object }) {
		button->setAutoDefault(false);
		buttons->addWidget(button);
	}
	buttons->addStretch(1);

	auto* close_button = new QToolButton;
	close_button->setObjectName("modelImportBarClose");
	close_button->setText(QString(QChar(0x2715)));
	close_button->setToolTip("Close");
	close_button->setAutoRaise(true);

	auto* content = new QVBoxLayout;
	content->setSpacing(6);
	content->addWidget(message);
	content->addLayout(buttons);

	auto* layout = new QHBoxLayout(this);
	layout->setContentsMargins(11, 7, 8, 7); // 3 px of the left margin are under the theme's coloured edge
	layout->setSpacing(8);
	layout->addWidget(icon, 0, Qt::AlignTop);
	layout->addLayout(content, 1);
	layout->addWidget(close_button, 0, Qt::AlignTop);

	connect(close_button, &QToolButton::clicked, this, &QWidget::hide);
	connect(copy, &QPushButton::clicked, this, [this] {
		if (copy_to) {
			copy_to(path);
		} else {
			QApplication::clipboard()->setText(path);
		}
	});
	connect(show_object, &QPushButton::clicked, this, &ModelImportBar::show_object_requested);
	hide();
}

void ModelImportBar::show_result(const QString& html, const QString& script_path, const bool created_object) {
	path = script_path;
	message->setText(html);
	copy->setToolTip(Qt::convertFromPlainText(script_path)); // the path of a file: not markup
	show_object->setVisible(created_object);
	show();
}

QString ModelImportBar::text() const {
	return message->text();
}
