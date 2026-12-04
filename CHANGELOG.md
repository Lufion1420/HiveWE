# Changelog

This is the changelog for the Lufion fork of HiveWE. Versions follow the fork's own numbering; `v0.20` is the first packaged release of the fork and builds on upstream HiveWE `v0.10`.

---

## [Unreleased]

### New Features
- **Effect packs with Reforged models now work** — `.wmpack` 1.1 packs holding Reforged models (MDX version 1000 and up) now open in the Model Editor and can be imported into maps.
- **The map view shows particle effects** — Placed doodads, destructibles and units, as well as brush previews, now draw their models' particle effects, so effect-only models such as fog and falling leaves are visible and animate. Ribbon emitters are still not drawn on the map.
- **Model Editor shows each animation's index** — The Sequences panel has a new `#` column and the Sequence box puts the number before each name, starting at 0, so you can read off the value to pass to `SetUnitAnimationByIndex`.
- **Protected WarMash files are recognised** — Opening a protected WarMash map or source backup (Open Map (MPQ) or Map Protector) now says what the file is instead of reporting a failed archive.
- **Settings > Testing has a wmprotect path row** — It finds the packer in the WarMash folder of your "Another program" setup when the field is empty (or you can browse to `wmprotect.exe`) and shows its version, so you can see whether HiveWE can use it.
- **You can now open Build Protected WarMash Map** — Use Tools > Build Protected WarMash Map... (Flat themes) or the Protected WarMash Map button on the Home ribbon (old themes); a build now waits for a running wmprotect check instead of failing. Tested with the real wmprotect, but a built map has not yet been loaded in WarMash or the game, and building with the release engine key is untested.
- **Restore Source Backup brings back a protected map's source files** — File > Restore Source Backup restores them from the map's `.wmbak` backup into a new or empty folder and can then open the restored map; opening a `.wmbak` file also offers Restore. Restore has been tested with the real wmprotect.

