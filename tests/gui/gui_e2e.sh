#!/usr/bin/env bash
# End-to-end test: the synthetic feed sends its whole scenario over the socket to a headless front
# end, which exits by itself once the link is lost. Its final model must equal the in-process
# scene's model at the same point, and its last frame must equal the end-of-run golden image.
#
# Usage: gui_e2e.sh AIRPORT_GUI SIM_FEED WORK_DIR GOLDEN_PNG
set -u

gui="$1"
feed="$2"
work="$3"
golden="$4"

mkdir -p "$work"
sock="/tmp/airport_gui_e2e_$$.sock"
rm -f "$sock"

"$gui" --socket "$sock" --exit-when-lost --screenshot "$work/e2e.png" \
	--dump-state "$work/e2e.txt" > "$work/gui.log" 2>&1 &
gui_pid=$!

# Wait for the front end to bind its socket
for _ in $(seq 100); do
	[ -S "$sock" ] && break
	sleep 0.05
done
if [ ! -S "$sock" ]; then
	echo "the front end did not bind $sock"
	kill "$gui_pid" 2> /dev/null
	exit 1
fi

"$feed" --socket "$sock" --speed 4 > "$work/feed.log" 2>&1
feed_status=$?
wait "$gui_pid"
gui_status=$?

if [ "$feed_status" -ne 0 ] || [ "$gui_status" -ne 0 ]; then
	echo "sim_feed exit $feed_status, airport_gui exit $gui_status"
	tail -5 "$work/feed.log" "$work/gui.log"
	exit 1
fi

# The same scenario in process, to the point where the live run stopped: done, then lost
"$gui" --scene --at 23500 --dump-state "$work/scene.txt" > "$work/scene.log" 2>&1 || {
	echo "the scene run failed"
	exit 1
}

status=0
if ! cmp -s "$work/e2e.txt" "$work/scene.txt"; then
	echo "the live model differs from the in-process model:"
	diff "$work/e2e.txt" "$work/scene.txt" | head -20
	status=1
fi
if ! cmp -s "$work/e2e.png" "$golden"; then
	echo "$work/e2e.png differs from $golden"
	status=1
fi
exit $status
