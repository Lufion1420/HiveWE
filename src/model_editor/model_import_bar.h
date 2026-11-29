#pragma once

#include <QFrame>
#include <QString>

#include <functional>

class QLabel;
class QPushButton;

/// The result strip above the model tabs after "Import to Map" (objectName "modelImportBar"). Hidden until a result is shown.
class ModelImportBar : public QFrame {
	Q_OBJECT

  public:
	explicit ModelImportBar(QWidget* parent = nullptr);

	/// `html` is the result text. `script_path` is what Copy Script Path puts on the clipboard (backslashes already doubled).
	void show_result(const QString& html, const QString& script_path, bool created_object);
	QPushButton* copy_button() const {
		return copy;
	}
	QString text() const;
	/// What Copy Script Path copies.
	QString script_path() const {
		return path;
	}
	QPushButton* show_object_button() const {
		return show_object;
	}

	/// Where Copy Script Path puts the text instead of the clipboard, when set (--qa-offscreen runs leave the user's clipboard alone).
	std::function<void(const QString&)> copy_to;

  signals:
	void show_object_requested();

  private:
	QLabel* message;
	QPushButton* copy;
	QPushButton* show_object;
	QString path;
};
