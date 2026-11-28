#pragma once

#include <QWidget>
#include <array>

class QAction;
class QCheckBox;
class QComboBox;

/// What the view bar sets, one setting for the whole Model Editor. `view` and `background` are the values of the PreviewViewKind
/// and PreviewBackground enumerators (module PreviewView).
struct ModelViewSettings {
	int view = 0;
	bool grid = true;
	bool arrow = true;
	bool figure = true;
	int background = 0;
};

/// The strip between the 3D view and the timeline: Game, Front, Side, Top, the Grid, Arrow and Figure boxes and the background.
/// It only shows and reports; ModelEditor holds the setting.
class ModelViewBar: public QWidget {
	Q_OBJECT

  public:
	explicit ModelViewBar(QWidget* parent = nullptr);

	/// Checks the button of the view shown, none for -1 (orbited by hand). Emits nothing.
	void set_view(int view);
	/// Boxes and background (not the view). Emits nothing.
	void set_overlays(const ModelViewSettings& settings);
	/// The checked view button, -1 for none.
	int checked_view() const;

  signals:
	/// A view button was clicked, also the checked one (frame it again).
	void view_requested(int view);
	/// A box or the background was changed by the user.
	void overlays_changed(bool grid, bool arrow, bool figure, int background);

  private:
	void report_overlays();

	std::array<QAction*, 4> view_actions {};
	QCheckBox* grid_box = nullptr;
	QCheckBox* arrow_box = nullptr;
	QCheckBox* figure_box = nullptr;
	QComboBox* background_box = nullptr;
};
