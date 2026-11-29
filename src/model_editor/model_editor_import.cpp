// "Import to Map" of the Model Editor (designs/proposals/model-import, layout A): the entry points, what the dialog shows for a plan
// (ModelImport), the import itself (files first, then the object) and the result strip. The dialog does not block the main window, so
// Import checks the map and the plan again. The model, its texture names and the files beside it are untrusted: no exception leaves a
// slot, and paths become text through wstring() or UTF-8.

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QEvent>
#include <QFile>
#include <QFileInfo>
#include <QGridLayout>
#include <QKeySequence>
#include <QLabel>
#include <QLocale>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QSet>
#include <QSettings>
#include <QShortcut>
#include <QStatusBar>
#include <QTimer>
#include <QToolBar>
#include <QToolTip>

#include "model_editor.h"

#include "model_browser_panel.h"
#include "model_editor_glwidget.h"
#include "model_import_bar.h"
#include "object_editor.h"
#include "hivewe.h"

import std;
import Doodad;
import Doodads;
import GPUTexture;
import Globals;
import Hierarchy;
import ImportObject;
import INI;
import Map;
import MapGlobal;
import MapImportPaths;
import MDX;
import ModelImport;
import ObjectIds;
import SkinnedMesh;
import SLK;
import TableModel;
import Utilities;
import WindowHandler;
import <glm/glm.hpp>;

/// The model, the map and the plan of an open import dialog.
struct ModelImportSession {
	/// The model tab's path: a file on disk (absolute) or a Hierarchy path.
	QString path;
	/// The map the dialog was opened for.
	const Map* opened_map = nullptr;
	fs::path map_root;
	/// Holds the model's bytes as last read, the model folder and the picked actions.
	model_import::ImportRequest request;
	std::expected<model_import::ImportPlan, std::string> plan;
	/// Set when Import found the plan changed and showed the new one instead of importing.
	bool plan_changed = false;
	QElapsedTimer changed_shown;
};

namespace {
	using model_import::ImportPlan;
	using model_import::ImportRow;
	using model_import::NewObject;
	using model_import::ObjectKind;
	using model_import::Origin;
	using model_import::RowAction;
	using model_import::RowKind;
	using model_import::RowState;

	/// False without a map, for a new map that was never saved and for the data/test map HiveWE starts with: none of them has a folder an
	/// import may write into.
	bool map_has_own_folder() {
		if (!map || !map->loaded || map->filesystem_path.empty()) {
			return false;
		}
		std::error_code ec;
		return !fs::equivalent(map->filesystem_path, fs::absolute(fs::path("data") / "test map", ec), ec);
	}

	QString native(const fs::path& path) {
		return QDir::toNativeSeparators(QString::fromStdWString(path.wstring()));
	}

	bool is_mdx(const QString& path) {
		return path.endsWith(".mdx", Qt::CaseInsensitive);
	}

	std::string to_utf8(const QString& text) {
		return text.toUtf8().toStdString();
	}

	/// Text of an untrusted name, or a message holding one, as a widget may show it: bytes that are no UTF-8 and characters that move or
	/// hide other text become visible marks.
	QString printable(const std::string_view text) {
		QString result = QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
		for (QChar& character : result) {
			const QChar::Category category = character.category();
			if (category == QChar::Other_Control || category == QChar::Other_Format || category == QChar::Separator_Line
				|| category == QChar::Separator_Paragraph) {
				character = '?';
			}
		}
		return result;
	}

	/// A path has no place where a label may wrap: these invisible marks give it some.
	QString breakable(QString text) {
		for (const QChar mark : { QChar('\\'), QChar('/'), QChar('_') }) {
			text.replace(mark, QString(mark) + QChar(0x200B));
		}
		return text;
	}

	/// A message from the planner or executor as a sentence.
	QString sentence(const std::string_view message) {
		QString text = printable(message);
		if (text.startsWith("the ")) {
			text[0] = 'T';
		}
		return text.endsWith('.') ? text : text + ".";
	}

	QString counted(const std::size_t count, const QString& noun) {
		return QString("%1 %2%3").arg(count).arg(noun, count == 1 ? "" : "s");
	}

	QString size_text(const std::uint64_t bytes) {
		QString size = QLocale().formattedDataSize(static_cast<qint64>(bytes), 1, QLocale::DataSizeTraditionalFormat);
		return size.replace(" kB", " KB"); // as Windows and the mockups write it
	}

	/// A QMessageBox sizes itself narrow; this holds it at the mockup's width.
	void widen(QMessageBox* box) {
		if (auto* grid = qobject_cast<QGridLayout*>(box->layout())) {
			grid->addItem(new QSpacerItem(440, 0, QSizePolicy::Fixed, QSizePolicy::Fixed), grid->rowCount(), 0, 1, grid->columnCount());
		}
	}

	HiveWE* main_window() {
		for (QWidget* widget : QApplication::topLevelWidgets()) {
			if (auto* window = qobject_cast<HiveWE*>(widget)) {
				return window;
			}
		}
		return nullptr;
	}

	struct WaitCursor {
		WaitCursor() {
			QApplication::setOverrideCursor(Qt::WaitCursor);
		}
		~WaitCursor() {
			QApplication::restoreOverrideCursor();
		}
		WaitCursor(const WaitCursor&) = delete;
		WaitCursor& operator=(const WaitCursor&) = delete;
	};

	// --- The plan ---------------------------------------------------------------------------------------------------------------------------

	/// Fills the request with the model as it is now. An error says why it cannot be imported.
	std::expected<void, std::string> read_model(const QString& path, model_import::ImportRequest& request) {
		const fs::path file(path.toStdWString());
		request.model_name = to_utf8(QString::fromStdWString(file.filename().wstring()));
		request.model_bytes.clear();
		request.existing_path.clear();
		request.source = {};
		if (!file.is_absolute()) {
			if (hierarchy.map_file_exists(file)) {
				request.origin = Origin::map;
			} else if (hierarchy.file_exists(file)) {
				request.origin = Origin::game;
			} else {
				return std::unexpected("the model is no longer in the map or the game");
			}
			request.existing_path = to_utf8(path);
			return {};
		}

		// Before the file is looked at: the path of a pack entry names no file.
		if (const auto in_pack = model_import::read_pack_model(file, request)) {
			return *in_pack;
		}

		request.origin = Origin::folder;
		request.source = model_import::folder_file_source(file.parent_path());
		std::error_code ec;
		const std::uintmax_t size = fs::file_size(file, ec);
		if (ec) {
			return std::unexpected("the model file cannot be read");
		}
		// Before the whole file is read into memory.
		if (size > request.limits.model) {
			return std::unexpected(std::format("the model is larger than {} bytes", request.limits.model));
		}
		const auto reader = read_file(file);
		if (!reader) {
			return std::unexpected("the model file cannot be read");
		}
		request.model_bytes.assign(reader->buffer.begin(), reader->buffer.end());
		return {};
	}

	/// Reads the model again and plans its import. Writes nothing.
	void plan_session(ModelImportSession& session) {
		try {
			if (const auto read = read_model(session.path, session.request); !read) {
				session.plan = std::unexpected(read.error());
				return;
			}
			session.plan = model_import::plan_import(session.request, model_import::hierarchy_lookup(session.map_root, hierarchy));
		} catch (const std::exception& e) {
			session.plan = std::unexpected(std::string("the import could not be planned: ") + e.what());
		}
	}

	/// The model folder as typed, with the separators the planner takes.
	std::string model_folder_of(QString text) {
		text.replace('/', '\\');
		while (text.endsWith('\\')) {
			text.chop(1);
		}
		return to_utf8(text);
	}

	// --- What the dialog shows --------------------------------------------------------------------------------------------------------------

	ObjectKind object_kind(const ImportDestination destination) {
		return destination == ImportDestination::destructible ? ObjectKind::destructible : ObjectKind::doodad;
	}

	const slk::SLK& table_of(const ObjectKind kind) {
		return kind == ObjectKind::doodad ? doodads_slk : destructibles_slk;
	}

	QString base_setting(const ObjectKind kind) {
		return kind == ObjectKind::doodad ? "model_import/base_doodad" : "model_import/base_destructible";
	}

	QList<ImportChoice> category_choices(const ObjectKind kind) {
		QList<ImportChoice> choices;
		for (const auto& [key, value] : world_edit_data.section(kind == ObjectKind::doodad ? "DoodadCategories" : "DestructibleCategories")) {
			if (!value.empty()) {
				choices.push_back({ QString::fromStdString(key), QString::fromStdString(value.front()) });
			}
		}
		return choices;
	}

