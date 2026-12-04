#pragma once

#include <QDialog>
#include <QMetaObject>
#include <QObject>
#include <QString>

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>

class ElidedLabel;
class FieldState;
class QLabel;
class QLineEdit;
class QPushButton;

/// The QSettings keys of the protected WarMash build. Paths only: no password is ever stored.
namespace wmprotect_setting {
inline constexpr const char* packer = "WarMash/wmprotectPath";
inline constexpr const char* developer_key = "WarMash/devKeyPath";
}

/// Queues tasks to an object from any thread, and drops them once `close` was called (before the object goes).
struct PostGate {
	std::mutex mutex;
	QObject* target = nullptr;

	void post(std::function<void()> task) {
		const std::lock_guard lock(mutex);
		if (target) {
			QMetaObject::invokeMethod(target, std::move(task), Qt::QueuedConnection);
		}
	}
	void close() {
		const std::lock_guard lock(mutex);
		target = nullptr;
	}
};

/// "New Developer Key" (designs/proposals/protected-build frames K1 and K2): runs `wmprotect keygen`. While the key is being made the
/// window cannot be closed, and the packer is not ended even when the window is destroyed.
class NewDevKeyDialog : public QDialog {
  public:
	/// `map_folder` may be empty. `key_file` is the suggested path.
	NewDevKeyDialog(const QString& packer, const QString& map_folder, const QString& key_file, QWidget* parent = nullptr);
	~NewDevKeyDialog() override;

	/// "Documents\WarMash Keys\developer.wmdevkey".
	static QString suggested_key_file();

	/// Called once a key was created, with its path.
	std::function<void(const QString& path)> created;

	void reject() override;

  private:
	void update_states();
	void create_key();
	void start_keygen();
	void failed(const QString& text);
	void succeeded(const QString& fingerprint);
	void set_busy(bool busy);
	void clear_passwords();

	QString packer;
	QString map_folder;
	/// The path the running creation uses.
	QString creating_path;

	QWidget* form;
	QWidget* done;
	QLineEdit* key_file;
	FieldState* key_file_state;
	QLineEdit* name;
	FieldState* name_state;
	QLineEdit* password;
	QLineEdit* repeat;
	FieldState* password_state;
	QPushButton* browse;
	QLabel* status;
	QPushButton* create;
	QPushButton* cancel;
	QPushButton* close_button;
	ElidedLabel* done_path;
	QLabel* fingerprint;

	std::shared_ptr<PostGate> gate = std::make_shared<PostGate>();
	std::shared_ptr<std::atomic<bool>> prepare_cancel = std::make_shared<std::atomic<bool>>(false);
	/// The checks before keygen run (the window may still close).
	bool preparing = false;
	/// keygen runs (the window stays).
	bool running = false;
};
