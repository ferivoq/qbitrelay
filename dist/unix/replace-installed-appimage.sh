#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later

# Preserve the path recorded by AppImageLauncher during a manual upgrade.
set -eu

if [ "$#" -ne 3 ]; then
    printf 'Usage: %s NEW-APPIMAGE INSTALLED-APPIMAGE SHA256SUMS\n' "$0" >&2
    exit 2
fi

download=$1
installed=$2
checksums=$3
if [ ! -f "$installed" ] || [ -L "$installed" ] || [ ! -x "$installed" ]; then
    printf 'Choose the existing executable AppImage file used by your launcher.\n' >&2
    exit 1
fi
installed=$(realpath "$installed")

expected=$(awk '$2 == "qBitRelay-x86_64.AppImage" { print $1 }' "$checksums")
case "$expected" in
    ''|*[!0-9a-fA-F]*) printf 'The manifest needs one qBitRelay AppImage checksum.\n' >&2; exit 1 ;;
esac
test "${#expected}" -eq 64

stage=$(mktemp -d "$(dirname "$installed")/.qbitrelay-replace.XXXXXX")
trap 'rm -rf -- "$stage"' EXIT
cp -- "$download" "$stage/qBitRelay-x86_64.AppImage"
if ! (
    cd "$stage"
    printf '%s  qBitRelay-x86_64.AppImage\n' "$expected" | sha256sum --check --status
); then
    printf 'The downloaded AppImage does not match the release checksum.\n' >&2
    exit 1
fi
chmod --reference="$installed" "$stage/qBitRelay-x86_64.AppImage"
mv -T -- "$stage/qBitRelay-x86_64.AppImage" "$installed"
printf 'Replaced %s\n' "$installed"
