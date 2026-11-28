# Storm VFX R4: open .wmpack effect packs (Asana 1220963798776370), implementation note

Status (ticket 1220963798776370):
- Orchestrator calls 2026-11-28 (user may overrule), deciding section 8: copy the test packs into `tests/fixtures/wmpack/`; read the tables as a stream.
- UI defaults still waiting on the user (section 7): one tab per model; one browser row per model; textures fall back from the pack to map/game data, never to files beside the pack.
- Later note from WarMash: re-read the "Engines" section of `effect-pack.md` before building.

Spec (link, do not copy): D:\Stuff\Warcraft_3_All_Assets\Projects\WarMash\docs\formats\effect-pack.md, WarMash commit 12e997ad
(2026-11-28 16:37, "Define .wmpack flag classes with an encrypted bit"). Test vectors: same folder, effect-pack-testdata\ (same commit).
Tags: [measured] = bytes or runs observed this session, [cited] = doc or code read, [inferred], unknown.

## 0. Evidence gathered
- Independent reference reader written from the spec alone (scratchpad r4\wmpack_ref.py, Python, read only). Its output on all 44
  test packs equals expected.txt line for line, order included (88 lines) [measured]. It also verifies the content hash: every hash in
  the vectors is correct [measured].
- oversize.wmpack: raw size field 268435457; the stream really inflates to 268435457 bytes (streamed check, 1 MiB chunks) [measured].
- encrypted_opaque.wmpack: 40 bytes, flags 1, header size 0, every field from offset 16 all 0xFF [measured]. Doing 3a/3b before 4 is
  what makes it "encrypted", not "bad_header_size".
- newer_minor.wmpack: minor 1, header size 48, record size 80, flags 0x80000000, entry flags 0x8000 on both records [measured].
- minimal.wmpack equals the example table of the spec byte for byte (161 bytes, table CRC 62C0ED5F) [measured].
- Real packs: C:\Users\mauri\Desktop\Model -Conversions WIP\Storm_VFX\_packs\ holds 150 .wmpack files in 10 groups, not 139
  [measured]. All 150 load; header minor 0, header size 40, flags 0 on all; 1579 entries, all ok: 1277 TEXR/BLP1/stored,
  152 MODL/MDX8/zlib, 150 META/JSON/zlib; no SIDE, no DDS or TGA, no names with folders, no ATCH or PREM chunks, MDX VERS 800 on all
  152 [measured]. 148 packs have 1 model, 2 have 2 (explosions\Pein_VFX_Explosion, rings_waves\Pein_VFX_PushRings) [measured].
  Every TEXR and MODL entry is byte-identical to the loose file in <group>\<Effect>\ [measured]. All 1304 TEXS strings have
  replaceable id 0 and resolve to an entry of the same pack [measured]. One loose BLP is not packed
  (Pein_VFX_BlackBurst\line09_1efc_part01_pm.blp, not referenced by the model) [measured]. Largest pack 14,772,094 bytes; largest raw
  entry 6,084,074 bytes [measured].
- META sample: {"models":[{"model","name","category"}],"tool":"vfx_pack 1.0","source":"Storm_VFX/auras/..."} [measured].

## 1. Spec against test vectors
No contradiction found. Notes:
- The "16-step check list" of the ticket: the spec has file checks 1-16 plus 3a and 3b, entry checks a-f at open and g-l on unpack.
- Checks 10-16 run per record (record 0 all of 10-16, then record 1). The vectors cannot tell this from "check 10 over all records,
  then 11", because each file breaks exactly one rule [inferred from spec "Test files"]. Follow the spec wording.
- Order inside step 4 when two faults coincide (output past raw size AND a stream broken later) is untested. Spec: stop at the first
  byte past raw size (h). Report h as soon as it happens, as the reference reader does.
- hash_mismatch (l) has no vector. HiveWE does not share content, so it MAY skip SHA-256 (no SHA library needed) [cited spec].

