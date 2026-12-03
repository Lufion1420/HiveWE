#!/bin/sh
# Renders every page to renders/<page>-<theme>.png at its own size and prints the layout check. Headless, no window, no sound.
cd "$(dirname "$0")" || exit 1
BROWSER="$(cygpath -u "$LOCALAPPDATA")/ms-playwright/chromium_headless_shell-1254/chrome-headless-shell-win64/chrome-headless-shell.exe"
ROOT=$(cygpath -m "$PWD")
FLAGS="--headless --disable-gpu --mute-audio --hide-scrollbars --allow-file-access-from-files --virtual-time-budget=8000"
for f in [1-7]-*.html; do
	n=${f%.html}
	for t in dark light; do
		url="file:///$ROOT/$f"
		[ $t = light ] && url="$url#light"
		check=$("$BROWSER" $FLAGS --window-size=1600,2400 --dump-dom "$url" 2>/dev/null | grep -o 'CHECK page=[^<]*')
		size=$(echo "$check" | sed 's/CHECK page=\([0-9]*\)x\([0-9]*\).*/\1,\2/')
		"$BROWSER" $FLAGS --window-size=$size --screenshot="$ROOT/renders/$n-$t.png" "$url" >/dev/null 2>&1
		echo "$n-$t $check"
	done
done
