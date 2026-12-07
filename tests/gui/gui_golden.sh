#!/usr/bin/env bash
# Golden-image test: renders a frame with airport_gui and compares it byte for byte with the
# committed image. With SIM_GUI_UPDATE_GOLDEN=1 in the environment it rewrites the golden instead.
#
# Usage: gui_golden.sh AIRPORT_GUI OUT_PNG GOLDEN_PNG [airport_gui options...]
set -u

gui="$1"
out="$2"
golden="$3"
shift 3

"$gui" "$@" --screenshot "$out" > "$out.log" 2>&1 || {
	echo "airport_gui failed:"
	tail -20 "$out.log"
	exit 1
}

if [ "${SIM_GUI_UPDATE_GOLDEN:-0}" = "1" ]; then
	cp "$out" "$golden"
	echo "updated $golden"
	exit 0
fi

if ! cmp -s "$out" "$golden"; then
	echo "$out differs from $golden"
	exit 1
fi