## 2. Where it plugs in today ([cited] file:line, read this session)
- Model Editor Open: ModelEditor::open_file, src/model_editor/model_editor.cpp:507-522 (filter "MDLX (*.mdl *.MDL *.mdx *.MDX)"),
  then show_model -> open_model (769-797): local_file -> load_model_from_disk; texture source ModelTextureSource::beside(path) (790);
  tab property modelPath = absolute generic path (795), matched by tab_showing (713-724, Qt case-insensitive compare).
- Model Browser preview: preview_model / start_preview_load (560-591) -> load_browser_model on a worker (model_folder.ixx:165-180:
  absolute path -> load_model_from_disk, which picks by extension .mdl/.mdx, 133-161). show_preview (659-711) builds the source with
  beside() when the path is absolute.
- Model Browser Folder source: scan_model_folder (model_folder.ixx:36-77) lists only is_folder_model (.mdx/.mdl, 25-28).
  is_underscore_folder (31-33) hides folders that start with "_": the real packs live in Storm_VFX\_packs, hidden by default.
- Thumbnails: model_thumbnail_cache.cpp texture_source_of (50-52, beside() for absolute paths), parse_async -> load_browser_model
  (55-69), file_key (768-786) stamps with fs::last_write_time only when the path is a regular file, else the game build stamp.
- Texture lookup: EditableMesh (src/resources/editable_mesh.ixx:265-282): replaceable id -> game texture; else texture_source.find()
  -> resource_manager.load_keyed<GPUTexture>(cache_key + flags, ModelTexture, flags); else load<GPUTexture>(file_name) through the
  Hierarchy, where GPUTexture(path) tries .tga, .blp, .dds in turn (gpu_texture.ixx:37-63). GPUTexture(const ModelTexture&, int)
  (66-82) reads texture.file with read_file, falls back to Textures/btntempw.dds and logs one line.
- ModelTextureSource (src/resources/model_texture_source.ixx): its comment (23-24) already says a .wmpack reader belongs in find(),
  ahead of the folder. Cache key "\0model:" + path + size + mtime (97-99); keys that start with NUL never meet a Hierarchy key
  (hivewe-rendering.md). ResourceManager key = key + T::name (resource_manager.ixx:78-81).
- Hierarchy lookup order (overrides -> local -> map -> CASC, hierarchy.ixx:104-160) is NOT touched by R4: the pack lookup runs before
  it, inside ModelTextureSource, only for models read from a pack.
- Not present in HiveWE: sidecar (.wmfx.json) reading (grep "wmfx|sidecar" in src: 0 hits) and child models loaded from ATCH/PREM
  paths (no hits in src/resources) [measured grep]. Engine rules 11 and 13 therefore have no consumer yet; SIDE entries are parsed
  and ignored.