	/// The category (the base object's) and the ID of a new object copied from `base`.
	std::pair<QString, QString> object_defaults(const ObjectKind kind, const std::string& base) {
		const slk::SLK& table = table_of(kind);
		const slk::SLK& other = table_of(kind == ObjectKind::doodad ? ObjectKind::destructible : ObjectKind::doodad);
		QString category = QString::fromStdString(table.data("category", base));
		const QList<ImportChoice> categories = category_choices(kind);
		if (!categories.isEmpty() && std::ranges::none_of(categories, [&](const ImportChoice& choice) { return choice.key == category; })) {
			category = categories.front().key;
		}
		return { category, QString::fromStdString(next_sequential_custom_id(table, base, &other)) };
	}

	ImportObjectContent object_content(const ObjectKind kind, const QString& name, const QSettings* settings) {
		const slk::SLK& table = table_of(kind);
		const TableModel* model = kind == ObjectKind::doodad ? doodads_table : destructibles_table;

		ImportObjectContent content;
		for (const auto& [id, row] : table.row_headers) {
			if (!table.base_data.contains(id)) {
				continue;
			}
			QString label = model->data(id, "name", Qt::DisplayRole).toString();
			if (kind == ObjectKind::destructible) {
				const QString suffix = model->data(id, "editorsuffix", Qt::DisplayRole).toString();
				if (!suffix.isEmpty()) {
					label += " " + suffix;
				}
			}
			content.bases.push_back({ QString::fromStdString(id), QString("%1 (%2)").arg(label, QString::fromStdString(id)) });
		}
		std::ranges::sort(content.bases, [](const ImportChoice& a, const ImportChoice& b) {
			return a.label.compare(b.label, Qt::CaseInsensitive) < 0;
		});
		content.categories = category_choices(kind);

		const auto offered = [&](const QString& id) {
			return std::ranges::any_of(content.bases, [&](const ImportChoice& choice) { return choice.key == id; });
		};
		// The last one used, which this map may not have, else the first-time default.
		QString base = settings ? settings->value(base_setting(kind)).toString() : QString();
		if (!offered(base)) {
			const std::string_view first = model_import::default_object_base(kind);
			base = QString::fromUtf8(first.data(), static_cast<qsizetype>(first.size()));
		}
		if (!offered(base) && !content.bases.isEmpty()) {
			base = content.bases.front().key;
		}
		const auto [category, id] = object_defaults(kind, to_utf8(base));
		content.values = { name, base, category, id };
		return content;
	}

	/// The map folder and its top folders the allowlist takes a model in.
	QStringList model_folders(const fs::path& map_root) {
		QStringList others;
		std::error_code ec;
		for (fs::directory_iterator entry(map_root, ec), end; !ec && entry != end; entry.increment(ec)) {
			std::error_code type_ec;
			if (!entry->is_directory(type_ec)) {
				continue;
			}
			const QString name = QString::fromStdWString(entry->path().filename().wstring());
			if (name.compare("war3mapImported", Qt::CaseInsensitive) != 0
				&& map_import::validate_map_path(to_utf8(name) + "\\a.mdx", map_import::FileRole::model)) {
				others << name;
			}
		}
		others.sort(Qt::CaseInsensitive);
		return QStringList { "war3mapImported" } + others;
	}

	ImportDialogContent content_of_session(const ModelImportSession& session, const QSettings* settings) {
		const fs::path file(session.path.toStdWString());
		ImportDialogContent content;
		content.file_name = printable(to_utf8(QString::fromStdWString(file.filename().wstring())));
		if (file.is_absolute()) {
			content.source = "From " + native(file.parent_path());
			content.map_folder = native(session.map_root.parent_path()); // the path ends in a separator
			content.folders = model_folders(session.map_root);
		} else {
			const bool in_map = session.request.origin == Origin::map;
			QString path = session.plan ? printable(session.plan->object_model_path) : session.path;
			path.replace('/', '\\');
			content.source = in_map ? "From the open map" : "From the game files";
			content.no_copy_hint = QString(in_map ? "Already in the map" : "Part of the game") + ", so nothing is copied. The object points to\n"
				+ breakable(path);
		}
		QString name = QFileInfo(content.file_name).completeBaseName();
		name.replace('_', ' ');
		content.doodad = object_content(ObjectKind::doodad, name, settings);
		content.destructible = object_content(ObjectKind::destructible, name, settings);
		return content;
	}

	/// "Named by Effect.mdx (attachment).": the models that name the file of a row and by what.
	QString named_by(const ImportPlan& plan, const ImportRow& row) {
		QStringList parents;
		for (const model_import::EntryRef& use : row.uses) {
			if (use.model_row >= plan.rows.size()) {
				continue;
			}
			const QString by = use.by == model_import::NamedBy::emitter ? "particle emitter"
				: use.by == model_import::NamedBy::attachment           ? "attachment"
				: use.by == model_import::NamedBy::popcorn              ? "popcorn emitter"
																		 : "texture";
			const QString file = printable(plan.rows[use.model_row].path).section('\\', -1);
			const QString parent = QString("%1 (%2)").arg(file, by);
			if (!parents.contains(parent)) {
				parents << parent;
			}
		}
		if (parents.isEmpty()) {
			return {};
		}
		constexpr qsizetype named = 3;
		QString text = "Named by " + parents.mid(0, named).join(", ");
		if (parents.size() > named) {
			text += QString(" and %1 more").arg(parents.size() - named);
		}
		return text + ".";
	}

	ImportFileRow file_row(const ImportPlan& plan, const ImportRow& row, const bool effect_pack) {
		using Icon = ImportFileRow::Icon;
		const QString own_source = row.kind == RowKind::model ? "Model" : effect_pack ? "Effect pack" : "Model folder";

		ImportFileRow shown;
		shown.key = QString::fromStdString(row.key);
		shown.path = printable(row.target.empty() ? row.path : row.target);
		shown.detail = printable(row.note);
		const auto set = [&](const QString& source, const QString& state, const Icon icon) {
			shown.source = source;
			shown.state = state;
			shown.icon = icon;
		};
		switch (row.state) {
			case RowState::will_copy:
				set(own_source, "Will copy", Icon::none);
				break;
			case RowState::same_in_map:
				set(own_source, "Same in map", Icon::ok);
				break;
			case RowState::other_file:
				set(own_source, "Other file", Icon::warning);
				break;
			case RowState::same_as_game:
				set(own_source, "Same as game", Icon::ok);
				shown.detail = row.kind == RowKind::model ? "The model is exactly the game's, so the game's is used."
					: effect_pack                         ? "The file in the effect pack is exactly the game's, so the game's is used."
														  : "The file in the model's folder is exactly the game's, so the game's is used.";
				break;
			case RowState::differs_from_game:
				if (row.target.empty()) {
					set(own_source, "Not copied", Icon::error);
				} else {
					set(own_source, "New name", Icon::warning);
					shown.detail = "The game has another file as " + printable(row.path)
						+ (row.kind == RowKind::model ? ". The model is copied under a new name."
													  : ". This one is copied under a name only this model uses.");
				}
				break;
			case RowState::game_file:
				set("Game files", "Not copied", Icon::ok);
				break;
			case RowState::in_map:
				set("Map files", "Not copied", Icon::ok);
				shown.detail = effect_pack ? "Not in the pack. The model uses the map's file." : "Not beside the model. The model uses the map's file.";
				break;
			case RowState::missing:
				set({}, "Missing", Icon::error);
				break;
			case RowState::bad_path:
				set({}, "Bad path", Icon::error);
				break;
			case RowState::not_supported:
				set({}, "Not supported", Icon::error);
				break;
			case RowState::not_an_image:
				set(own_source, "Not an image", Icon::error);
				break;
			case RowState::too_large:
				set(own_source, "Too large", Icon::error);
				break;
			case RowState::unreadable:
				set(own_source, "Unreadable", Icon::error);
				break;
			case RowState::nested_model:
				set({}, "Not imported", Icon::warning);
				break;
		}
		if (row.kind == RowKind::child_model || row.kind == RowKind::nested_model) {
			QStringList sentences { named_by(plan, row), shown.detail };
			sentences.removeAll(QString());
			// The allowlist's reasons start in lower case.
			if (!sentences.isEmpty()) {
				sentences.back()[0] = sentences.back()[0].toUpper();
			}
			shown.detail = sentences.join(' ');
		}
		if (row.action) {
			shown.action = *row.action == RowAction::rename ? ImportFileRow::Action::rename
				: *row.action == RowAction::replace         ? ImportFileRow::Action::replace
															: ImportFileRow::Action::skip;
			shown.can_rename = !row.rename_path.empty();
		}
		return shown;
	}

