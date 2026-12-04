---
description: Qt editor UI patterns for palettes, docking, models, and shortcuts
paths:
  - "src/main_window/**/*.cpp"
  - "src/main_window/**/*.h"
  - "src/main_window/**/*.ui"
  - "src/menus/**/*.cpp"
  - "src/menus/**/*.h"
  - "src/menus/**/*.ui"
  - "src/object_editor/**/*.cpp"
  - "src/object_editor/**/*.h"
  - "src/object_editor/**/*.ui"
  - "src/trigger_editor/**/*.cpp"
  - "src/trigger_editor/**/*.h"
  - "src/trigger_editor/**/*.ui"
  - "src/model_editor/**/*.cpp"
  - "src/model_editor/**/*.h"
  - "src/model_editor/**/*.ui"
  - "src/custom_widgets/**/*.cpp"
  - "src/custom_widgets/**/*.h"
  - "src/custom_widgets/**/*.ui"
---

# HiveWE Qt UI

Qt Widgets + docking (`ads::CDockManager`). Respect `.ui` layout files.

## Patterns

- `window_handler.create_or_raise<T>()` for singleton-like tool windows. A window showing map data must be opened this way with `WA_DeleteOnClose`, so `window_handler.close_all()` on a map change drops it. Save As closes nothing: before a destructive action on map-relative paths, re-check the map and its folder.
- `window_handler.close_all()` calls `close()`, which on a dialog goes through `QDialog::reject()`: a dialog whose `reject()` only cancels a run stays open. Only its window modality stops a map change during the run.
- Editor text (for example a Trigger Editor tab) reaches `map->triggers` only when saved or closed. A feature that only inspects the current state must read the open windows too, without writing into the map. One that outputs the map as Save does (Save, Test Map, protected build) calls `HiveWE::apply_open_editors()`, which writes that text into the open map.
- A window-modal dialog on the main window does not block the parentless Trigger and Object Editors. They are safe during it only while they have no save, load or application-wide shortcut.
- `Palette` subclasses for brush/context tools.
- Sidebar palettes orchestrated from `src/main_window/hivewe.cpp` — visibility vs active brush are separate.
- Models in `src/models/` — extend models, not duplicate widget state.
- `QShortcut` wiring close to the owning widget.

## Rules

- Verify Qt parent ownership or explicit cleanup for `new` allocations.
- Do not move parsing/resource loading into widgets unless that area already does.
- UX: active-state clarity, predictable toggles, low-noise feedback.
- User-facing values: prefer Warcraft coordinates/IDs over internal engine values.
- A combo filled from an SLK must be checked for the row-key and first-row pitfalls in `hivewe-file-formats.md`.
- Errors: Qt dialogs where surrounding code already does.
- Inside a `QWidget` subclass member, a free helper named `render` is hidden by `QWidget::render`: name it differently or qualify it.
- A `QMessageBox` cuts off text when an unbroken word is wider than its label. For outside text (paths, program output), check the `qt_msgbox_label` child: `minimumSizeHint().width()` within its width, `heightForWidth()` within its height.
- A `QMessageBox` that is never shown does not size itself: after `resize`, call its layout's `invalidate()` and `setGeometry(box.rect())` (`size_hidden_box` in `model_editor_import.cpp`).
- ADS parents only a dock area's current dock widget, and the Model Editor's model tabs share an empty objectName: list tabs with `dockArea(i)->openedDockWidgets()`, not `findChildren` or `dockWidgetsMap()` (reported 2026-11-28, not re-verified).
- `ColorButton::changeColor` has no `ShowAlphaChannel`, so a picked colour gets alpha 255 (ticketed as backlog).
- `HiveWE::save_current_map_as` creates the target folder and sets `hierarchy.map_directory` before `Map::save` runs, so a save refusal check must run before the folder picker, as `Map::ensure_unit_ids_fit` does. It refuses a target folder that is not empty or lies inside the map's folder before writing anything, and a failed save restores `map_directory`, `filesystem_path` and the map name; keep both.

