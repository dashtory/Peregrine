#!/usr/bin/env bash
# Runs the display suite under a headless compositor, one test at a time:
# under one compositor the windows of parallel tests cover each other and
# hold back their frames.
#
#   display-tests.sh BUILDDIR
set -euo pipefail
builddir=${1:?usage: display-tests.sh BUILDDIR}

GSK_RENDERER=cairo exec xwfb-run -c mutter -- \
    meson test -C "$builddir" --suite display --num-processes 1 --print-errorlogs