	QList<ImportFileRow> file_rows(const ModelImportSession& session) {
		QList<ImportFileRow> rows;
		if (session.plan) {
			for (const ImportRow& row : session.plan->rows) {
				rows.push_back(file_row(*session.plan, row, session.request.source.effect_pack));
			}
		}
		return rows;
	}

	/// The notes below the table and the footer, for a plan with files.
	void describe_files(const ImportPlan& plan, const bool object, QList<ImportNote>& notes, QString& footer) {
		using Kind = ImportNote::Kind;
		/// Of the rows below the model's own, textures and child models apart.
		struct Counts {
			std::size_t copied = 0, new_names = 0, no_name = 0, missing = 0, unusable = 0;
		};
		Counts textures, children;
		std::size_t renamed = 0, skipped = 0, bad_paths = 0, listed = 0, files = 0, resolved = 0, plain_names = 0;
		bool model_renamed = false, model_skipped = false, copies_new_name = false, copies_new_child = false, model_new_name = false;
		QStringList replaced;
		for (const ImportRow& row : plan.rows) {
			const bool model = row.kind == RowKind::model;
			const bool child = row.kind == RowKind::child_model;
			if (row.kind == RowKind::nested_model) {
				++listed;
				continue;
			}
			++files;
			resolved += row.state == RowState::same_in_map || row.state == RowState::in_map || row.state == RowState::game_file
				|| row.state == RowState::same_as_game;
			if (!model) {
				Counts& counts = child ? children : textures;
				if (row.copy) {
					++counts.copied;
					plain_names += !row.target.contains('\\');
					// A new name that the imported model itself was to be given.
					if (row.target != row.path
						&& std::ranges::any_of(row.uses, [](const model_import::EntryRef& use) { return use.model_row == 0; })) {
						copies_new_name = true;
						copies_new_child = copies_new_child || child;
					}
				}
				counts.new_names += row.state == RowState::differs_from_game && row.copy;
				counts.no_name += row.state == RowState::differs_from_game && row.target.empty();
				counts.missing += row.state == RowState::missing;
				counts.unusable += row.state == RowState::not_an_image || row.state == RowState::too_large
					|| row.state == RowState::unreadable || row.state == RowState::not_supported;
			}
			if (row.action == RowAction::rename) {
				model_renamed = model_renamed || model;
				// A model that is skipped is not changed to name the new file.
				renamed += std::ranges::any_of(row.uses, [&](const model_import::EntryRef& use) {
					return plan.rows[use.model_row].action != RowAction::skip;
				});
			} else if (row.action == RowAction::replace) {
				replaced << printable(row.target);
			} else if (row.action == RowAction::skip) {
				model_skipped = model_skipped || model;
				skipped += !model;
			}
			model_new_name = model_new_name || (model && row.state == RowState::differs_from_game);
			bad_paths += row.state == RowState::bad_path;
		}

		if (renamed > 0) {
			notes.push_back({ Kind::warning, "Rename: the model copy in the map is changed to name the new file. Your own files are not touched." });
		} else if (model_renamed) {
			notes.push_back({ Kind::warning, "Rename: the model is copied under the new name. Your own files are not touched." });
		}
		if (!replaced.isEmpty()) {
			const qsizetype named = std::min<qsizetype>(replaced.size(), 3);
			QString names = replaced.mid(0, named).join(", ");
			if (named < replaced.size()) {
				names += QString(" and %1 more").arg(replaced.size() - named);
			}
			notes.push_back({ Kind::warning,
				breakable(QString("Replace: %1 %2 for everything in the map that already uses %3.")
							  .arg(names, replaced.size() == 1 ? "changes" : "change", replaced.size() == 1 ? "it" : "them")) });
		}
		if (skipped > 0) {
			notes.push_back({ Kind::warning, "Skip: the model uses the file the map already has, which may look different." });
		}
		if (model_skipped) {
			notes.push_back({ Kind::warning,
				object ? "Skip: the object uses the model the map already has, which may look different."
					   : "Skip: the model in the map stays as it is." });
			if (copies_new_name) {
				notes.push_back({ Kind::warning,
					QString("The model is not copied, so it does not use the %1 copied under new names.")
						.arg(copies_new_child ? "files" : "textures") });
			}
		}
		if (model_new_name) {
			notes.push_back({ Kind::warning, "The game has another model at this path: this one is copied under a new name." });
		}
		const auto differ = [&](const std::size_t count, const QString& noun) {
			if (count > 0) {
				notes.push_back({ Kind::warning,
					QString("%1 %2 from the game's files of the same name: copied under new names only this model uses.")
						.arg(counted(count, noun), count == 1 ? "differs" : "differ") });
			}
		};
		differ(textures.new_names, "texture");
		differ(children.new_names, "child model");
		if (textures.no_name > 0) {
			notes.push_back({ Kind::error,
				"No new name fits for " + counted(textures.no_name, "texture") + ", so the model shows the game's file instead." });
		}
		if (children.no_name > 0) {
			notes.push_back({ Kind::error,
				"No new name fits for " + counted(children.no_name, "child model") + ", so the game's file is used instead." });
		}
		if (textures.missing > 0) {
			notes.push_back({ Kind::error,
				counted(textures.missing, "texture") + (textures.missing == 1 ? " is missing. The model will show it untextured."
																			  : " are missing. The model will show them untextured.") });
		}
		if (children.missing > 0) {
			notes.push_back({ Kind::error,
				counted(children.missing, "child model") + (children.missing == 1 ? " is missing. The model will not show it."
																				  : " are missing. The model will not show them.") });
		}
		const auto unusable = [&](const std::size_t count, const QString& noun) {
			if (count > 0) {
				notes.push_back({ Kind::error,
					counted(count, noun)
						+ (count == 1 ? " cannot be used (see State) and is not copied." : " cannot be used (see State) and are not copied.") });
			}
		};
		unusable(textures.unusable, "texture");
		unusable(children.unusable, "child model");
		if (listed > 0) {
			notes.push_back({ Kind::warning, "Rows marked Not imported are only listed. Point at one to see why." });
		}
		if (const std::size_t below = textures.copied + children.copied; notes.isEmpty() && below > 0) {
			QString note = children.copied == 0 ? "Textures go to the exact path the model names."
				: textures.copied == 0          ? "Child models go to the exact path the models name."
												 : "Textures and child models go to the exact path the models name.";
			if (plain_names == below) {
				note += below == 1 ? " This one is a plain file name, so it goes to the top of the map folder."
								   : QString(" These %1 are plain file names, so they go to the top of the map folder.").arg(below);
			}
			notes.push_back({ Kind::plain, note });
		}

		const std::size_t copied = plan.files_to_copy;
		if (bad_paths > 0) {
			footer = QString("%1 to copy, %2 left out.").arg(copied == 0 ? QString("No files") : counted(copied, "file")).arg(bad_paths);
		} else if (copied == 0) {
			footer = resolved == files ? "Everything is already in the map." : "No files to copy.";
			if (resolved == files && std::ranges::any_of(plan.rows, [](const ImportRow& row) {
					return row.state == RowState::game_file || row.state == RowState::same_as_game;
				})) {
				footer = "Everything is already in the map or the game.";
			}
		} else {
			footer = QString("%1%2, %3. Written to the map folder at once.")
						 .arg(counted(copied, "file"), copied == files ? "" : " to copy", size_text(plan.bytes_to_copy));
		}
	}

	NewObject new_object(const ImportDestination destination, const ImportObjectValues& values, const ImportPlan& plan) {
		return NewObject {
			.kind = object_kind(destination),
			.id = to_utf8(values.id),
			.base_id = to_utf8(values.base),
			.model_path = plan.object_model_path,
			.name = to_utf8(values.name),
			.category = to_utf8(values.category),
		};
	}

	ImportDialogStatus status_of(const ModelImportSession& session, const ImportDestination destination, const ImportObjectValues& values) {
		ImportDialogStatus status;
		const bool object = destination != ImportDestination::files_only;
		if (session.plan_changed) {
			status.notes.push_back({ ImportNote::Kind::warning, "The list changed since it was made. Check it, then press Import again." });
		}
		if (object) {
			const std::string id = to_utf8(values.id);
			if (!is_valid_object_id(id)) {
				status.id_error = "ID must be exactly 4 letters or digits.";
			} else if (!id_free_for_doodads(id, doodads_slk, destructibles_slk)) {
				status.id_error = QString("ID '%1' is already in use.").arg(values.id);
			}
		}
		if (!session.plan) {
			status.notes.push_back({ ImportNote::Kind::error, breakable(sentence(session.plan.error())) });
			status.footer = "Nothing can be imported.";
			return status;
		}

		const ImportPlan& plan = *session.plan;
		if (plan.rows.empty()) {
			status.footer = "No files to copy.";
		} else {
			describe_files(plan, object, status.notes, status.footer);
		}
		if (!object) {
			status.can_import = plan.files_to_copy > 0;
			return status;
		}
		if (values.name.trimmed().isEmpty()) {
			status.notes.push_back({ ImportNote::Kind::error, "The object needs a name." });
			return status;
		}
		if (!status.id_error.isEmpty()) {
			return status;
		}
		const auto acceptable = model_import::check_new_object(new_object(destination, values, plan), doodads_slk, destructibles_slk, world_edit_data);
		if (!acceptable) {
			status.notes.push_back({ ImportNote::Kind::error, sentence(acceptable.error()) });
			return status;
		}
		status.can_import = true;
		return status;
	}

