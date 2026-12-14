#!/bin/bash
# Formats Peregrine's C files with upstream's uncrustify setup.
# build-aux/run-uncrustify.sh covers src/ and test/ but not peregrine/.
set -e
ROOT=$(dirname "$BASH_SOURCE")/..
UNCRUSTIFY=$(command -v uncrustify) || { echo "Uncrustify is not installed."; exit 1; }

for FILE in $(find "$ROOT/peregrine" -name '*.c'); do
    TMP=$(mktemp)
    ALIGNED=$(mktemp)
    "$UNCRUSTIFY" -q -c "$ROOT/build-aux/uncrustify.cfg" -f "$FILE" -o "$TMP"
    "$ROOT/build-aux/lineup-parameters" "$TMP" > "$ALIGNED"
    cmp -s "$FILE" "$ALIGNED" || cp "$ALIGNED" "$FILE"
    rm -f "$TMP" "$ALIGNED"
done
