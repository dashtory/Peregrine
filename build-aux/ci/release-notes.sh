#!/usr/bin/env bash
# Prints the entry of NEWS for a version: the lines under its heading
# "Peregrine VERSION" up to the next heading.
#
#   release-notes.sh VERSION [NEWS]
set -euo pipefail
version=${1:?usage: release-notes.sh VERSION [NEWS]}
news=${2:-NEWS}

awk -v heading="Peregrine $version" '
    { line[NR] = $0 }
    END {
        for (i = 1; i < NR; i++)
            if (line[i] == heading && line[i + 1] ~ /^=+$/)
                start = i + 2
        if (!start)
            exit 1
        for (end = start; end <= NR; end++)
            if (end < NR && line[end] != "" && line[end + 1] ~ /^=+$/)
                break
        while (start < end && line[start] == "")
            start++
        while (end > start && line[end - 1] == "")
            end--
        for (i = start; i < end; i++)
            print line[i]
    }
' "$news" || { echo "No entry for $version in $news." >&2; exit 1; }