	/// The real file calls, or with --qa-offscreen the ones of import-fail.
	model_import::ImportFileOps file_ops(const QString& fault) {
		model_import::ImportFileOps ops = model_import::windows_file_ops();
		if (fault.startsWith("move=")) {
			const int failing = fault.mid(5).section(',', 0, 0).toInt();
			ops.move_file = [real = ops.move_file, failing, calls = std::make_shared<int>(0)](
								const fs::path& from, const fs::path& to
							) -> std::expected<void, std::string> {
				if (++*calls == failing) {
					return std::unexpected("Access is denied (injected)");
				}
				return real(from, to);
			};
			if (fault.endsWith(",delete")) {
				// Files that reached their place cannot be removed again.
				ops.delete_file = [real = ops.delete_file](const fs::path& file) -> std::expected<void, std::string> {
					if (!file.native().ends_with(L".hivewe-tmp")) {
						return std::unexpected("Access is denied (injected)");
					}
					return real(file);
				};
			}
		} else if (fault == "delete-old") {
			ops.delete_file = [real = ops.delete_file](const fs::path& file) -> std::expected<void, std::string> {
				if (file.native().ends_with(L".import-old.hivewe-tmp")) {
					return std::unexpected("Access is denied (injected)");
				}
				return real(file);
			};
		}
		return ops;
	}

	/// Keeps a tool tip shown for a QA picture off every screen.
	class HiddenToolTips : public QObject {
	  public:
		bool eventFilter(QObject* watched, QEvent* event) override {
			if (event->type() == QEvent::Polish && watched->inherits("QTipLabel")) {
				static_cast<QWidget*>(watched)->setAttribute(Qt::WA_DontShowOnScreen);
			}
			return false;
		}
	};

	/// A picture of the tool tip Qt shows for `text`.
	QPixmap tooltip_picture(const QString& text, QWidget* owner) {
		HiddenToolTips hidden;
		QApplication::setEffectEnabled(Qt::UI_FadeTooltip, false);
		QApplication::setEffectEnabled(Qt::UI_AnimateTooltip, false);
		qApp->installEventFilter(&hidden);
		QToolTip::showText(owner->mapToGlobal(QPoint(10, 10)), text, owner);
		QPixmap picture;
		for (QWidget* widget : QApplication::topLevelWidgets()) {
			if (widget->inherits("QTipLabel") && widget->isVisible()) {
				picture = widget->grab();
			}
		}
		QToolTip::hideText();
		qApp->removeEventFilter(&hidden);
		return picture;
	}

	/// A message box's text as the QA log shows it.
	QString box_text(const QMessageBox& box) {
		QStringList buttons;
		for (const QAbstractButton* choice : box.buttons()) {
			buttons << choice->text();
		}
		QString text = QString("box '%1': '%2' '%3' [%4]").arg(box.windowTitle(), box.text(), box.informativeText(), buttons.join(", "));
		if (!box.detailedText().isEmpty()) {
			text += " details '" + box.detailedText() + "'";
		}
		return text.remove(QChar(0x200B)).replace('\n', ' ');
	}

	/// QA: sizes a message box that is never shown as QMessageBox sizes a shown one (its labels wrap from 500 px on), so a picture of it
	/// looks the same. False when a label's text does not fit.
	bool size_hidden_box(QMessageBox& box) {
		box.ensurePolished();
		QList<QLabel*> labels;
		for (const char* name : { "qt_msgbox_label", "qt_msgbox_informativelabel" }) {
			if (auto* label = box.findChild<QLabel*>(name)) {
				label->setWordWrap(false);
				labels << label;
			}
		}
		box.layout()->activate();
		int width = box.layout()->totalMinimumSize().width();
		if (width > 500) {
			for (QLabel* label : labels) {
				label->setWordWrap(true);
			}
			box.layout()->activate();
			width = std::max(500, box.layout()->totalMinimumSize().width());
		}
		const int height = box.layout()->hasHeightForWidth() ? box.layout()->totalHeightForWidth(width)
															 : box.layout()->totalMinimumSize().height();
		box.resize(width, height);
		// A hidden widget gets no resize event yet, so the layout is told its rectangle.
		box.layout()->invalidate();
		box.layout()->setGeometry(box.rect());
		return std::ranges::all_of(labels, [](const QLabel* label) {
			return label->minimumSizeHint().width() <= label->width()
				&& (!label->hasHeightForWidth() || label->heightForWidth(label->width()) <= label->height());
		});
	}

	/// QA: the checks that a placed doodad or destructible draws the model its object names, with every texture found.
	void check_placed_mesh(
		const Doodad& doodad,
		const std::function<void(bool, const QString&)>& check,
		const std::function<void(const QString&)>& info
	) {
		const slk::SLK& table = doodads_slk.row_headers.contains(doodad.id) ? doodads_slk : destructibles_slk;
		fs::path expected = variation_model_path(fs::path(table.data("file", doodad.id)), table.data("numvar", doodad.id), doodad.variation);
		const QString wanted = QDir::fromNativeSeparators(QString::fromStdWString(expected.wstring()));
		if (!doodad.mesh || !doodad.mesh->mdx) {
			check(false, "no mesh");
			return;
		}
		const QString drawn = QDir::fromNativeSeparators(QString::fromStdWString(doodad.mesh->path.wstring()));
		const auto& model = *doodad.mesh->mdx;
		check(drawn.compare(wanted, Qt::CaseInsensitive) == 0,
			QString("viewport mesh '%1' (object file gives '%2'), model name '%3', %4 geosets, %5 textures")
				.arg(drawn, wanted, QString::fromStdString(model.name))
				.arg(model.geosets.size())
				.arg(model.textures.size()));
		for (std::size_t i = 0; i < doodad.mesh->textures.size() && i < model.textures.size(); ++i) {
			const QString name = QString::fromStdWString(model.textures[i].file_name.wstring());
			info(QString("texture %1 '%2' replaceable %3, placeholder %4, in the map %5")
					 .arg(i)
					 .arg(name)
					 .arg(model.textures[i].replaceable_id)
					 .arg(doodad.mesh->textures[i]->missing)
					 .arg(!name.isEmpty() && hierarchy.map_file_exists(model.textures[i].file_name)));
		}
	}
} // namespace

QString ModelEditor::shown_model_path() const {
	for (QWidget* widget = active; widget; widget = widget->parentWidget()) {
		if (const auto* tab = qobject_cast<ads::CDockWidget*>(widget)) {
			return tab->property("modelPath").toString();
		}
	}
	return {};
}

void ModelEditor::refresh_import_action() {
	const bool has_model = active && active->mdx;
	const bool importable = has_model && is_mdx(shown_model_path());
	import_action->setEnabled(importable);
	import_action->setToolTip(!has_model ? "Open a model to import it"
			: !importable               ? "Only .mdx can be imported. Use Save to MDX, then open that file."
										: "Import this model into the open map (Ctrl+I)");
}

void ModelEditor::import_listed_model(const QString& path) {
	if (!is_mdx(path)) {
		return;
	}
	preview_model(path);
	if (!tab_showing(path) && (preview_loading || !preview_queued.isEmpty())) {
		import_when_shown = true; // the dialog opens once the model is shown
		return;
	}
	ads::CDockWidget* tab = tab_showing(path);
	if (!tab && preview_tab && preview_path == path) {
		tab = preview_tab;
	}
	if (!tab) {
		return;
	}
	// A tab already on top of another dock area does not report that it was picked.
	if (auto* widget = qobject_cast<ModelEditorGLWidget*>(tab->widget()); widget && widget != active) {
		set_active(widget);
	}
	import_to_map();
}

void ModelEditor::import_to_map() {
	const QString path = shown_model_path();
	if (!active || !active->mdx || !is_mdx(path) || import_session || import_box) {
		return;
	}
	if (!map_has_own_folder()) {
		open_save_first_box();
		return;
	}
	open_import_dialog(path);
}

std::unique_ptr<QSettings> ModelEditor::import_settings() const {
	if (!HiveWE::qa_offscreen) {
		return std::make_unique<QSettings>();
	}
	if (qa_browser_settings.isEmpty()) {
		return nullptr;
	}
	return std::make_unique<QSettings>(qa_browser_settings, QSettings::IniFormat);
}

