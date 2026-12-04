# `.wmpack` reader test vectors

Vendored copy, do not edit. `tests/wmpack_test.cpp` checks every line of `expected.txt` against these packs.

| Item | Value |
|---|---|
| Source | WarMash repository, `docs/formats/effect-pack-testdata/` |
| Source commit | `78c98bb9` ("Add .wmpack 1.1: MDXR model payload for v1000+ MDX", 2026-12-04) |
| Spec | WarMash `docs/formats/effect-pack.md` |
| Content | 45 packs and `expected.txt`, all payloads synthetic |
| Generator | `make_testdata.py` in the source folder (not copied) |

To update, copy the packs and `expected.txt` from a newer WarMash commit, change the commit above and the pack count in the test.
`.gitattributes` keeps the files byte for byte (`*.wmpack binary`, `expected.txt -text`).