- Shortcuts (074f2d1, 2026-11-22): Ctrl+T is Test Map, Ctrl+Shift+W is Wireframe, Ctrl+W is "Show or hide water". `HiveWE.ui` `actionTest_Map` had never been added to a widget, so Ctrl+T used to only toggle Wireframe.
- Layout traps (verified 2026-11-22): a `QStackedWidget` takes the largest `minimumSizeHint` of all pages (wrap tall pages in a `QScrollArea`); a `QComboBox` defaults to its longest item width; `FlowLayout::minimumSize()` is the widest laid-out row unless `set_shrinkable()` (opt-in) is used; `Palette::fit_to_column()` runs for every theme, so a palette layout change needs a check under the old Dark and Light themes too. New dialogs are captured in the old Dark and Light themes as well as the Flat ones.
- `QLayout::totalHeightForWidth()` returns -1 for a layout without height-for-width: check `hasHeightForWidth()` and fall back to `totalSizeHint()`.
- Unit/doodad selection edits (drag, rotate, nudge, undo of `UnitStateAction`) do not emit `Brush::selection_changed`. Read-only views of the selection need their own refresh: the Flat Properties panel polls from the 250 ms status timer, guarded by an address-in-vector check that is safe for read-only displays but not for edits.
- `Unit::health` is a percentage of max (-1 = default). WorldEditStrings `WESTRING_UNITCOLOR_xx` values contain literal quote characters; strip them before display.
- Qt stylesheets cannot target top-level `QTreeWidget` items: build per-item colours from palette tokens in code and rebuild them on `QEvent::PaletteChange`.
- Change Tileset (2026-11-24): `change_tileset` sets `Terrain::tile_list_changed`; `TerrainPalette::refresh` then clears the brush clipboard, and `TileSetter::save_tiles` clears undo only when the list changed, else calls `WorldUndoManager::mark_changed()` (a texture-only change must still mark the map unsaved). `reset_map_session` deletes all palettes, so New/Open map needs no explicit clipboard clearing. QA hooks that run Change Tileset must point `hierarchy.map_directory` at a temp folder (texture override files land there); `--qa-tileset-clipboard-check` writes only to a `QTemporaryDir`. Filed: Ctrl+V twice leaves `TerrainBrush` in pasting mode after `clear_clipboard` (return_mode); OK with no change marks the map unsaved (old code did too); the hook does not restore `hierarchy.map_directory` (harmless, app exits; `MapDirectoryRestore` in `asset_obfuscation.ixx` is the pattern).
- UIA Toggle on a `QPushButton` emits `toggled`, not `clicked`; the sidebar mode buttons use `toggled`.
- Trigger Explorer (2026-11-26): drag and drop is switched off by `TreeModel::supportedDropActions()` (Asana 1220928841134189). Triggers and variables with a missing category are listed directly under the map header, so do not assume the header's children are all categories.
- `QList::size()` streams through `QDataStream` as 64 bits: cast to the type the reader expects.

## External programs (verified 2026-11-28, pattern in `src/menus/test_launch_process.cpp`)

- A program that prints without pause: QProcess's own pipes on Windows buffer it without bound, also when drained from another thread. Use `ForwardedChannels` plus your own pipe.
- Qt adds `CREATE_NO_WINDOW` only when HiveWE has no console: set it yourself.
- Pipe handles and starting programs: see "Starting external programs" in `hivewe-core.md`.
- Never start a user-chosen `.bat` or `.cmd` with user or map paths: Qt quotes only arguments containing spaces or tabs and `cmd.exe` ignores backslash escapes, so metacharacters run commands. Test Map's other-program launch accepts only `.exe` (`test_launch::is_exe_program`); keep that.
- A file check on an offline UNC path blocks for about 21 s: mind which thread checks user-entered paths.

## Flat themes (074f2d1)

- Data: `data/themes/Flat.tokens` plus `Flat.qss.in`. `src/utilities/theme_tokens.ixx`: an unknown token is an error; `apply_with_fallback` goes Flat -> Dark -> unstyled.
- `src/main_window/theme.cpp`: palette, Inter from `data/fonts`, generated arrow PNGs in the cache dir, and `theme::icon` recolours the SVGs in `data/icons/flat`.
- `src/main_window/flat_chrome.cpp`: menu bar, toolbar forwarding to the ribbon buttons, columns, status bar. The old themes keep the ribbon.
- Flat themes draw a `QToolButton` without background or border, so dialog browse buttons are `QPushButton` (autoDefault off).
- `save_map_reporting_errors` is the one place that marks the map saved (`WorldUndoManager::mark_saved`). For undo state, an "unsaved?" check uses `has_changes_since_save()` (revision based), not `WorldUndoManager::has_pending_changes()` (stacks non-empty): they differ after `clear_all_undo`. Edits without an undo step: see "Unsaved-changes check" in `hivewe-core.md`. Each map load creates a fresh `WorldUndoManager`.

## Verification

Open affected window/palette; check shortcuts, focus, docking, save/reload if editing map data.