void ModelEditor::open_import_dialog(const QString& path) {
	try {
		auto session = std::make_shared<ModelImportSession>();
		session->path = path;
		session->opened_map = map;
		session->map_root = map->filesystem_path;
		{
			const WaitCursor wait;
			plan_session(*session);
		}

		const std::unique_ptr<QSettings> settings = import_settings();
		const QString kind = settings ? settings->value("model_import/kind").toString() : QString();
		const ImportDestination start = kind == "doodad" ? ImportDestination::doodad
			: kind == "destructible"                     ? ImportDestination::destructible
														 : ImportDestination::files_only;

		auto* dialog = new ImportToMapDialog(content_of_session(*session, settings.get()), start, this);
		dialog->setAttribute(Qt::WA_DeleteOnClose);
		import_bar->hide(); // the last result is not this import's
		import_dialog = dialog;
		import_session = std::move(session);

		dialog->changed = [this] {
			if (import_session) {
				import_session->plan_changed = false;
				refresh_import_status();
			}
		};
		dialog->folder_changed = [this] { replan_import(); };
		dialog->action_chosen = [this](const QString& key, const ImportFileRow::Action action) {
			if (!import_session || action == ImportFileRow::Action::none) {
				return;
			}
			import_session->request.actions[to_utf8(key)] = action == ImportFileRow::Action::rename ? model_import::RowAction::rename
				: action == ImportFileRow::Action::replace                                          ? model_import::RowAction::replace
																									: model_import::RowAction::skip;
			replan_import();
		};
		dialog->base_defaults = [](const ImportDestination destination, const QString& base) -> std::pair<QString, QString> {
			try {
				return object_defaults(object_kind(destination), to_utf8(base));
			} catch (const std::exception& e) {
				std::println(stderr, "Import to Map: no defaults for the base object: {}", e.what());
				return {};
			}
		};
		dialog->accept_requested = [this] { accept_import(); };
		connect(dialog, &QDialog::finished, this, [this, dialog] {
			if (import_dialog == dialog) {
				import_session.reset();
				import_dialog = nullptr;
			}
		});

		dialog->set_files(file_rows(*import_session));
		refresh_import_status();
		dialog->open();
	} catch (const std::exception& e) {
		discard_import();
		show_import_box(new QMessageBox(QMessageBox::Critical, "Import to Map", breakable("The model cannot be imported: " + sentence(e.what())),
			QMessageBox::Ok, this));
	}
}

void ModelEditor::replan_import() {
	if (!import_dialog || !import_session) {
		return;
	}
	try {
		if (import_session->request.origin == model_import::Origin::folder) {
			import_session->request.model_folder = model_folder_of(import_dialog->model_folder());
		}
		{
			const WaitCursor wait;
			plan_session(*import_session);
		}
		import_session->plan_changed = false;
		import_dialog->set_files(file_rows(*import_session));
		refresh_import_status();
	} catch (const std::exception& e) {
		std::println(stderr, "Import to Map: the plan cannot be shown: {}", e.what());
		import_session->plan = std::unexpected(std::string(e.what()));
		import_dialog->set_status({ .footer = "Nothing can be imported." });
	}
}

void ModelEditor::refresh_import_status() {
	if (!import_dialog || !import_session) {
		return;
	}
	try {
		import_dialog->set_status(status_of(*import_session, import_dialog->destination(), import_dialog->object_values()));
	} catch (const std::exception& e) {
		std::println(stderr, "Import to Map: the dialog cannot be checked: {}", e.what());
		import_dialog->set_status({ .footer = "Nothing can be imported." });
	}
}

void ModelEditor::accept_import() {
	if (!import_dialog || !import_session) {
		return; // a second click on a dialog that is closing
	}
	// A double click on Import must not also accept the list it has only just changed.
	if (import_session->plan_changed && import_session->changed_shown.elapsed() < QApplication::doubleClickInterval()) {
		return;
	}
	try {
		run_import();
	} catch (const std::exception& e) {
		import_session.reset();
		if (import_dialog) {
			import_dialog->reject();
		}
		// How far the import got is not known here.
		show_import_box(new QMessageBox(QMessageBox::Critical, "Import failed",
			breakable("The import failed: " + sentence(e.what()) + " Check the map folder and the object before saving."),
			QMessageBox::Ok, this));
	}
}

void ModelEditor::run_import() {
	const std::shared_ptr<ModelImportSession> session = import_session;
	ImportToMapDialog* dialog = import_dialog;

	// Save As closes no window, so the map or its folder may have changed since the dialog opened.
	std::error_code ec;
	if (!map_has_own_folder() || map != session->opened_map || map->filesystem_path != session->map_root
		|| !fs::equivalent(hierarchy.map_directory, session->map_root, ec) || ec) {
		dialog->reject();
		auto* box = new QMessageBox(QMessageBox::Warning, "Import to Map", "The map changed while the dialog was open. Nothing was imported.",
			QMessageBox::Ok, this);
		box->setInformativeText("Open Import to Map again for the map that is open now.");
		show_import_box(box);
		return;
	}

	// The files may have changed too: what gets imported is what was shown.
	const auto shown_plan = session->plan;
	const auto shown_bytes = std::move(session->request.model_bytes);
	const std::string shown_in_place = session->request.existing_path;
	const model_import::Origin shown_origin = session->request.origin;
	if (shown_origin == model_import::Origin::folder) {
		session->request.model_folder = model_folder_of(dialog->model_folder());
	}
	{
		const WaitCursor wait;
		plan_session(*session);
	}
	if (!model_import::same_plan(shown_plan, session->plan) || shown_bytes != session->request.model_bytes || shown_origin != session->request.origin
		|| shown_in_place != session->request.existing_path) {
		session->plan_changed = true;
		session->changed_shown.start();
		dialog->set_files(file_rows(*session));
		refresh_import_status();
		return;
	}

	const ImportDestination destination = dialog->destination();
	const ImportObjectValues values = dialog->object_values();
	const bool object = destination != ImportDestination::files_only;
	// Also checks the object, before any file is copied.
	const ImportDialogStatus status = status_of(*session, destination, values);
	if (!status.can_import || !status.id_error.isEmpty()) {
		dialog->set_status(status);
		return;
	}

	// Nothing can be accepted from here on.
	import_session.reset();
	dialog->accept();

	const model_import::ImportPlan& plan = *session->plan;
	const QString fault = std::exchange(qa_import_fault, QString());
	const auto result = [&] {
		const WaitCursor wait;
		return model_import::execute_import(plan, session->map_root, file_ops(fault));
	}();

	// The map folder has changed: marked before anything else can fail.
	if (result ? !result->written.empty() : !result.error().not_undone.empty()) {
		map->world_undo.mark_changed();
	}

	if (!result) {
		const model_import::ImportError& error = result.error();
		QString text = object ? "No object was created. " : "";
		QStringList not_undone;
		for (const std::string& line : error.not_undone) {
			not_undone << breakable(printable(line));
		}
		if (!not_undone.isEmpty()) {
			constexpr qsizetype listed = 8;
			text += "The map folder is NOT as it was before. These changes could not be undone:\n" + not_undone.mid(0, listed).join('\n');
			if (not_undone.size() > listed) {
				text += QString("\nand %1 more (see Show Details).").arg(not_undone.size() - listed);
			}
		} else if (error.removed_files > 0) {
			text += error.removed_files == 1 ? QString("The 1 new file already copied was removed.")
											 : QString("The %1 new files already copied were removed.").arg(error.removed_files);
		} else {
			text += "The map folder is as it was before.";
		}
		auto* box = new QMessageBox(QMessageBox::Critical, "Import failed", breakable("The import failed: " + sentence(error.message)),
			QMessageBox::Ok, this);
		box->setInformativeText(text);
		if (not_undone.size() > 8) {
			box->setDetailedText(QString(not_undone.join('\n')).remove(QChar(0x200B)));
		}
		show_import_box(box);
		return;
	}

	if (fault == "throw") {
		throw std::runtime_error("injected after the files");
	}

	QStringList leftovers;
	for (const std::string& file : result->leftovers) {
		leftovers << printable(file);
	}
	const std::size_t written = result->written.size();

	QString created;
	if (object) {
		const NewObject made_object = [&] {
			NewObject wanted = new_object(destination, values, plan);
			if (fault == "object") {
				wanted.category = "?"; // refused: no such category
			}
			return wanted;
		}();
		TableModel* table = made_object.kind == ObjectKind::doodad ? doodads_table : destructibles_table;
		std::expected<void, std::string> made;
		try {
			made = model_import::create_imported_object(made_object, doodads_slk, destructibles_slk, world_edit_data, [table](const auto& add) {
				table->addRow(add);
			});
		} catch (const std::exception& e) {
			made = std::unexpected(std::string(e.what()));
		}
		const QString kind = made_object.kind == ObjectKind::doodad ? "doodad" : "destructible";
		if (!made) {
			auto* box = new QMessageBox(QMessageBox::Critical, "Import failed",
				QString("The new %1 could not be created: %2").arg(kind, sentence(made.error())), QMessageBox::Ok, this);
			QString text = written == 0 ? QString("No files had to be copied. No object was created.")
				: written == 1          ? QString("1 file was copied into the map folder and is still there. No object was created.")
										: QString("%1 files were copied into the map folder and are still there. No object was created.").arg(written);
			if (!leftovers.isEmpty()) {
				text += "\nThe old content of replaced files could not be deleted: " + breakable(leftovers.join(", "));
			}
			box->setInformativeText(text);
			show_import_box(box);
			return;
		}
		created = QString("Created %1 %2 (%3)").arg(kind, printable(made_object.name), values.id);
		imported_object = { made_object.kind == ObjectKind::destructible, values.id, map };
	} else {
		imported_object = {};
	}
	// The object is no undo step either, and it may be all that changed.
	map->world_undo.mark_changed();

	if (const std::unique_ptr<QSettings> settings = import_settings()) {
		settings->setValue("model_import/kind",
			destination == ImportDestination::files_only ? "files" : destination == ImportDestination::doodad ? "doodad" : "destructible");
		if (object) {
			settings->setValue(base_setting(object_kind(destination)), values.base);
		}
	}

	const QString script_path = printable(plan.object_model_path).replace('\\', "\\\\"); // as written inside a script string
	const auto escaped = [](const QString& text) { return breakable(text).toHtmlEscaped(); };
	QStringList sentences;
	if (written > 0) {
		const bool model_copied = !plan.rows.empty() && plan.rows.front().copy;
		const auto children = static_cast<std::size_t>(
			std::ranges::count_if(plan.rows, [](const ImportRow& row) { return row.kind == RowKind::child_model && row.copy; })
		);
		const std::size_t textures = written - children - (model_copied ? 1 : 0);
		QStringList imported;
		if (model_copied) {
			imported << "<b>" + escaped(printable(plan.object_model_path).section('\\', -1)) + "</b>";
		}
		if (children > 0) {
			imported << counted(children, "child model");
		}
		if (textures > 0) {
			imported << counted(textures, "texture");
		}
		const QString last = imported.takeLast();
		sentences << "Imported " + (imported.isEmpty() ? last : imported.join(", ") + " and " + last) + ".";
	}
	if (object) {
		const QString kind = destination == ImportDestination::doodad ? "doodad" : "destructible";
		sentences << QString("Created %1 <b>%2 (%3)</b>.").arg(kind, escaped(printable(to_utf8(values.name))), values.id.toHtmlEscaped());
		sentences << "Save the map to keep the new object.";
	} else {
		sentences << "Save the map to update its import list.";
	}
	if (!leftovers.isEmpty()) {
		sentences << "The old content of replaced files could not be deleted: " + escaped(leftovers.join(", ")) + ".";
	}
	import_bar->show_result(sentences.join(' '), script_path, object);

	const QString map_name = QString::fromStdWString(session->map_root.parent_path().filename().wstring());
	statusBar()->showMessage(written > 0 ? QString("Imported %1 into %2").arg(counted(written, "file"), map_name) : created);
}