- zlib: not a direct dependency. vcpkg_installed has zlib 1.3.1 (pulled in by overlay ports stormlib and casclib,
  overlay-ports/*/vcpkg.json), include/zlib.h is on the include path, CMakeCache already has ZLIB_LIBRARY_RELEASE zlib.lib
  [measured]. HiveWE_lib links no ZLIB target (CMakeLists.txt:69-93) and StormLib and CascLib are DLLs, so zlib symbols are not
  reachable without linking it [measured + inferred]. zlib1.dll is already in build/Agent/Release and in the deploy folder [measured].

## 3. Step 1: pure reader (no UI, no GL, no Qt)
Files: src/file_formats/wmpack.ixx (module WmPack), src/CMakeLists.txt (add the file), vcpkg.json ("zlib"), CMakeLists.txt
(find_package(ZLIB REQUIRED); target_link_libraries(HiveWE_lib PUBLIC ZLIB::ZLIB)), tests/wmpack_test.cpp, tests/CMakeLists.txt,
tests/fixtures/wmpack/ (vendored vectors and expected.txt), .gitattributes (*.wmpack binary; expected.txt -text: tab separated, LF).
Include zlib in the global module fragment (module; #include <zlib.h>): inflateInit is a macro.

API sketch (names are suggestions):
- struct PackRefusal { std::string code; std::string message; } (code = spec reason code; message = one clear line naming it)
- struct PackEntry { type[4], format[4], u16 compression, u16 flags, u32 version, u32 crc32, u64 data_offset, stored_size, raw_size;
  std::string name (stored bytes), key; Status {ok, skipped, unusable}; std::string reason; }
- class WmPack: static open(const fs::path&) and open_bytes(std::span<const u8>) for tests, both std::expected<WmPack, PackRefusal>;
  entries(); find(std::string_view name) by key, ok entries only; unpack(index) -> std::expected<std::vector<u8>, std::string code>;
  minor(); path, size and mtime as seen at open.
- Free functions: name_key, valid_name, split_pack_path (see step 2; pure, testable in step 1).

### File checks in this order; the first failing one is the code (all integers LE, unsigned)
 1  size < 40                                          short_file
 2  bytes 0-3 != "WMPK"                                bad_magic
 3  u16@4 != 1 (message names the version)             bad_major    (u16@6 minor: accept any value)
 3a u32@12 bit 0                                       encrypted
 3b u32@12 & 0x0000FFFE                                unknown_flag (bits 16-31 ignored)
    Nothing at offset 8 and nothing from offset 16 on is read or acted on before 3a and 3b pass.
 4  u32@8 header size < 40                             bad_header_size
 5  u32@20 record size < 72                            bad_record_size
 6  u64@32 != actual file size                         size_mismatch
 7  u32@16 entry count > 4096                          too_many_entries
 8  table_end > file size                              tables_out_of_file
    table_end = u64(hsize) + u64(count) * u64(rsize) + u64(strsize); at most about 2^44, no wrap in u64.
 9  crc32 of bytes [hsize, table_end) != u32@28        table_crc
 Per record i (at hsize + i*rsize; read only its first 72 bytes, skip bytes 72 to rsize): checks 10-16 for record i, then i+1.
 10 raw > 268435456                                    raw_too_large
 11 off < table_end, or off > size, or stored > size - off   data_out_of_range (subtract, never add)
 12 off % 16 != 0                                      misaligned_offset
 13 compression == 0 and stored != raw                 stored_raw_mismatch
 14 u64(noff) + u64(nlen) > strsize, or a name rule broken   bad_name
 15 key equals the key of an earlier record (any type) duplicate_name
 16 entry flags bit 0 set and the record is skipped or unusable by a-f   required_unusable
 Entry checks at open (status only, unless check 16 fires):
   a type not MODL/TEXR/SIDE/META -> skipped, no further entry checks
   b version != 1 -> unknown_version
   c format not listed (MODL: MDX8; TEXR: BLP1, "TGA ", "DDS "; SIDE and META: JSON) -> unknown_format
   d compression not 0 or 1 -> unknown_compression
   e TEXR key extension .blp/.tga/.dds must match BLP1/"TGA "/"DDS " -> format_extension
   f MODL key ends ".mdx", SIDE key ends ".wmfx.json", META key == "meta.json" -> name_form
 Entry flag bits 1-15 and reserved@52 are ignored.
Record fields: type 0, version 4, format 8, compression u16 12, flags u16 14, name offset 16, name length 20, data offset u64 24,
stored u64 32, raw u64 40, crc32 48, reserved 52, hash[16] 56.

Name rules (check 14), on the stored bytes: length 1-259; no byte below 0x20; strict UTF-8 by a hand-written validator (do not rely on
MultiByteToWideChar): refuse C0, C1, F5-FF, overlong E0 80-9F and F0 80-8F, surrogates ED A0-BF, above U+10FFFF (F4 90 and up),
cut sequences; no ":"; split at "/" and "\": no empty segment, none "." or "..". A stored "/" is legal for readers.
Key: "/" -> "\", A-Z -> a-z, every other byte unchanged (no Unicode folding, no locale).

### Unpack (entry level, lazily, one entry at a time)
Compression 0: the raw bytes are the stored bytes. Compression 1 (C zlib):
- inflateInit (windowBits 15, zlib wrapper only). Never inflateInit2 with +16 or +32 (accepts gzip) or negative bits (raw deflate).
- Output buffer of raw size, then a 1-byte scratch once it is full. Feed input in chunks of at most 1 MiB (avail_in/avail_out are uInt).
- Loop on inflate(Z_NO_FLUSH):
  Z_NEED_DICT (2, positive) -> bad_zlib. Any negative code except Z_BUF_ERROR -> bad_zlib (Z_DATA_ERROR also covers a bad Adler-32).
  A byte written into the scratch -> raw_size_mismatch, stop at once (h).
  Z_STREAM_END: avail_in > 0 or stored bytes not yet fed -> bad_zlib (i, trailing); total_out < raw -> raw_size_mismatch (j).
  No Z_STREAM_END after all stored bytes were fed (Z_BUF_ERROR with avail_in 0) -> bad_zlib (i, cut).
  Every iteration must consume input, produce output or end: guard against a loop without progress.
- inflateEnd on every path (RAII). Z_MEM_ERROR: entry unusable, logged.
- Then crc32_z(raw) != record crc -> crc_mismatch (k), for compression 0 as well. SHA-256 (l) skipped unless content sharing comes.
- Raw size 0 with compression 1 must still be one complete stream (the scratch byte covers avail_out 0).
- An unusable entry is logged once and counts as absent; it never refuses the pack, also when required.
Memory: open() keeps the 72-byte record prefixes (at most 295 KB) and the names; unpack holds one raw buffer (at most 256 MiB) plus a
chunk. oversize.wmpack is refused by check 10 inside open(), before any inflate.

## 4. Step 2: Model Editor and browser
- Path form "<abs>\X.wmpack\Shot.mdx" (spec engine rule 1). split_pack_path: if the exact path is a regular file, it is no pack path
  (rule 3); else the prefix up to the end of the first segment ending ".wmpack" (ASCII case ignored) is the pack, the rest the entry
  (rule 4); nothing after it -> error "bare pack path" (rule 7), tested before any extension is appended; later .wmpack segments are
  part of the entry name (rule 8). Apply it only to paths from the Open dialog and the browser, never to strings inside an MDX.
- load_model_from_disk / load_browser_model (model_folder.ixx): a pack path opens the pack, finds the MODL by key, unpacks, then
  parse_drawable_mdx (MDLX magic + MDX::load + render_problem), all on the worker, all exceptions caught. A refused pack returns
  "<file> is not a readable effect pack: <message> (<code>)".
- ModelTextureSource gets a pack source (shared_ptr<const WmPack>, opened once per model load). find(): empty string -> nullopt
  (rule 12; replaceable ids are already handled earlier in EditableMesh); key of the texture.file_name bytes; an ok TEXR entry ->
  ModelTexture carrying the pack and entry index (or the unpacked bytes) instead of a file; no match or unusable -> nullopt, so the
  Hierarchy lookup runs as for any model (rules 9, 10, 15). No extension substitution inside the pack. For a pack model do NOT try the
  folder beside the pack (spec rule 9: pack, then the normal lookup; decision 6 in section 7).
- GPUTexture: a constructor branch for pack bytes (BinaryReader over the unpacked vector), source label "pack: <pack>|<entry>",
  the same btntempw.dds fallback and one log line on a decode or unpack failure.
- Cache key (rule 16): "\0wmpack:" + UTF-8 absolute pack path + "|" + pack size + "|" + pack mtime + "|" + entry key + "|" + crc32 + "|"
  (EditableMesh appends the flags). same_name_a and same_name_b then never share. Keep a small cache of opened packs under the same
  identity so the tables are not re-read per texture.
- Changes on disk: do not keep the pack handle open (it would block the packer of the user). At unpack, reopen and compare size and
  mtime with open(); a difference -> entry unusable ("pack changed on disk") and the caller reloads; CRC32 still guards the bytes.
- Open dialog: add *.wmpack. open_model: one tab per usable MODL (decision 2), title = entry name, modelPath = pack path + "\" + entry
  in generic form, so tab_showing finds it.
- Thumbnails: texture_source_of and file_key must use the pack. Stamp = pack mtime. Today an entry path is not a regular file, so it
  would get the game stamp and keep a stale thumbnail after a repack [cited model_thumbnail_cache.cpp:768-786 + inferred].
- Browser Folder source: list packs (decision 5). The QA hook at model_editor.cpp:1589 accepts only plain *.mdx names; offscreen QA
  needs a pack-path variant [cited].

## 5. Consumer-level risks of a crafted pack (pack content is as untrusted as a loose file)
- MODL bytes are an arbitrary MDX: always through parse_drawable_mdx, never MDX::load alone. Known reader gaps still apply: trackless
  last TXAN entry (Asana 1220968197774658), read_vector<float>(count * 12) 32-bit multiply near mdx_reader.cpp:750 (filed)
  [cited hivewe-file-formats.md]. MDX::load accepts any VERS, so a MODL marked MDX8 that holds v1000 bytes still loads; the container
  must not inspect payloads (spec) [cited].
- Memory: up to 256 MiB per entry is legal. The thumbnail cache parses on std::async workers, so several large entries at once
  multiply that: unpack one entry per load, free the compressed chunk, consider limiting parallel pack parses [inferred]. Real max 6 MB.
- Textures: a 256 MiB BLP/TGA/DDS reaches blp::load or SOIL exactly as a loose file would (existing risk, not new) [inferred]. GPU
  textures are created on the GL thread, so the unpack in find() happens there too; a 256 MiB inflate would stall the UI (real BLPs are
  at most a few MB) [inferred]. Option: unpack the texture entries of the model on the worker with the model and hand over the bytes.
- Names: entry names are never used as filesystem paths in R4, so no traversal. A later feature that extracts entries to disk needs
  Windows rules the spec lacks (segments ending in "." or " ", reserved names), see ModelTextureSource::contained_name [inferred].
- texture.file_name is an fs::path built from the MDX bytes through the system code page (mdx_reader.cpp:353, contained_name comment).
  Take the bytes back with .string() inside try/catch and treat a throw as no pack match. Non-UTF-8 MDX bytes can never match a pack
  name (names are UTF-8), which fits spec rule 10a [inferred].
- tab_showing compares with Qt Unicode case folding; two entries differing only in non-ASCII case are distinct in the spec and could
  map to one tab (edge case: file it, do not chase) [inferred].
- A SIDE entry is ignored (HiveWE has no sidecar support); the model draws as plain MDX, which rule 13 allows [cited spec].
- Read only throughout: no writer, no repack; Save MDX of a pack model writes a loose file.

## 6. Tests
Step 1 (tests/wmpack_test.cpp, no GL, no Qt):
1. Table-driven over the vendored expected.txt: the load or refuse code of each pack; for loaded packs every entry in record order with
   name, type, status, raw size, crc32, reason. Parse the file (tabs, "#" comments). Print the number of packs checked.
2. oversize: refused raw_too_large from open(), and a counter or test seam shows that no inflate ran.
3. encrypted_opaque -> encrypted; unknown_required_flag (bit 15) refused; unknown_optional_flag (bit 16) loads.
4. Hand-built buffers for u64 and u32 edges: data offset 2^64-16 and 2^63+16; stored 2^64-1; name offset 0xFFFFFFFF with length 5;
   header size 0xFFFFFFFF with count 4096 and record size 0xFFFFFFFF (tables_out_of_file, no wrap); raw exactly 268435456 accepted.
5. Name validator: overlong (C0 AF, E0 80 AF, F0 80 80 AF), surrogates (ED A0 80, ED BF BF), F4 90 80 80, F5, a cut sequence at the
   end, 0x1F refused, 0x7F accepted, ":" refused, "." and ".." segments, leading, trailing and double separators, "a/b.blp" accepted,
   lengths 0 and 260 refused, 259 accepted; the key folds A-Z only (E-acute upper and lower stay distinct); the same key across types
   (TEXR and MODL) -> duplicate_name.
6. zlib: compression 1 with raw 0; gzip stream (1F 8B) -> bad_zlib; raw deflate without header -> bad_zlib; bad Adler-32 -> bad_zlib;
   a valid stream of exactly raw bytes plus one trailing byte -> bad_zlib; preset dictionary -> bad_zlib and the loop ends.
7. find(): "WAR3MAPIMPORTED/FX/glow.TGA" hits in full.wmpack; "Ring.dds" misses a "Ring.blp" entry; an unusable entry is not found.
8. split_pack_path: ".WMPACK" case, bare pack path error, a nested pack segment stays in the entry, an exact file wins (temp dir).
9. Cache key builder: same_name_a and same_name_b differ; the same pack rewritten (size or mtime changed) differs.
10. Env-gated sweep HIVEWE_WMPACK_DIR (the 150 real packs): all open, all entries ok, every MODL passes parse_drawable_mdx, every TEXS
    string with replaceable id 0 resolves in its pack. It must print the count (it passes with 0 assertions when unset).
Step 2 (QA, offscreen, Agent build): open a real pack and the model in its loose folder (bytes identical, measured) and compare the two
renders pixel for pixel; browser preview of a pack; a refused test pack shows the error text and does not crash; touching or
repacking changes the thumbnail stamp. No real-game test applies: Warcraft III cannot load packs (spec "Scope").

## 7. UI choices for the user (recommended defaults)
1. Open dialog filter: "Models (*.mdx *.mdl *.wmpack)" plus the old MDLX entry. Text only, no design.
2. Pack with several models (2 of 150 real packs): open every usable MODL as its own tab, record order. A picker would be a new window
   and need both design gates: avoid by default.
3. Refused pack or no usable model: the existing "Opening model failed" box, "<file> is not a readable effect pack: <reason> (<code>)".
4. Tab title: entry name ("Shot.mdx"); tooltip and status bar show "<Pack>.wmpack\Shot.mdx".
5. Model Browser Folder source: one row per MODL, "<Pack>.wmpack\<entry>", in the folder of the pack (no tree node, no layout change).
   The real packs are in Storm_VFX\_packs, which the browser hides by default (underscore rule). Recommended: keep the filter (no
   surprise for _backups and _build) and tell the user to browse _packs directly. A tree node per pack would change the layout and
   need both design gates. Spec rule 6 ("no folder scanning") is an engine rule for map path lookup; listing packs in a folder the user
   picked is not path resolution [inferred], but tell the user.
6. Texture fallback for a pack model: pack, then Hierarchy (spec rule 9), not the folder beside the pack. Default: follow the spec.
7. Inspector texture source label "pack: <entry>", next to the existing "model folder:" and "map or game data:" labels.
Only the picker variant of 2 and the tree variant of 5 would need a mockup; the defaults need none.

## 8. Decisions for the orchestrator
- Vendor the 44 test packs and expected.txt (about 0.9 MB) into tests/fixtures/wmpack/ so ctest and CI (no D: drive) run them, with a
  README naming source commit 12e997ad. HiveWE is AGPL-3.0 (LICENSE, measured), WarMash AGPL per the brief, the data is synthetic.
  The "do not duplicate" line of the spec (effect-pack.md line 3) covers the spec text, not the vectors [cited]. Recommended: vendor.
- Memory bound of open(): stream the table CRC and read the names with seeks (at most 4096 records) instead of reading the whole file,
  because header size and string table size are u32 and a legal pack can be large. Recommended: stream. A whole-file read is fine only
  with a HiveWE-side file-size cap, for which the spec has no code.
