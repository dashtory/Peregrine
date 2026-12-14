#!/usr/bin/env bash
# Builds the Debian package from a release archive and build-aux/debian,
# checks it with lintian, and writes the package and its checksum into
# OUTDIR. Run as root in the Ubuntu image the package is for.
#
#   build-deb.sh ARCHIVE OUTDIR    (ARCHIVE is peregrine-VERSION.tar.xz)
set -euo pipefail
archive=$(realpath "${1:?usage: build-deb.sh ARCHIVE OUTDIR}")
outdir=$(realpath -m "${2:?usage: build-deb.sh ARCHIVE OUTDIR}")
debian=$(realpath "$(dirname "$0")/../debian")
version=$(basename "$archive" .tar.xz)
version=${version#peregrine-}

export DEBIAN_FRONTEND=noninteractive
apt-get update -qq
apt-get install -y -qq --no-install-recommends \
    build-essential devscripts equivs lintian xz-utils > /dev/null

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"
cp "$archive" "peregrine_$version.orig.tar.xz"
tar xf "peregrine_$version.orig.tar.xz"
cp -r "$debian" "peregrine-$version/debian"
cd "peregrine-$version"

# The newest entry of debian/changelog packages this archive's version.
packaged=$(dpkg-parsechangelog -S Version)
if [ "${packaged%-*}" != "$version" ]; then
    echo "debian/changelog is at $packaged, the archive at $version." >&2
    exit 1
fi

mk-build-deps -i -r -t 'apt-get -y -qq --no-install-recommends' debian/control > /dev/null
dpkg-buildpackage -b -us -uc
cd ..
lintian --fail-on error,warning ./*.changes

mkdir -p "$outdir"
cp ./*.deb "$outdir/"
(cd "$outdir" && for deb in *.deb; do sha256sum "$deb" > "$deb.sha256sum"; done)