void ModelEditor::discard_import() {
	import_session.reset();
	if (ImportToMapDialog* dialog = import_dialog) {
		import_dialog = nullptr;
		// Its handlers use this window, which may be on its way out.
		dialog->changed = nullptr;
		dialog->folder_changed = nullptr;
		dialog->action_chosen = nullptr;
		dialog->base_defaults = nullptr;
		dialog->accept_requested = nullptr;
		disconnect(dialog, nullptr, this, nullptr);
		dialog->hide();
		dialog->deleteLater();
	}
	if (QMessageBox* box = import_box) {
		import_box = nullptr;
		disconnect(box, nullptr, this, nullptr);
		box->hide();
		box->deleteLater();
	}
}

void ModelEditor::show_import_box(QMessageBox* box) {
	box->setTextFormat(Qt::PlainText); // file names are not markup
	widen(box);
	import_box = box;
	connect(box, &QMessageBox::finished, this, [this, box] {
		if (import_box == box) {
			import_box = nullptr;
		}
		box->deleteLater();
	});
	if (HiveWE::qa_offscreen) {
		// A shown message box plays a sound: the script reads it and clicks its buttons while it stays hidden.
		std::println("Import to Map {}", box_text(*box).toUtf8().toStdString());
		return;
	}
	box->open();
}

void ModelEditor::open_save_first_box() {
	auto* box = new QMessageBox(QMessageBox::Warning, "Import to Map", "Save the map first.", QMessageBox::NoButton, this);
	box->setObjectName("importSaveFirst");
	box->setInformativeText("This map has no folder of its own, so there is nowhere to put the files.");
	QPushButton* save = box->addButton("Save As...", QMessageBox::AcceptRole);
	box->addButton(QMessageBox::Cancel);
	box->setDefaultButton(save);
	connect(box, &QMessageBox::finished, this, [this, box, save] {
		if (box->clickedButton() != save) {
			return;
		}
		HiveWE* window = main_window();
		// An offscreen run has nobody to pick a folder: the script gives one first.
		if (!window || (HiveWE::qa_offscreen && HiveWE::qa_save_as_folder.isEmpty())) {
			statusBar()->showMessage("Save As is not available");
			return;
		}
		// From the event loop, as the menu does it. The import is not continued: Import to Map is picked again.
		QTimer::singleShot(0, window, [window] { window->save_as(); });
	});
	show_import_box(box);
}

void ModelEditor::show_imported_object() {
	if (imported_object.id.isEmpty() || !map || map != imported_object.map) {
		return;
	}
	const std::string id = to_utf8(imported_object.id);
	if (!(imported_object.destructible ? destructibles_slk : doodads_slk).row_headers.contains(id)) {
		statusBar()->showMessage("The object is no longer in the map");
		return;
	}
	try {
		bool created = false;
		auto* editor = window_handler.create_or_raise<ObjectEditor>(nullptr, created);
		editor->select_id(imported_object.destructible ? ObjectEditor::Category::destructible : ObjectEditor::Category::doodad, id);
	} catch (const std::exception& e) {
		std::println(stderr, "Import to Map: the Object Editor cannot show the object: {}", e.what());
		statusBar()->showMessage("The Object Editor could not show the object");
	}
}

// --- --qa-model-editor-script steps of Import to Map -------------------------------------------------------------------------------------
// The list of steps is in model_editor.cpp. Nothing here sends input: widgets are driven through their own setters and slots.

QString ModelEditor::qa_import_shot(const QString& png) {
	QWidget* base = this;
	if (import_box) {
		base = import_box;
		if (!size_hidden_box(*import_box)) {
			std::println("Import to Map: text of the message is cut off");
			return {};
		}
	} else if (import_dialog && import_session) {
		base = import_dialog;
	}
	QPixmap picture = base->grab();
	{
		QPainter painter(&picture);
		if (base == this) {
			// grab() blends the viewport's alpha, which the screen does not: paint each shown viewport again, opaque.
			for (const auto& view : model_views) {
				if (!view || view->window() != this || !view->isVisible()) {
					continue;
				}
				const auto* message = view->findChild<QLabel*>("modelViewMessage");
				if (message && !message->isHidden()) {
					continue;
				}
				QImage frame = view->grabFramebuffer();
				if (frame.reinterpretAsFormat(QImage::Format_RGB32)) {
					painter.drawImage(QRect(view->mapTo(this, QPoint()), view->size()), frame);
				}
			}
		}
		for (const auto& [overlay, position] : qa_overlays) {
			const QSize size = overlay.deviceIndependentSize().toSize();
			painter.drawPixmap(std::clamp(position.x(), 0, std::max(0, base->width() - size.width())),
				std::clamp(position.y(), 0, std::max(0, base->height() - size.height())), overlay);
		}
	}
	qa_overlays.clear();
	return picture.save(png) ? QString("%1x%2").arg(picture.width()).arg(picture.height()) : QString();
}