### Bug Fixes
- **Faint pixels on classic (SD) Modulate layers are now cut out** — SD material layers using Modulate or Modulate 2x no longer draw nearly transparent pixels, matching WarMash.
- **Animations switch to a new key exactly on its keyframe** — The new value now applies at once instead of the previous one lingering for that frame; this also shifts particle effects on the map by about 1 ms.
- **Models without animations stay still in the Model Editor and previews** — Their looping texture and other global-sequence effects no longer animate there; the map view is unchanged.
- **Empty `.mdx` files are reported instead of loading as blank models** — The Model Editor and Browse Models now show an error for a file with no model data, and other model previews treat it as a failed load.
- **Models whose last texture animation has no keys now open** — Such models, which HiveWE's own Save to MDX or MDL conversion can write, used to fail to load. A damaged texture animation block is now refused with an error.
- **Burst ("squirt") particle emitters no longer stream continuously** — They now burst only when their emission entries are reached; an emitter with a single entry flashes once and does not repeat on later loops, as in the World Editor, and one with several entries that all have the same value emits nothing.
- **Particle emitter width and length are no longer swapped** — Emitter areas now have the right orientation, and line emitters spray along the correct axis.
- **Animation values on zero-length global sequences are no longer ignored** — Rotations and other such values now apply, so for example the stock Force Wall particles run along the wall.
- **A `wmprotect.exe` in a folder with `;` in its path is refused** — It cannot run from there, and HiveWE now says so and asks you to move or rename the folder.
- **An unusable packer path now says why instead of "not found"** — This covers a path that is too long, and a packer found in your WarMash folder whose folder contains `;`.
- **Protected WarMash build messages are clearer about files in use** — A locked output file is reported as unreadable and possibly in use, not as "not a protected WarMash file", and with source backup on, the file-in-use message says it can be the map file or the backup file.
- **Models placed on the map now draw their layers like the Model Editor preview**, including scrolling textures and texture flipbooks.
- **Billboard parts of models placed on the map now face the camera like in the Model Editor** — Camera-facing parts such as glows and flames now respect their locked axes and the node's own rotation, so they look the same on the map as in the preview.
- **Models with many bones now draw correctly on the map** — Models that use more than 255 bones (some large effects) or more than 4 bones per vertex (now up to 8) are drawn properly in the map view, and damaged skin data no longer crashes HiveWE: the affected part follows a single bone instead and a log line is written. This uses about 64 MB more GPU memory.
- **Saving a model keeps its animation order** — Saving from HiveWE (MDX or MDL) used to sort animations by start time, which could change the indices your scripts rely on; the file's order is now kept. Copies already saved in the changed order need to be exported again from the original.
- **Classic models keep their texture flipbooks** — HiveWE dropped them when loading standard-definition models older than version 1100 (including version 800), so copies written by Save to MDX, Edit MDL, the Doodad palette's merge export, or Map Protector (when it rewrote a model's attachment or particle paths) no longer animated. This is fixed, but copies already written that way must be exported again from the original.
- **The Doodad palette's merge export keeps flipbook frames and texture animations on the right textures** — Before, every merged layer pointed at a first texture animation that was not even written into the merged model, and flipbook frames could point at another model's textures.
- **A damaged or truncated texture no longer blanks a whole model or risks a crash** — It now shows a placeholder and writes a log line, whether the texture comes from the model's folder, your map or the game data.
- **Stock Warcraft III 3.0 maps no longer report false cliff-texture and doodad pathing errors** — Renamed 3.0 textures that exist only as .dds now load (fixing some objects that rendered white, black or red), as do .tga/.blp pathing textures, including your map's own imports, when only the .dds exists, and some doodads now get their skin data despite a letter-case mismatch in the game data. Definitive-edition-only models still do not load; saved map files are unchanged.
- **Damaged or unreadable images are reported by file name** — HiveWE logs the file and, for textures, shows a placeholder or blank texture instead of crashing on some of these files; missing-model messages now name the missing file too.
- **More damaged or unusual image files are handled safely** — They show a placeholder or an error instead of crashing HiveWE or corrupting its memory, and grey or odd-width images display correctly. Import Heightmap now reports an unreadable file and accepts BLP images and paths with non-ASCII characters.
- **Quotes and line breaks in map text no longer break the saved Lua or JASS script** — They are now escaped in GUI trigger text, string variable defaults, sound labels and paths, and ability order strings; backslashes in variable defaults are now written literally too. Custom script text is unchanged; not checked in the game.
- **Warcraft III 3.0 map files are no longer treated as imports** — `war3map.w3l`, `war3map.w3grp` and `war3mapPostProcessing.txt` are now part of the map: they are no longer listed in `war3map.imp`, shown by the Asset Manager (where the post-processing file could be deleted as unused) or renamed by Map Protector. Not checked in the game.
- **Saving a map no longer loses object-data fields HiveWE does not recognise** — They are now kept (for abilities, doodads and upgrades, such a field made saving fail instead), but text (.ini) export still leaves them out. Importing object data also keeps them and asks about conflicts that differ only in these fields. Not checked in the game.
- **20 Warcraft III 3.0 object data fields and gameplay constants are now recognised** — They include unit portrait and extra model fields (now shown in the Object Editor), item Tag, Equipment, Team Color and Editor Suffix, and six gameplay constants. Where a map keeps these unit fields in the skin file, HiveWE keeps their values but saves them to the main object file, as it already does for other skin fields.
- **Trigger Editor shows every trigger category** — Categories stored before their parent, in a parent loop or with a missing parent now appear (before, they disappeared along with their triggers). A related crash and circular-move bug in the drop handling is also fixed; drag and drop itself is still switched off.
- **Test Map no longer starts the game when the map script could not be updated** — For both JASS and Lua maps, the error box now says that Warcraft III was not started, so you do not test an old or missing script by mistake.
- **A Lua syntax error no longer puts a broken `war3map.lua` into your map** — Saving a Lua map now checks the script: if a mistake such as one in the map header or a custom-text trigger breaks it, the previous script is kept (the other map files are still saved) and HiveWE shows the line and whether it is in the map header, a trigger or generated code. Export MPQ also warns, `--resave` exits with code 3, and Map Protector refuses to pack only if its own rewrite broke a script that parsed before (an already broken script is packed with a warning).
- **Export MPQ now reports its result and keeps your old .w3x until the new one is ready** — It ends with a success, warning (the new map script could not be generated, so the archive's script is not up to date) or failure message, and replaces an existing file only after the new archive is complete and checked, instead of deleting it first, ignoring files that failed to add, or closing HiveWE when the old file could not be removed. A read-only target or a target inside the map folder is refused.
- **Saving no longer replaces your map script when trigger files are missing** — A map with a script (`war3map.j` or `war3map.lua`, in the root or under `scripts\`) but without `war3map.wtg` or `war3map.wct` used to have it replaced by a regenerated one, losing the code; every save path now keeps that script and writes no trigger files or new script. HiveWE shows a notice on open, disables trigger editing for that map, and warns once per save when placed units or items, regions, players or forces changed, because the kept script does not include those changes.
- **Scripts under `scripts\` are no longer left out when unpacking or protecting a map** — Opening an archive with no file list now extracts a script stored there, and Map Protector's trigger-string and asset-path rewrites now cover it too.
- **Stock campaign maps such as humanx03 open despite custom objects whose base unit no longer exists** — Maps with a leftover custom object based on a unit missing from the game data (for example n003 based on nbsh) no longer fail to open. HiveWE opens the map and shows one warning listing the skipped objects, including how many placed units were left out; those objects are dropped the next time the map is saved.
- **`HiveWE --resave` no longer reports success when custom objects were dropped** — If custom objects with an unknown base id were skipped on load and are therefore missing from the saved map, `--resave` now exits with code 5 instead of 0. A script compile failure (exit 3) still takes priority but now also reports the skipped objects.
- **A map that passes the open check but fails while loading shows an error instead of crashing** — If a map still fails during loading, HiveWE now shows a message naming the cause (for example a custom unit based on an id missing from the object data) and opens a blank map instead of crashing.
- **Open Map (MPQ) and Map Protector refuse archive entries that would write outside the target folder** — Entries with absolute paths, drive letters, `..` parts or Windows device names (CON, NUL, COM1 ...) now fail the unpack with an error instead of writing files elsewhere on disk. Maps whose archive actually holds such entry names are no longer opened or protected; import-list entries the archive does not contain are still skipped.
- **Change Tileset no longer leaves stale tile indices in undo or the terrain clipboard** — When the tile list changes (a tile removed, added or reordered), the undo history is cleared and the copied terrain selection is dropped, so Ctrl+Z or paste can no longer write a texture index that no longer exists into the map. Replacing only a tile's texture keeps both, and still marks the map as having unsaved changes.
- **Open Map (MPQ) and Map Protector no longer carry on after a file fails to extract** — If a file in a .w3x/.w3m archive cannot be extracted (damaged archive, unwritable target), HiveWE now shows which file failed and does not open the half-unpacked map; an optional file the archive simply lacks is still skipped quietly.
- **Saving doodads with short or long ids no longer corrupts war3map.doo** — Saving a map with a doodad whose id, skin id or item-drop id is shorter than 4 characters no longer corrupts war3map.doo; ids longer than 4 characters now refuse the save instead of writing a shifted file.
- **Startup map load failures show an error instead of crashing** — HiveWE now shows an "Opening map failed" error instead of silently crashing when the startup map can't be loaded because a data file is missing or damaged.
- **Object Editor New, Add and Copy dialogs only accept object ids of exactly 4 letters or digits** — Ids with non-ASCII characters, quotes, backslashes or spaces, which could break the generated map script, now keep the OK button disabled.
- **Browse Models animated tiles that failed to start are retried when the dialog is shown again** — Tiles no longer stay a still image after hiding and reopening the dialog, and dropping tiles no longer leaks them when the GL context cannot be made current.
- **A damaged .mdx model with a forged animation track count now fails to load with an error** — It no longer exhausts memory or crashes HiveWE.
- **Damaged or non-model .mdx and .mdl files no longer crash HiveWE or use up memory in the model viewers** — The Model Editor, Model Browser and Browse Models report them as unreadable, and `.mdl` files containing `/* */` comments, which could use up memory, are now read with the comments skipped.
- **Models with bad bone data are refused instead of drawing wrongly** — The Model Editor, Model Browser and Browse Models now reject damaged model files with invalid bone indices or looping bone parents.
- **Previewing or browsing many models no longer crashes HiveWE from running out of memory** — Memory use used to grow with each model.
- **Map Description and other map text fields show plain-text values and save your edits** — Map Properties and New Map fields (name, author, description, suggested players, player and force names) used to appear empty when the map file stored them as plain text, and edits to them were silently dropped. They now show the stored text and keep your edits.
- **Edited map text is stored as a trigger string** — Quotes and line breaks in these fields can no longer break the generated map script. New Map also stores its name and suggested-players text as trigger strings.
- **Change Tileset no longer crashes on map folders or imported tile textures with non-ASCII names** — Folder or file names the Windows code page cannot hold (for example Chinese or Cyrillic) now work in the Change Tileset dialog, and its import error messages show such paths correctly.
- **Change Tileset accepts tile textures with an upper-case extension** — Importing a tile texture such as `Tile.BLP` now works.
- **Maps in folders with non-ANSI names open, save and export correctly** — Opening, saving, Save As, exporting, recent maps and Test Map no longer crash or garble the path when the map folder name has characters outside the Windows code page (Cyrillic, Chinese, etc.), and the window title and map name show the real name.
- **Saving no longer fails halfway on imported files with non-ANSI names** — A file whose name has characters outside the Windows code page no longer aborts the save.
- **Object data export and import folder pickers handle non-ANSI folders** — Folders with such names can now be chosen.
- **HD (Reforged, v1800) models now load whole instead of being refused** — They open in the Model Editor and show thumbnails in Browse Models.
- **Model Editor: Save to MDX keeps the model's own version** — Models are no longer downgraded to v1200 on save, and a failed save shows a message instead of crashing.
- **Model Editor: a failed model open no longer throws, and "Open in Model Editor" opens the tab** — A model that cannot be opened now shows an error instead of an exception, and "Open in Model Editor" from the model browser now actually switches to the Model Editor tab.
- **Model Editor: failed Save to MDX and Edit MDL writes now warn, and non-ASCII folder paths work** — A write that fails shows a warning instead of failing silently, and models in folders with non-ASCII names can be opened and saved.
- **Edit in Object Editor no longer crashes when the browser's Custom filter hides the object** — The Object Editor browser now switches to All and selects the object.
- **Gameplay Constants has no blank gap above its first row, and Change Tileset spells "Additional Tiles" correctly** — The gap and the "Additonal Tiles" typo are gone.
- **Unit Properties and Gameplay Constants names display cleanly** — Player names in Unit Properties no longer show stray quote characters, and Gameplay Constants names are readable in the Flat Light theme and no longer show quote characters.
- **A theme that fails to load no longer stops HiveWE from starting** — HiveWE falls back to the Dark theme and shows a message.
- **A failed save no longer says "Map saved" or damages your map files** — If a save fails or is interrupted (disk full, read-only or locked file), the error is shown, and map files are written to a temporary file and swapped in so a failed write no longer truncates the existing good file. `--resave` exits with a non-zero code on these failures.
- **A failed map script step no longer puts a stale script into your map** — If the Lua temp file cannot be written, or JassHelper fails, times out or exits with an error, HiveWE keeps the map's previous `war3map.lua` / `war3map.j` instead of copying an old script (possibly from another map), and shows "Saved without a new map script" instead of "Map saved".
- **Map Protector reports a failed internal save and returns to your map folder** — The export shows the error, and the editor no longer stays pointed at a temporary folder.
- **New Trigger Editor variables no longer break the generated script** — Variables created in the Trigger Editor now default to type integer with clean flags, so the script no longer fails with "Undefined type udg_NewVariable". New variables also get unique names (NewVariable, NewVariable2, ...).
- **Doodads keep their skin when a map is loaded and saved** — A doodad that `war3map.doo` skins as a different type (for example FTtw shown as LTlt) used to lose that skin. The skin is now kept in `war3map.doo` and in the generated script, while newly placed doodads still use their own type as the skin.
- **Pressing OK in Scenario > Map Options no longer clears the map's global weather** — The weather list now shows every entry (the first one was missing and the entries had no usable ids), and the current weather is shown by name.
- **Map Options no longer clears the map's custom sound environment on OK** — The "Default" environment now also shows in the Custom Sound list.
- **The Map Info dialog shows and saves the water tint and fog colours correctly** — Red and blue were swapped before, and an unchanged dialog now keeps the colours' alpha byte.
- **Saved maps set the water colour when water tinting is on** — The generated map script now calls `SetWaterBaseColor` like the World Editor, so tinted water no longer falls back to the default colour in game. Not game-tested yet.
- **Start location priorities in the generated map script match the World Editor** — `SetStartLocPrio` and `SetEnemyStartLocPrio` are written in the World Editor's order with its values, and maps without priorities no longer get an empty `InitAllyPriorities`. Not game-tested yet.
- **Saving no longer closes HiveWE silently when object data has a field it cannot write** — The save is refused before any file is written, and a dialog names the object and field. Custom abilities losing their data on load, the usual cause, was already fixed earlier in this release.
- **Export > Binary package checks object data the same way** — A field that cannot be written now shows "Nothing was exported" instead of crashing and leaving a half-written folder.
- **Any other error during Save or Save As shows a "Saving failed" dialog** — The editor no longer closes, so you keep your open map and unsaved edits.
- **Map Protector restores the map folder after an object-data rewrite error** — A failed rewrite no longer leaves the folder half-protected.
- **LNI import: new custom abilities no longer rejected** — `validate_shadow_map` was calling `field_to_meta_id` with the custom object's own ID (e.g. `A060`), which is not yet in the SLK for brand-new objects. `AbilityMetaData.slk` keys most fields via `useSpecific` (e.g. `nameANfy`), so the code lookup failed and every such field was reported as "Unknown field", blocking the whole import. Fixed by using the parent (`oldid`) ID for field lookup on custom objects. Regression test added.
- **Scenario import dialog no longer appears when nothing changed** — `prompt_apply_scenario_import` now skips the dialog entirely when `compute_scenario_import_changes` returns empty. The Apply button was already disabled in this case, but the dialog still forced a confirmation click.
- **Maps with an unreadable format version are refused instead of crashing or corrupting data** — Opening a map HiveWE cannot read, such as a Warcraft III 3.0 map, used to crash the editor or load wrong data that a save would write back. HiveWE now shows a dialog naming the files and versions and leaves the open map and its unsaved edits intact; a refused .w3x writes nothing to your folders, and HiveWE also refuses to unpack over the folder of the map that is open. Warcraft III 3.0 maps now open (see New Features).
- **Saving a map no longer loses or corrupts map info data** — Map flag bits and force flag bits HiveWE does not recognize are now kept instead of dropped, and random unit tables are saved with their position count and keep their full size when a table ID is empty. Previously these could write a corrupted `war3map.w3i`.
- **Map Protector writes clean values for fields older maps do not store** — These fields are now written as 0 instead of garbage.
- **Map Protector refuses asset obfuscation on Warcraft III 3.0 maps** — It stops with a clear failure message instead of producing a damaged map.
- **Truncated or corrupt map files no longer crash the editor** — Opening a map with a damaged file (such as `war3map.w3i`, `war3map.w3e`, the doodad and unit files, triggers, regions, cameras, sounds, pathing or object data) now shows an error naming the file instead of crashing, and your open map keeps its unsaved edits. Invalid terrain offsets, out-of-range cliff or ground texture indices, and a pathing map too small for its terrain are refused the same way, and editing a map whose ground texture index equals its texture count no longer reads out of bounds in pathing. Not game-tested.
- **Change Tileset no longer loads placeholder ground textures in HD mode** — A doubled `_diffuse` suffix broke the lookup. SD tile textures now share the cache with the initial load instead of loading a duplicate copy.
- **Opening or creating another map after a Map Resize or Change Tileset no longer discards unsaved work silently** — Those actions cleared the undo history that the unsaved-changes prompt relied on, so HiveWE skipped the prompt. It now asks before replacing the map.
- **Change Tileset no longer reads past the tile table when a cell used a removed tile** — Maps with cells on a tile that the new tileset drops no longer risk a crash or garbage tiles.

- **Saving no longer changes a doodad's flag byte** — Doodads with flag state 3 were written back as 2, and flag bit 0x08 was dropped, on every save including v8 maps. Both are now preserved.
- **Damaged v12 or v13 doodad files are refused with a dialog** — Opening one shows an error and leaves your open map usable.
- **Units set to a random unit from a group keep their count on save** — The count was dropped, so the next load misread the unit file. Fixed for all unit file versions.
- **Empty item-set ids in unit files are saved at full size** — They were written as 0 bytes instead of 4, which shifted everything after them. Fixed for all unit file versions.
- **Saving a map with a unit or item id longer than 4 bytes is refused** — A dialog names the id and nothing is written. Before, the unit file was corrupted.
- **The Object Editor no longer accepts a 4-character id that is longer than 4 bytes** — Ids such as `hfoö` are rejected because they cannot be stored in map files.
- **Start locations in the generated map script are now numbered by position** — The script numbered start locations by player number instead of by position (0, 1, 2..., as the World Editor does), which was wrong for maps whose players are not numbered 0, 1, 2... such as Blizzard's Forgotten Hollow (players 1 and 10). Affects all map versions.
- **Trigger comparisons and arithmetic in the generated map script no longer write quoted operators** — Operators such as `"!="` were written with quotes, and in Lua "No unit"-style values were written as `null`. This made Lua scripts invalid, likely why the game refused HiveWE-saved Lua maps with GUI comparisons, and also affected JASS output. Operators are now written bare, and Lua uses `~=` and `nil`.
- **Lua map scripts saved by HiveWE are valid again for maps with custom-text triggers, odd trigger names or parameterless events** — Scripts were invalid or crashed at map start when a map had Lua code-library (custom text) triggers, trigger names with characters such as `'` or `=`, or events without parameters. HiveWE now skips custom-text triggers' globals and InitTrig calls in Lua like the World Editor, turns odd characters in trigger, region, camera and sound names into underscores, and no longer writes a trailing comma for events without parameters.
- **Variables and arrays in saved Lua maps get the World Editor's defaults** — Every array was declared with an empty-text default and every variable as nil, so maps comparing integer arrays crashed during map init (in game: black screen, music plays, no fade-in). Defaults are now per type (0, false, "", and nil or `{}` for handles). Confirmed in game on Blizzard's Forgotten Hollow with a hand-patched copy; the built fix is not game-tested yet.
- **Destructables and doodads that triggers refer to are assigned to their variable again** — When the creation number was below 1000, the generated script looked up the variable as "144" but declared it as "0144", so triggers using them found nothing (in Blizzard's Forgotten Hollow the start sequence stayed on a black screen). Affects all map versions, JASS and Lua.
- **Placed items that triggers refer to are linked in the saved map script** — Triggers using a placed item (`gg_item_` variables) got nothing in Lua and JASS, so for example the orbs at the first altar in Blizzard's Forgotten Hollow stayed visible instead of being hidden. A trigger reference whose unit or item type does not match the placed object is also skipped now, instead of writing an assignment to an undeclared variable in JASS.
- **Sounds in saved maps are set up the way the World Editor does it** — Dialogue voice lines keep their sound label, subtitles (speaker name and text keys) and facial animation, sound durations are read from the audio file instead of a wrong 0 or 1, channel and pitch are no longer forced to broken values on labelled sounds, and sound numbers are written as plain decimals. Before, voice lines could go silent, music could restart or play wrongly, and combat sounds could stay muted after a cinematic voice line (seen in Blizzard's Forgotten Hollow).
- **Saving a map no longer reports success when a file was not fully written** — If writing a map file is cut short or the file cannot be closed (for example when the disk is full), the save now fails instead of silently leaving a broken file.
- **Placed units with autocast abilities no longer break the saved map script** — The autocast order (for example Bloodlust set to autocast) was written as a list of characters, so Lua maps failed to load. Found in 61 stock maps by the new automated comparison. Not game-tested yet.
- **Lua GUI triggers converted to custom text run on map initialization again** — They are initialised and run like the World Editor does, and pure custom-script blocks no longer get an extra trigger object (for example "Cursed Flute" in Forgotten Hollow). This corrects a regression from an earlier fix in this release. Not game-tested yet.
- **Team count, game placement, race selection and forced start locations in the generated map script now match the World Editor** — The team count (`SetTeams`) used the number of forces, game placement was always written as "use map settings", and player races marked selectable also forced the start location. All of these are now set the way the World Editor does it, in both Lua and JASS. Not game-tested yet.
- **Placed units' team colour and gold mine amounts in the generated map script now match the World Editor** — The script now sets the team colour of placed units (taverns, mercenary camps, and units with a custom colour where the type allows it) and the gold amount of every gold mine, in both Lua and JASS. Before, both were dropped, so mines started with the default amount. Not game-tested yet.
- **Standard-definition models saved by newer Warcraft III versions that contain a camera now load in the Model Editor and Browse Models** — Many stock units (gnoll, bristleback, harpy witch, goblin land mine) failed to open with "Trying to read out of range of buffer" and now open normally.
- **Force "Share Vision" is read from and saved to the bit Warcraft III itself uses** — Stock and World Editor maps now show it ticked, and generated scripts include the vision calls. Vision ticked in earlier HiveWE builds is kept (the old 0x04 bit is read as vision and saved as 0x08). Maps saved by builds from 2026-08-09 until 2026-11-08 dropped stock vision (0x08) on save and may need Share Vision ticked again.
- **Model camera depth-of-field tracks are kept when a model is saved** — Saving a model in the Model Editor or rewriting it with the Map Protector used to drop the camera's depth-of-field tracks (IDUF, ELAF, PTSF), any unknown camera tracks and the camera variant byte. They are now preserved in .mdx output; converting a model to MDL still drops them.
- **Reforged (v1300+) models with lights are saved in the correct light layout** — Saving no longer writes the older light layout under a newer header. Light shadow casting, falloff and the new light tracks are now read and kept, and a v1800 model saved at an older version drops them cleanly. MDL text export still does not carry the new light fields.
- **The DILG chunk of 3.0 models is kept on save** — The geoset ids used for world picking were lost when a model was saved; they are now preserved.
- **Models with damaged light data fail to load with an error** — A light entry that is too small or runs past its chunk is now refused instead of being misread.
- **MDL text: negative static light attenuation round-trips correctly** — A value such as -5 is no longer exported as 4294967291.
- **Ctrl+Z after deleting or cutting doodads restores them again** — Undo restored nothing before, a regression from an earlier refactor.
- **Doodads and destructibles with a dot in their model file name now load that model** — A name such as `Fire.v2.mdl` was cut off at the first of its own dots when HiveWE looked for the file.

#### Triggers
- **Saving a map no longer moves custom script text from one trigger to another** — This hit maps with script triggers in several categories, including some World Editor maps resaved without any edit, and commented-out GUI triggers now keep their text too. Maps already saved by an older HiveWE load with each text on the trigger it was saved with, but a map saved that way twice may stay mixed up, so compare it with a backup.
- **Maps no longer open with triggers or script text missing** — Campaign maps human05 and undead02, whose trigger file HiveWE misread, now open with all their triggers. A trigger file or script text file that HiveWE cannot read completely now refuses the map with a message naming the file, because a save would have made the loss permanent.
- **Trigger Editor categories and variables are saved correctly** — A newly created category no longer risks producing a map that cannot be reopened, and deleting or moving variables now updates the saved data.
- **Maps with duplicated category ids no longer get script text written twice** — Saving now writes each trigger's custom script text only once.

#### Map Protector
- **Asset Path Obfuscation no longer wipes the object fields stored in a map's war3mapSkin.* files when it renames a path in them.**
- **Asset Path Obfuscation no longer fails on maps with a custom object whose base object is unknown** (for example humanx03's leftover unit on `nbsh`) — such an object is copied into the protected map's object data unchanged, and all other objects are still rewritten.
- **Asset Path Obfuscation now also rewrites renamed model and texture paths in custom objects with an unknown base id** (kept as raw bytes), so those objects no longer point at missing files. If that rewrite hits a file whose other objects have unwritable fields, the step now reports the error instead of leaving the path dangling.
- **"Remove listfile" now really leaves `(listfile)` out of the protected map** — The option was ignored before and `(listfile)` was always written into the protected archive.
- **Map Protector no longer leaves later reads and writes pointed at its temp folder when a map's terrain file (war3map.w3e) is truncated.**

#### Unsaved Changes
- **Quit, New Map and Open Map ask to save after any change that Save would write** — This now covers object data, triggers, map info, scenario and other settings, not only terrain and object placement edits, and the Exit button asks too instead of closing at once.
- **Closing the Trigger Editor no longer rewrites tabs you did not edit** — Opening a tab could change its line endings or a variable's flags even though you changed nothing.
- **Save includes the open tabs of a Trigger Editor opened from global search** — Text typed there was left out of the saved map while the editor stayed open.
- **New Map closes tool windows as Open Map does** — An editor left open could show, or write, the previous map's data.
- **Browsing the Tooltip Editor no longer changes objects** — Switching objects or levels stored the displayed tooltips as edits, which could replace `TRIGSTR_` text references and alter line breaks or colour codes.

#### Asset Manager
- **Asset Manager no longer lists files your map uses as unused** — It now finds references in any object field or comma list, model variations and portraits, any script or text file (including escaped backslash paths and `.mdl` spelling), text still unsaved in an open editor window, and audio, texture or model paths written with another or no extension. Game file overrides in other audio formats now show as Override.
- **Asset Manager deletes are safer** — Files and folders starting with a dot, such as `.git`, are no longer listed, so they cannot be deleted there. If you open another map or Save As to another folder after the list was built, nothing is deleted and the list is scanned again.

#### Saving
- **Save As no longer overwrites or mixes with files in another folder** — Saving a new map where a folder of the same name already held files silently overwrote that map. Save As now refuses a folder that already holds files, or one inside the map's own folder.
- **A failed Save As no longer redirects the next Save** — The next Save could write into the folder the failed Save As had targeted.
- **A failed write keeps the old `war3mapMisc.txt` and map script** — Both are now replaced safely, and the failure is reported.

#### Doodad Merge MDXs
- **Merge MDXs exports every selected doodad's geometry** — Before, it could crash or write a model with missing or broken geometry; the merged model now keeps correct materials, normals and animation timers, so effects such as moving water keep moving. The merged model has no animation sequences, so parts hidden in a doodad's Stand pose (such as tree stumps) are left out and other animations are held at the start of Stand.
- **A failed Merge MDXs save shows a warning instead of closing HiveWE** — File names with non-English characters now work too.

### New Features
- **HiveWE backs up your map files before each save from the editor** — The files saving can overwrite (`war3map*`, `scripts\war3map.j` / `.lua` and `conversation.json`, not imported assets) are copied to `%LOCALAPPDATA%\HiveWE\HiveWE\backups\<map name>-<id>\<date-time>\`, where `source.txt` names the map; copy them back to restore. HiveWE keeps the newest 10 (registry value `backupKeepCount`) plus the first of each editor session and of each day for 14 days; if a backup fails, the map is still saved and a warning tells you.
- **Change Tileset shows a preview and mapping per tile and can import custom tiles** — Each tile has a preview and a mapping, and removed tiles are repainted with a replacement you choose; the blight index is remapped too. You can import a BLP or TGA texture as a custom tile, saved into the map folder as a texture override. Everything is applied only on OK, all-or-nothing. DDS is rejected because Warcraft III would find the stock BLP first.
- **Model Editor has a toolbar, animation timeline, inspector docks and status bar, styled for Flat Dark and Flat Light** — The toolbar offers Open, Model Browser (shows or hides the panel), Wireframe, Reset Camera, Edit MDL, Save to MDX and a sequence picker. The timeline has play/pause, restart, scrub, loop and 0.5x/1x/2x speed, and the Sequences, Geosets/Materials (with per-geoset Show toggles) and Info (MDX version, drawn vertex and triangle counts) docks replace the old ImGui panels.
- **New Browse Models dialog, styled for Flat Dark and Flat Light** — The Object Editor's model picker offers model categories and counts, search, a thumbnail grid (each thumbnail renders once and is cached) and a live preview with an animation choice and model info; the Model Editor uses the docked Model Browser panel instead.
- **New "Flat Dark" and "Flat Light" themes (File > Settings > Theme)** — A modern flat look with the bundled Inter font, a compact menu bar and icon toolbar instead of the ribbon, the sidebar on the left with mode buttons, Minimap and the palette, Properties and Preview panels on the right, and a status bar (cursor position, tileset, map size, brush, saved state). The terrain palette uses Texture / Cliff / Deformation / Cell tabs, and all palettes scroll so the window fits small screens. The old Dark and Light themes are unchanged.
- **Flat themes: the Properties panel shows the selected unit or doodad** — A read-only panel lists type, owner with player colour, facing in degrees, hit points as a percentage with the absolute value, position, scale and other fields, and follows the selection live while you move, rotate or undo. With several objects selected it shows the first one plus a count. The Regions tab is still a placeholder.
- **Flat themes: more dialogs now match the theme** — The Settings, Unit Properties (including Edit Drop Item), Map Settings, Scenario Properties and Gameplay Constants dialogs follow Flat Dark and Flat Light instead of keeping the old look.
- **Flat themes: the Object Editor and more dialogs now match the theme** — The Object Editor, Create New Map, Asset Manager, Map Protector, Import Object Data, Item Tables, Config, Change Tileset and Tile Pathing dialogs follow Flat Dark and Flat Light.
- **Shortcut change: Ctrl+T now runs Test Map** — Ctrl+T used to toggle Wireframe; Wireframe moved to Ctrl+Shift+W.
- **New command-line options for automated testing** — `--qa-offscreen`, `--theme`, `--palette` and `--window-size` (see `--help`).
- **Command-line map resave (`HiveWE.exe --resave <in> <out>`)** — HiveWE loads a map folder and saves it to another folder without opening the editor. The exit code shows whether the save worked and whether the generated map script compiled (0 ok, 1 refused or failed, 2 wrong usage, 3 saved but the script did not compile, 4 no game data or OpenGL, 5 saved but custom objects with an unknown base id were skipped on load and are missing from the saved map). Used for automated comparisons against World Editor output.
- **Warcraft III 3.0 map info (`war3map.w3i` v39) can be read and saved** — HiveWE keeps the map's own version stamps when saving it.
- **Doodad files (`war3map.doo`) v12 and v13 can be read and saved** — The new doodad fields (group id, roll, pitch, lights) are kept, and a v12 or v13 file saves back as the same version. Roll, pitch and lights are not rendered or editable yet.
- **Unit files (`war3mapUnits.doo`) v12 and v13 can be read and saved** — These are the versions written by Warcraft III 1.32+ and Reforged. The version and subversion are kept on save.
- **Warcraft III 3.0 maps now open** — HiveWE reads and saves region files (`war3map.w3r` v7), keeping each region's camera blocker and minimap colour; a v7 file saves as v7 and older ones as v5. Camera files (`war3map.w3c` v3) are read and saved back unchanged. Damaged v7 or v3 files are refused with a dialog. Known gaps: some 3.0 models and textures log load errors, the new 3.0 camera script calls are not yet written to the map script, and this has not been tested in the game yet.
- **Model previews can be orbited with left-drag and start from the front of the model** — This applies to the Selection panel, the Model Editor and Browse Models, so a model no longer opens facing away from you.
- **Browse Models shows file sizes in MB** — You can see how large a model is before picking it.
- **Browse Models sidebar has "Models" and "VFX/SFX" filters** — Effect models can be separated from unit and doodad models.
- **Object Editor: double-clicking a model field opens the Browse Models picker** — The picker has a Path line, so typed paths and clearing the field still work, and it replaces the old model picker.
- **Browse Models tiles now animate** — Tiles in view play their Stand animation instead of showing still pictures, up to 12 at once, and pause while you scroll or when the window is inactive.
- **Model Editor: a model opened from a file now shows the textures stored in its folder** — They take priority over same-named game or map files, and models from different folders keep their own textures; the file name and extension must match the model's reference (a leading `.\` is accepted).
- **Model Editor draws effect models closer to the game** — Model previews there, in its model thumbnails and in the Object Editor model grid now draw layers in the right order, play texture flipbooks and scroll, rotate and scale textures (classic SD materials only), and layers with filter mode None no longer lose faint pixels (SD and HD). Placed objects in the map view are unchanged.
- **Camera-facing effect parts and large skeletons now display in model previews** — In Model Editor previews, Model Browser thumbnails and the Object Editor model grid, billboards such as glows and flames turn to that view's own camera, including single-axis locks, as WarMash draws them.
- **Models with more than 216 bones now draw correctly in those views** — Skin groups of up to 8 bones are supported too, so converted Storm effects with up to 833 bones display properly.
- **Model Editor has a docked Model Browser panel** — Its Folder, Game and Map tabs browse any folder on disk with its subfolders (folders starting with `_` stay hidden unless Show _ folders is ticked), the game's models and the map's imported models, with search, an animated Thumbnails list or a Compact list, and a remembered folder and settings. A picked model opens in a preview tab that is reused until you keep it (Keep Tab or Enter), Up/Down browses and Space plays or pauses; the panel replaces the Browse Models pop-up in the Model Editor, while the Object Editor picker is unchanged.
- **Test Map can start another program instead of Warcraft III, such as WarMash** — Under Settings > Testing, choose "Another program" and enter the program (`.exe` only, not batch files), one argument per line (`{map}` becomes the saved map's full path) and the working folder, or let "Set Up WarMash..." fill them in; HiveWE tells you if the program cannot be started or stops right away with an error. Warcraft III stays the default and behaves as before.
- **The Test Map button's hover text now says "Save and test the map"** — The old text named only Warcraft III, but the button can also start another program.
- **Test Map runs a VS Code project through WarMash, with its Lua code and imports** — With "Another program" set to WarMash, a map folder that a `warcraft.json` in its parent folder names as `mapdir` is now saved and run through the installed WarMash VS Code extension (0.2.0 or newer, with Node.js 22 or newer); other maps and the Warcraft III choice are unchanged. HiveWE shows why a project cannot run or why its run failed (Lua build errors with file and line; in-game Lua errors open no window), and Test Map will not start a second run of that map while one is open.
- **Model Editor has Game, Front, Side and Top views with direction and size guides** — These views are flat, without perspective (dragging to orbit returns to perspective), and a bar under the 3D view toggles a ground grid, a forward arrow and a 184-unit size figure and picks a Grey-green (default), Dark grey or Grey background. The view and these choices are remembered between sessions (Game view until you pick another), and Reset Camera now also undoes panning.
- **Open and import models straight from `.wmpack` effect packs** — The Model Editor's Open shows a tab for each model in a pack (the first 16), and the Model Browser's Folder tab lists every model inside your packs with preview, thumbnails and search. Import to Map takes a packed model's textures and child models from that pack; a texture the pack lacks comes from your map or the game files, never from files beside the pack.

#### Model Import
- **Import to Map copies a previewed model and its textures into the open map at once** — Use it from the Model Editor (Ctrl+I) or the Model Browser's right-click menu to check a file table first, then create a new doodad or destructible for the model or import the files only. The map must be saved in its own folder (not the bundled starting map), and for a model already in the game or the map nothing is copied.
- **Import to Map brings along the models an effect loads** — Models that an imported model loads as particle emitters or attachments, including the ones those load in turn (up to 4 levels and 64 models), are now copied with their textures, so you do not have to track them down yourself. Missing, looping, too-deep or damaged ones are listed in the import window and the import still finishes.
- **Import to Map does not silently overwrite or guess** — Name clashes with map files are renamed by default (you can choose Replace or Skip), and a model that differs from a game model at the same path is copied under a new name, never over the game model. A texture identical to a game file (even one stored under another extension) uses the game file, a different one is copied under a new name only this model uses, and missing or unsafe texture names are warned about and not copied.
- **Import to Map checks again before it writes** — If files were edited since the list was shown, nothing is imported until you check the updated list and press Import again. A failed copy is undone and creates no object, and anything that cannot be undone is listed.
- **Copy Script Path after an import** — It copies the model's path with doubled backslashes, ready to paste into a script string.
- **Current limits of Import to Map** — Only `.mdx` models are imported (a reference to an `.mdl` model is treated as the `.mdx` of the same name), popcorn emitter effect files are not imported, and the map changes cannot be undone.

---

## v0.21

### New Features

#### Map Protector
- New **Map Protector** window (Config ribbon) that exports a hardened copy of the current map or an external `.w3x` / `.w3m` / folder. The source is never modified.
- MPQ hardening: remove listfile, remove attributes, per-file encryption, and optional junk-file injection.
- Trigger/script hardening: remove GUI trigger data (`war3map.wtg`), and optional trigger-string inlining (strips `war3map.wts` after resolving `TRIGSTR_*` in the script and map info).
- Optional metadata sanitization (author, description, loading-screen text, map name).
- Asset path obfuscation: rename custom imports to flat random-hex names and rewrite matching references in object data, map info, MDX internals, and script string literals, with a dangling-reference safety check before packing.

#### Object Data Export / Import
- Export Object Editor modifications (units, items, abilities, buffs, upgrades, destructibles, doodads) as a binary or human-readable text package from the Home ribbon.
- Import with validation and conflict preview, per-object overwrite controls, and transactional apply with rollback on failure.
- Also supports importing raw `war3map.w3*` files from another map folder.
- Newly created objects from an import now appear correctly in a new Object Editor tab.

#### Scenario Properties
- New **Players / Forces** editor (Map ribbon) matching World Editor fields: controller, race, fixed start location, color, and force alliance flags.
- Always shows all 24 player slots; inactive (None) rows are dimmed.
- Players/Forces can be exported/imported as `scenario.json` alongside Object Data packages, with a field-level change preview.

#### Asset Manager
- Reworked into a stronger unused-file cleanup tool: stats header, type column, All / Unused filter, and bulk delete to the recycle bin.
- Full MDX scan (not only Object Editor–reachable models), override detection for stock game paths, and case-insensitive used/unused matching.

### Bug Fixes
- Fixed opaque SD models rendering invisible (alpha test incorrectly applied to Filtermode None).
- Fixed black models caused by missing mipmaps on non-DDS (TGA/PNG) textures.
- Fixed tiling textures collapsing due to limited UV packing range (now half-float UVs).
- Fixed force share-vision bit loading and race lobby-selectability generation.
- Fixed `TRIGSTR` next-id tracking that could collide with newly created strings.
- Doodad and unit palettes now sort alphabetically.
- Fixed Object Editor left-panel search focus stealing.
- Opening listfile-less `.w3x` maps is more reliable (extracts core `war3map.*` files by name).
- Fixes for listfile-less archives in Map Protector (core-file extraction + `war3map.imp` recovery), StormLib fabricated-name packing crashes, and several object-data field types (`modelList`, `pathingTexture`, extensionless icon/model paths).
- Window title version updated to **0.21**.

---

## v0.20

First packaged release of the fork. Highlights since upstream HiveWE `v0.10`:

### New Features

#### Object Editor
- Complete visual redesign into a modern, cleaner style with a matching color scheme.
- New **Custom** folder on every tab that collects all custom object data.
- Folders are collapsed by default; single click opens the right-side data panel.
- Active object data sorted alphabetically; stacked values shown inline; object IDs shown next to names; selected-object data has proper column headers with full-row click/highlight.
- Arrow-key navigation that also updates the right-side settings panel.
- Folder search for the icon settings.
- Ability object improvements: fixed hotkey fields, multi-select Option field, and a Buffs field with searchable list.
- Copy/paste objects with Ctrl+C / Ctrl+V; F2 rename fixes; fix for duplicate objects syncing renames.
- Editor state (active tab, open/closed folders) remembered across sessions.
- Custom object images read and displayed correctly.
- **O** shortcut to open the editor.

#### Regions
- New Regions palette with colored regions (toggle with **R**; regions only shown while palette is open).
- Region movement wired into undo/redo with cursor feedback. Fixed incorrect rect coordinates.
- Overlapping regions prioritize the smaller region on click; double-clicking a region moves the camera to it.

#### Terrain & Palettes
- Palettes reworked into a sidebar with a full visual redesign.
- Terrain copy/paste.
- Smooth tool is now gradual instead of instantly flattening.
- Add-water tool accounts for differing terrain heights.
- Brush size can be changed with Shift+Scroll.

#### Doodads & Units
- Selected doodads highlighted; drag placement now requires movement.
- Scale doodads with Shift+Scroll (works with multiple selected).
- Doodad palette gained a custom-doodads tab; unit palette can filter by custom units.
- Item Drop Table window (under the Units tab and when double-clicking pre-placed units).

#### Sidebar, Preview & Navigation
- Doodad/unit preview in the sidebar; arrow keys switch the previewed model.
- Minimap moved into the sidebar and is toggleable (off by default).
- Player start locations shown.

#### Model Editor & Rendering
- Model editor browser added; view made much larger.
- Animation dropdown to choose which animation effects play.
- SD/HD editable mesh rendering, particle rendering and visibility fixes, full sequence tokenization, SD model grid view.

#### MDX / MDL
- MDX/MDL round-trip tests plus reader/writer fixes.
- MDX camera and texture animations added.
- Fixed PREM1 loading; removed MDL block comments.

#### Tooltip Editor
- New tooltip editor that reads values from existing objects and hides raw WC3 color strings, with color-picker UX improvements.

#### Maps & General
- New-map creation popup with tileset tile preview.
- Saving shows a fading confirmation message.
- Quick access to the last three opened maps under **Files**.
- Config tab listing all editor shortcuts, grouped by category.
- Building the project now launches it automatically and kills old instances.
- New application icon, header redesign.

### Bug Fixes
- Fixed a crash when scrolling through certain assets in the Object Editor.
- Fixed doodad Z placement that previously mismatched in-game and differed from the World Editor.
- Fixed water pathing for units.
- Fixed pre-placement click that fired immediately without requiring drag movement.

---

## v0.10 *(upstream HiveWE)*

### New Features
- Gameplay constants editor.
- Map size and camera bounds editing.
- Required animation names support.
- Asset manager (unused file finding).
- Multithreaded resource loading.
- Terrain converted from AoS to SoA layout for performance.

### Bug Fixes
- Fixed tracy firewall requirement.
- Fixed CASC future race condition.
- Fixed tileset changing.
- Fixed ability meta-field resolution.
- Fixed unit selection.
- Fixed doodad palette height decimal.
- Fixed OpenGL data corruption.
- Fixed ramp/cliff updating.
- Fixed blend mode 0 opaque rendering.
- Fixed `TRIGSTR` in stringList.
- Fixed incorrect object editor ID duplication.
- Optimized SLK loading, cliff mesh loading, ground height calculation, hierarchy file open.

---

## v0.9 *(upstream HiveWE)*

### Bug Fixes
- Removed superfluous disconnect.

---

## v0.8 *(upstream HiveWE)*

### Bug Fixes
- Fixed version numbers.

---

## v0.7 *(upstream HiveWE)*

### Bug Fixes
- Disabled script settings (temporary).

---

## v0.6 *(upstream HiveWE)*

### New Features
- Added bullet (projectile) support.

### Bug Fixes
- Fixed incorrect mouse coordinates when pointing into void.

---

## v0.5 *(upstream HiveWE)*

### Bug Fixes
- README update.

---

## v0.3 *(upstream HiveWE)*

### New Features
- Remembers previously set Warcraft III directory.

### Bug Fixes
- Updated readme.
