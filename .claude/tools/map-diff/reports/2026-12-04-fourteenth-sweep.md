# Fourteenth sweep, 2026-12-04: MDX TXAN reader bound (uncommitted on 7136c1e0)
Old-vs-new --resave bytes. Old: deployed Tools exe dated 12-04 17:51 (sha 031AADBC4F71); new: Agent build (sha FEADAA39DA80). Same data/ for both. 237-map stock subset (49 Lua, 191 w3i v39).
Status equal on all 237: 49 ok (all Lua), 188 script_compile_error (all JASS), as thirteenth. 7997 files compared, 0 differ; generated script hash equal on 237/237. Peak 462/460 MB, 921 s.
Not run: user map copies, fdiff/sdiff/simdiff.
Setup: stock re-extracted from CASC (466 maps; 395 war3map.w3e match the previous extraction by id). maps_all.json = enum.py masks *.w3x and *.w3m, minus _locales, keeping names ending .w3x/.w3m.