int ModelEditor::qa_import_step(
	const QString& command,
	const QString& argument,
	const std::function<void(const QString&, const QString&)>& log
) {
	const std::function<void(bool, const QString&)> check = [&](const bool condition, const QString& text) {
		log(condition ? "PASS" : "FAIL", text);
	};
	const auto info = [&](const QString& text) { log("INFO", text); };
	const auto dialog_open = [&] { return import_dialog && import_session; };
	/// A path strictly below the result file's folder, or nothing.
	const auto below_results = [&](const QString& text) -> std::optional<fs::path> {
		std::error_code ec;
		const fs::path base = fs::weakly_canonical(fs::path(QFileInfo(qa_out).absolutePath().toStdWString()), ec);
		const fs::path wanted = fs::weakly_canonical(fs::path(text.toStdWString()), ec);
		const auto [end, ignored] = std::mismatch(base.begin(), base.end(), wanted.begin(), wanted.end());
		if (ec || base.empty() || end != base.end() || wanted == base || !fs::path(text.toStdWString()).is_absolute()) {
			return std::nullopt;
		}
		return wanted;
	};
	/// Steps that write into the map or change it run only on a map copy the run may write.
	const auto sandbox_map = [&] {
		if (map && map->loaded && !map->filesystem_path.empty() && below_results(native(map->filesystem_path.parent_path()))) {
			return true;
		}
		log("FAIL", "refused: the open map is not below the result file's folder");
		return false;
	};
	const auto dump = [&] {
		QStringList lines;
		lines << QString("toolbar action enabled %1, tooltip '%2'").arg(import_action->isEnabled()).arg(import_action->toolTip());
		if (dialog_open()) {
			lines += import_dialog->qa_describe();
		}
		if (import_box) {
			lines << box_text(*import_box);
		}
		if (!import_bar->isHidden()) {
			lines << QString("strip '%1', show button %2, script path '%3'")
						 .arg(import_bar->text().remove(QChar(0x200B)))
						 .arg(!import_bar->show_object_button()->isHidden())
						 .arg(import_bar->script_path());
		}
		lines << QString("status '%1'").arg(statusBar()->currentMessage());
		return lines;
	};

	if (command == "import" || command == "import-open") {
		// The toolbar action, as a click and Ctrl+I run it: the real path, with the open map.
		const bool enabled = import_action->isEnabled();
		if (map && map->loaded && map_has_own_folder() && !sandbox_map()) {
			return 0;
		}
		import_action->trigger();
		check(enabled && (dialog_open() || import_box),
			QString("action enabled %1, dialog %2, box %3").arg(enabled).arg(dialog_open()).arg(!import_box.isNull()));
	} else if (command == "import-kind") {
		const QStringList names { "files", "doodad", "destructible" };
		const int index = static_cast<int>(names.indexOf(argument));
		if (!dialog_open() || index < 0) {
			log("FAIL", "needs an import dialog and files, doodad or destructible");
		} else {
			import_dialog->set_destination(static_cast<ImportDestination>(index));
			check(static_cast<int>(import_dialog->destination()) == index, "destination chosen");
		}
	} else if (command == "import-field") {
		const QString field = argument.section('=', 0, 0);
		const QString value = argument.section('=', 1);
		const QStringList names { "name", "base", "category", "id" };
		if (!dialog_open()) {
			log("FAIL", "no import dialog");
		} else if (field == "folder") {
			check(import_dialog->set_model_folder(value), "model folder set");
			return 700; // read again shortly after the last key
		} else if (const int index = static_cast<int>(names.indexOf(field)); index >= 0) {
			check(import_dialog->set_object_value(static_cast<ImportObjectForm::Field>(index), value), field + " set");
		} else {
			log("FAIL", "needs name, base, category, id or folder");
		}
	} else if (command == "import-action") {
		const QStringList names { "rename", "replace", "skip" };
		const int index = static_cast<int>(names.indexOf(argument.section('=', 1)));
		check(dialog_open() && index >= 0
				&& import_dialog->choose_action(argument.section('=', 0, 0).toInt(), static_cast<ImportFileRow::Action>(index + 1)),
			"action chosen");
		return 200; // the dialog plans again from the event loop
	} else if (command == "import-accept" || command == "import-accept-twice") {
		if (!dialog_open()) {
			log("FAIL", "no import dialog");
		} else if (!below_results(native(import_session->map_root.parent_path()))) {
			log("FAIL", "refused: the dialog's map is not below the result file's folder");
			import_dialog->reject();
		} else if (!import_dialog->import_button()->isEnabled()) {
			info("Import is disabled");
		} else {
			QPushButton* button = import_dialog->import_button();
			button->click();
			if (command == "import-accept-twice") {
				button->click(); // the dialog is only deleted later, so this reaches it as the second click of a double click would
			}
			info(QString("clicked: dialog open %1, box %2, strip %3").arg(dialog_open()).arg(!import_box.isNull()).arg(!import_bar->isHidden()));
			return 100;
		}
	} else if (command == "import-cancel") {
		if (!dialog_open()) {
			log("FAIL", "no import dialog");
		} else {
			import_dialog->reject();
			check(!dialog_open(), "cancelled");
			return 100;
		}
	} else if (command == "import-box") {
		QAbstractButton* wanted = nullptr;
		if (import_box) {
			for (QAbstractButton* button : import_box->buttons()) {
				if (QString(button->text()).remove('&') == argument) {
					wanted = button;
				}
			}
		}
		if (!wanted) {
			log("FAIL", "no message with that button");
		} else {
			check(!import_box->isVisible(), "the message was never shown");
			wanted->click();
			check(!import_box, "clicked " + argument);
			return 1500;
		}
	} else if (command == "import-dump" || command == "import-info") {
		for (const QString& line : dump()) {
			info(line);
		}
	} else if (command == "import-expect") {
		const QString key = argument.section('=', 0, 0);
		const QString value = argument.section('=', 1);
		const QStringList lines = dump();
		const auto line_with = [&](const QString& start) {
			return std::ranges::any_of(lines, [&](const QString& line) { return line.startsWith(start) && line.contains(value); });
		};
		bool ok = false;
		if (key == "dialog") {
			ok = QString::number(dialog_open() ? 1 : 0) == value;
		} else if (key == "box-open") {
			ok = QString::number(import_box ? 1 : 0) == value;
		} else if (key == "enabled") {
			ok = dialog_open() && QString::number(import_dialog->import_button()->isEnabled() ? 1 : 0) == value;
		} else if (key == "footer" || key == "note" || key == "box" || key == "status") {
			ok = line_with(key);
		} else if (key == "row") {
			ok = line_with("row[");
		} else if (key == "strip") {
			ok = value.isEmpty() ? import_bar->isHidden() : line_with("strip");
		} else if (key == "id-error") {
			ok = dialog_open() && std::ranges::any_of(lines, [&](const QString& line) {
				return line.startsWith("object name") && (value.isEmpty() ? line.contains("id error ''") : line.section("id error", 1).contains(value));
			});
		} else {
			log("FAIL", "unknown key");
			return 0;
		}
		check(ok, ok ? "as expected" : "not as expected: " + lines.join(" / "));
	} else if (command == "import-copy") {
		qa_clipboard.clear();
		check(!import_bar->isHidden(), "result strip shown");
		import_bar->copy_button()->click();
	} else if (command == "import-clipboard") {
		check(!qa_clipboard.isEmpty(), QString("copied '%1'").arg(qa_clipboard));
	} else if (command == "import-show-object") {
		if (import_bar->isHidden() || import_bar->show_object_button()->isHidden()) {
			log("FAIL", "no Show in Object Editor button");
			return 0;
		}
		import_bar->show_object_button()->click();
		const auto editor = window_handler.get_open<ObjectEditor>();
		if (!editor) {
			log("FAIL", "no Object Editor");
			return 0;
		}
		const QStringList fields = (*editor)->qa_visible_fields(to_utf8(imported_object.id));
		check(!fields.isEmpty(), QString("Object Editor shows %1 field rows of %2").arg(fields.size()).arg(imported_object.id));
		for (const QString& line : fields) {
			if (line.contains("| dfil |") || line.contains("| bfil |") || line.contains("| dcat |") || line.contains("| bcat |")
				|| line.contains("| dnam |") || line.contains("| bnam |")) {
				info(line);
			}
		}
		if (!argument.isEmpty() && !argument.contains('/') && !argument.contains('\\') && !argument.contains(':')
			&& argument.endsWith(".png")) {
			(*editor)->resize(1280, 800);
			QApplication::processEvents();
			check((*editor)->grab().save(QFileInfo(qa_out).absoluteDir().filePath(argument)), "Object Editor picture saved");
		}
		(*editor)->close();
		return 300;
	} else if (command == "import-object") {
		const std::string id = to_utf8(argument);
		const bool doodad = doodads_slk.row_headers.contains(id);
		const bool destructible = destructibles_slk.row_headers.contains(id);
		if (!doodad && !destructible) {
			info("object " + argument + " absent");
			return 0;
		}
		const slk::SLK& table = doodad ? doodads_slk : destructibles_slk;
		QStringList fields;
		for (const char* field : { "name", "file", "numvar", "category", "tilesets", "texid", "texfile", "lightweight" }) {
			if (table.column_headers.contains(field)) {
				fields << QString("%1='%2'").arg(field, QString::fromStdString(table.data(field, id)));
			}
		}
		const auto shadow = table.shadow_data.find(id);
		const bool custom = shadow != table.shadow_data.end() && shadow->second.contains("oldid");
		info(QString("object %1 %2, custom %3, base '%4', in both tables %5: %6")
				 .arg(argument, doodad ? "doodad" : "destructible")
				 .arg(custom)
				 .arg(custom ? QString::fromStdString(shadow->second.at("oldid")) : QString())
				 .arg(doodad && destructible)
				 .arg(fields.join(", ")));
	} else if (command == "import-unsaved") {
		// With an argument (0 or 1) the unsaved mark the status bar reads must have that value.
		const bool marked = map->world_undo.has_changes_since_save();
		const QString state = QString("has_changes_since_save %1, differs_from_saved_state %2").arg(marked).arg(map->differs_from_saved_state());
		if (argument.isEmpty()) {
			info(state);
		} else {
			check(argument == QString::number(marked ? 1 : 0), state);
		}
	} else if (command == "import-place" || command == "import-placed") {
		const std::string id = to_utf8(argument);
		auto* viewport = main_window() ? main_window()->findChild<QOpenGLWidget*>("widget") : nullptr;
		if (!viewport || (!doodads_slk.row_headers.contains(id) && !destructibles_slk.row_headers.contains(id))) {
			log("FAIL", "needs the main viewport and an existing doodad or destructible id");
		} else if (command == "import-place") {
			if (!sandbox_map()) {
				return 0;
			}
			viewport->makeCurrent();
			const glm::vec3 middle(map->terrain.width / 2.f, map->terrain.height / 2.f, 0.f);
			const Doodad& placed = map->doodads.add_doodad(id, 0, middle, map->terrain);
			check_placed_mesh(placed, check, info);
			viewport->doneCurrent();
			map->world_undo.mark_changed();
		} else {
			int found = 0;
			for (const Doodad& doodad : map->doodads.doodads) {
				if (doodad.id == id) {
					++found;
					check_placed_mesh(doodad, check, info);
				}
			}
			check(found > 0, QString("%1 placed %2").arg(found).arg(argument));
		}
	} else if (command == "import-save") {
		if (main_window() && sandbox_map()) {
			main_window()->save();
			check(!map->world_undo.has_changes_since_save() && !map->differs_from_saved_state(), "saved");
		}
	} else if (command == "import-save-folder" || command == "import-save-as") {
		const auto folder = below_results(argument);
		if (!folder || !main_window()) {
			log("FAIL", "refused: the folder must be below the result file's folder");
		} else {
			HiveWE::qa_save_as_folder = argument;
			if (command == "import-save-as") {
				main_window()->save_as();
				info("map is now in " + native(map->filesystem_path));
			}
		}
	} else if (command == "import-new-map") {
		// As after New Map or the blank map: the map has no folder of its own. Its folder is left as it is.
		if (sandbox_map()) {
			map->filesystem_path.clear();
			info("the open map has no folder now");
		}
	} else if (command == "import-fail") {
		qa_import_fault = argument == "none" ? QString() : argument;
		info("next import fails: " + argument);
	} else if (command == "import-hd") {
		hierarchy.hd = argument == "1";
		replan_import();
		info(QString("HD %1").arg(hierarchy.hd));
	} else if (command == "import-extract") {
		const fs::path game_path(argument.section('|', 0, 0).toStdWString());
		const auto target = below_results(argument.section('|', 1));
		if (!target) {
			log("FAIL", "refused: the file must be below the result file's folder");
			return 0;
		}
		const auto sd = hierarchy.open_game_file(game_path, false);
		const auto hd = hierarchy.open_game_file(game_path, true);
		info(QString("game file '%1', tileset %2: SD %3 bytes, HD %4 bytes, views equal %5")
				 .arg(argument.section('|', 0, 0))
				 .arg(QChar::fromLatin1(hierarchy.tileset))
				 .arg(sd ? static_cast<qint64>(sd->buffer.size()) : -1)
				 .arg(hd ? static_cast<qint64>(hd->buffer.size()) : -1)
				 .arg(sd && hd && std::ranges::equal(sd->buffer, hd->buffer)));
		if (sd) {
			QFile file(QString::fromStdWString(target->wstring()));
			check(file.open(QIODevice::WriteOnly)
					&& file.write(reinterpret_cast<const char*>(sd->buffer.data()), static_cast<qint64>(sd->buffer.size()))
						== static_cast<qint64>(sd->buffer.size()),
				"SD file written");
		}
	} else if (command == "import-shortcuts") {
		// Shortcuts cannot fire in a window that is never active, so this lists who would take Ctrl+I.
		const QKeySequence wanted(Qt::CTRL | Qt::Key_I);
		int here = 0;
		int application_wide = 0;
		QSet<const QObject*> seen;
		for (const QWidget* top : QApplication::topLevelWidgets()) {
			for (const QAction* action : top->findChildren<QAction*>()) {
				if (action->shortcuts().contains(wanted) && !seen.contains(action)) {
					seen.insert(action);
					here += action == import_action && action->shortcutContext() == Qt::WindowShortcut;
					application_wide += action->shortcutContext() == Qt::ApplicationShortcut;
					info(QString("action '%1' of %2, context %3, enabled %4")
							 .arg(action->text(), top->metaObject()->className())
							 .arg(static_cast<int>(action->shortcutContext()))
							 .arg(action->isEnabled()));
				}
			}
			for (const QShortcut* shortcut : top->findChildren<QShortcut*>()) {
				if (shortcut->keys().contains(wanted) && !seen.contains(shortcut)) {
					seen.insert(shortcut);
					application_wide += shortcut->context() == Qt::ApplicationShortcut;
					info(QString("shortcut of %1, context %2").arg(top->metaObject()->className()).arg(static_cast<int>(shortcut->context())));
				}
			}
		}
		check(here == 1 && application_wide == 0 && !parentWidget(),
			QString("Import to Map takes Ctrl+I in the Model Editor window only (%1 here, %2 application wide)").arg(here).arg(application_wide));
	} else if (command == "import-menu" || command == "import-menu-pick") {
		// The model list's menu for a row. It is built but never shown (a shown menu would grab the mouse).
		const std::unique_ptr<QMenu> menu(browser->create_model_menu(argument.toInt()));
		if (!menu) {
			log("FAIL", "no such row");
			return 0;
		}
		QStringList entries;
		for (const QAction* entry : menu->actions()) {
			entries << QString("%1 (%2)").arg(QString(entry->text()).replace('\t', ' '), entry->isEnabled() ? "enabled" : "disabled");
		}
		info(entries.join(", "));
		QAction* import_entry = menu->actions().front();
		if (command == "import-menu-pick") {
			check(import_entry->isEnabled(), "Import to Map picked");
			import_entry->trigger();
			return 0;
		}
		menu->setActiveAction(import_entry);
		menu->ensurePolished();
		menu->resize(menu->sizeHint());
		const QRect row = browser->row_rect(argument.toInt(), this);
		qa_overlays = { { menu->grab(), QPoint(row.left() + 185, row.center().y()) } };
	} else if (command == "import-tip") {
		qa_overlays.clear();
		auto* toolbar = findChild<QToolBar*>("modelEditorToolbar");
		QWidget* target = nullptr;
		QString text;
		if (argument == "toolbar" && toolbar) {
			target = toolbar->widgetForAction(import_action);
			text = import_action->toolTip();
		} else if (argument == "copy" && !import_bar->isHidden()) {
			target = import_bar->copy_button();
			text = target->toolTip();
		} else if (argument == "id" && dialog_open()) {
			target = import_dialog->id_field();
			text = target->toolTip();
		}
		if (!target || text.isEmpty()) {
			log("FAIL", "needs toolbar, copy (with a result strip) or id (with a bad ID)");
			return 0;
		}
		const QPixmap tip = tooltip_picture(text, this);
		QWidget* base = argument == "id" ? static_cast<QWidget*>(import_dialog.data()) : static_cast<QWidget*>(this);
		QPoint position = target->mapTo(base, QPoint(0, target->height() + 3));
		if (argument == "id") {
			position.setX(position.x() + target->width() - tip.deviceIndependentSize().toSize().width());
		}
		qa_overlays = { { tip, position } };
		check(!tip.isNull(), QString("tool tip '%1'").arg(text));
	} else {
		log("FAIL", "unknown import step");
	}
	return 0;
}
