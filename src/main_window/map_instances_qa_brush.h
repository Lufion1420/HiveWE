#pragma once

#include <memory>
#include <string>
#include <vector>

/// The map brush of a --qa-map-instances line: a unit or doodad brush preview, or a doodad selection. Its .cpp is separate to keep the
/// brush headers, which are sensitive to include order, out of the hook. Puts the user's brush back when destroyed.
class QaMapBrush {
  public:
	/// Takes the user's brush off the map.
	QaMapBrush();
	~QaMapBrush();

	QaMapBrush(const QaMapBrush&) = delete;
	QaMapBrush& operator=(const QaMapBrush&) = delete;

	/// The unit brush previewing the model at the mouse position. Needs the viewport's GL context current.
	void unit_preview(const std::string& model_path);
	/// The doodad brush of `doodad_id`, previewing the model at the mouse position. Needs the viewport's GL context current.
	void doodad_preview(const std::string& doodad_id, const std::string& model_path);
	/// The doodad brush with these placed doodads selected, so they get their selection circles.
	void select(const std::vector<std::size_t>& doodad_indices);
	/// No brush on the map any more.
	void clear();

  private:
	struct State;
	std::unique_ptr<State> state;
};
