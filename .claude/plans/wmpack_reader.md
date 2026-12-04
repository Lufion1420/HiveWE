# Storm VFX R4: open .wmpack effect packs (Asana 1220963798776370), implementation note

Status (ticket 1220963798776370, 2026-11-29): step 1 (reader) shipped in ccc28358; step 2 (Model Editor, Model Browser, Import)
built and verified (Targeted QA). Leftovers: Asana 1220988768248125. Format 1.1 (MODL may be MDXR, MDX VERS >= 1000) is read since
2026-12-04: no VERS check, a model loads by its own VERS. HiveWE writes no packs, so the spec's writer rules do not apply.
- Orchestrator calls 2026-11-28 (user may overrule): the test packs are copied into `tests/fixtures/wmpack/`; the tables are read as a
  stream.

Spec (link, do not copy): D:\Stuff\Warcraft_3_All_Assets\Projects\WarMash\docs\formats\effect-pack.md, WarMash commit 78c98bb9
(2026-12-04, "Add .wmpack 1.1: MDXR model payload for v1000+ MDX"). Test vectors: same folder, effect-pack-testdata\ (same commit).
Tags: [measured] = bytes or runs observed this session, [cited] = doc or code read, [inferred], unknown.

## 0. Evidence gathered
- Independent reference reader written from the spec alone (scratchpad r4\wmpack_ref.py, Python, read only). Its output on all 44
  test packs equals expected.txt line for line, order included (88 lines) [measured]. It also verifies the content hash: every hash in
  the vectors is correct [measured].
- oversize.wmpack: raw size field 268435457; the stream really inflates to 268435457 bytes (streamed check, 1 MiB chunks) [measured].
- encrypted_opaque.wmpack: 40 bytes, flags 1, header size 0, every field from offset 16 all 0xFF [measured]. Doing 3a/3b before 4 is
  what makes it "encrypted", not "bad_header_size".
- newer_minor.wmpack (as of 12e997ad; minor 2 since 78c98bb9): minor 1, header size 48, record size 80, flags 0x80000000, entry flags 0x8000 on both records [measured].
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
- Free functions: name_key, valid_name, and the path functions of section 4.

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
   c format not listed (MODL: MDX8 or MDXR; TEXR: BLP1, "TGA ", "DDS "; SIDE and META: JSON) -> unknown_format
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
- Output buffer grows from 1 MiB, doubling up to raw size, then a 1-byte scratch once that is full. Feed input in chunks of at most
  1 MiB (avail_in/avail_out are uInt).
- Loop on inflate(Z_NO_FLUSH):
  Z_NEED_DICT (2, positive) -> bad_zlib. Any negative code except Z_BUF_ERROR -> bad_zlib (Z_DATA_ERROR also covers a bad Adler-32).
  A byte written into the scratch -> raw_size_mismatch, stop at once (h).
  Z_STREAM_END: avail_in > 0 or stored bytes not yet fed -> bad_zlib (i, trailing); total_out < raw -> raw_size_mismatch (j).
  No Z_STREAM_END after all stored bytes were fed (Z_BUF_ERROR with avail_in 0) -> bad_zlib (i, cut).
  Every iteration must consume input, produce output or end: guard against a loop without progress.
- inflateEnd on every path (RAII). Out of memory: logged, but the entry is not marked absent.
- Then crc32_z(raw) != record crc -> crc_mismatch (k), for compression 0 as well. SHA-256 (l) skipped unless content sharing comes.
- Raw size 0 with compression 1 must still be one complete stream (the scratch byte covers avail_out 0).
- An unusable entry is logged once and counts as absent; it never refuses the pack, also when required.
Memory: open() keeps the 72-byte record prefixes (at most 295 KB) and the names; unpack holds one raw buffer (at most 256 MiB) plus a
chunk, and entries over 32 MiB are unpacked one at a time. oversize.wmpack is refused by check 10 inside open(), before any inflate.

## 4. Step 2 as built
- Paths: `parse_pack_path` splits by text alone; `resolve_disk_pack_path` (absolute disk paths) refuses a bare pack path before it asks
  whether a file exists there (spec rule 7; WarMash confirmed 2026-11-29), then lets whatever exists at the exact path win. They apply to
  paths the user picks, never to strings inside an MDX. A `.mdl` entry name is read as `.mdx`.
- Everyone reads packs through `open_pack_shared` (one object per path, size and write time; the pack file is not held open).
- A pack model takes textures from `ModelTextureSource::from_pack`, then the normal lookup, never from files beside the pack.
- Open: `*.wmpack` in the dialog; one tab per model, titled with the entry name; tooltip `<pack>\<entry>`.
- Model Browser Folder source: one row per model, in the pack's folder. The `_` folder filter still applies, so `Storm_VFX\_packs` is
  hidden by default.
- Import to Map from a pack: files come from the pack's entries only (`find_at_open`), then the map and the game.

Plan decisions the user may overrule:
- One tab per model, one browser row per model (no picker, no tree node), and the texture order above.
- Pack paths in map or game data, and pack rows in the Map source, are not done.
- Refused packs get no browser row. At most 16 tabs per Open.
- Pack textures over 64 MiB raw are not taken from the pack (they would inflate on the render thread).

## 5. Consumer-level risks of a crafted pack (pack content is as untrusted as a loose file)
- MODL bytes are an arbitrary MDX: always through parse_drawable_mdx, never MDX::load alone. Known reader gaps still apply:
  read_vector<float>(count * 12) 32-bit multiply near mdx_reader.cpp:750 (filed) [cited hivewe-file-formats.md].
  MDX::load accepts any VERS, so a MODL whose format (MDX8, MDXR) disagrees with its VERS still loads; the container
  must not inspect payloads (spec) [cited].
- Textures: a BLP/TGA/DDS up to the 64 MiB cap reaches blp::load or SOIL as a loose file would (existing risk, not new) [inferred].
- Names: a feature that extracts entries to disk under their own names needs Windows rules the spec lacks (segments ending in "." or
  " ", reserved names), see ModelTextureSource::contained_name [inferred].
- tab_showing compares with Qt Unicode case folding; two entries differing only in non-ASCII case are distinct in the spec and could
  map to one tab (edge case: file it, do not chase) [inferred].
- A SIDE entry is ignored (HiveWE has no sidecar support); the model draws as plain MDX, which rule 13 allows [cited spec].
- Read only throughout: no writer, no repack; Save MDX of a pack model writes a loose file.

## 6. Tests
Reader cases (tests/wmpack_test.cpp, no GL, no Qt):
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
8. Pack paths: ".WMPACK" case, bare pack path refused even when the file exists, a nested pack segment stays in the entry, otherwise
   an exact file wins (temp dir).
9. Cache key builder: same_name_a and same_name_b differ; the same pack rewritten (size or mtime changed) differs.
10. Env-gated sweep HIVEWE_WMPACK_DIR (the 150 real packs): all open, all entries ok, every MODL passes parse_drawable_mdx, every TEXS
    string with replaceable id 0 resolves in its pack. It must print the count (it passes with 0 assertions when unset).
No real-game test applies: Warcraft III cannot load packs (spec "Scope").
