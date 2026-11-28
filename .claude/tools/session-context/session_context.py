"""Print the context size of one Claude Code session from the token counts in its transcript."""
import json
import pathlib
import sys

session = sys.argv[1]
files = list((pathlib.Path.home() / ".claude" / "projects").glob(f"*/{session}.jsonl"))
if not files:
    sys.exit("no transcript for " + session)

sizes = []
for line in files[0].open(encoding="utf-8", errors="replace"):
    try:
        entry = json.loads(line)
    except ValueError:
        continue
    if entry.get("isSidechain") or entry.get("type") != "assistant":
        continue
    usage = (entry.get("message") or {}).get("usage") or {}
    size = sum(usage.get(key) or 0 for key in ("input_tokens", "cache_read_input_tokens", "cache_creation_input_tokens", "output_tokens"))
    if size:
        sizes.append(size)

if not sizes:
    sys.exit("no token counts in the transcript")
print(f"context now: {sizes[-1]:,} tokens; largest so far: {max(sizes):,}; model calls: {len(sizes)}")
