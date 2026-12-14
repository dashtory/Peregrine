#!/usr/bin/env bash
# Installs a build into a staging directory and fails if any installed file
# is also a file of the distribution's Nautilus packages, so that both can
# be installed at once. Run in the Fedora image of build-aux/ci/.
#
#   check-coinstall.sh BUILDDIR    (configured with --prefix=/usr --libdir=lib64)
set -euo pipefail
builddir=${1:?usage: check-coinstall.sh BUILDDIR}
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

DESTDIR="$work/stage" meson install -C "$builddir" --no-rebuild --quiet
(cd "$work/stage" && find . ! -type d | sed 's|^\.||') | LC_ALL=C sort > "$work/ours"
dnf -q repoquery --latest-limit 1 -l nautilus nautilus-extensions | LC_ALL=C sort -u > "$work/theirs"
if [ ! -s "$work/theirs" ]; then
    echo "No file list for the Nautilus packages." >&2
    exit 1
fi

shared=$(LC_ALL=C comm -12 "$work/ours" "$work/theirs")
if [ -n "$shared" ]; then
    echo "Files also installed by the Nautilus packages:" >&2
    echo "$shared" >&2
    exit 1
fi
echo "$(wc -l < "$work/ours") files installed, none of them in the Nautilus packages."
