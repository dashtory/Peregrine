#!/usr/bin/env bash
# Runs the display suite under a headless compositor, one test at a time:
# under one compositor the windows of parallel tests cover each other and
# hold back their frames. Every mount seen meanwhile is kept in the test
# logs, and mounts without a source are printed: GLib warns about them,
# which fails a test.
#
#   display-tests.sh BUILDDIR
set -uo pipefail
builddir=${1:?usage: display-tests.sh BUILDDIR}
mounts="$builddir/meson-logs/mounts.txt"
mkdir -p "$builddir/meson-logs"

(while :; do cat /proc/self/mountinfo; sleep 0.2; done) > "$mounts.all" &
watcher=$!

GSK_RENDERER=cairo xwfb-run -c mutter -- \
    meson test -C "$builddir" --suite display --num-processes 1 --print-errorlogs
status=$?

kill "$watcher"
sort -u "$mounts.all" > "$mounts"
rm -f "$mounts.all"
# mountinfo: ... - TYPE SOURCE OPTIONS; an empty source leaves two fields.
awk '{ for (i = 1; i <= NF; i++) if ($i == "-") { if (NF - i < 3 || $(i + 2) == "none") print; break } }' "$mounts" |
    sed 's/^/mount without a source: /'

exit "$status"
