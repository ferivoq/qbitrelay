#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later

# Assemble the stable-channel assets from a qualified qBitRelay AppDir.
set -eu

if [ "$#" -ne 3 ]; then
    printf 'Usage: %s APPDIR RUNTIME OUTPUT-DIRECTORY\n' "$0" >&2
    exit 2
fi

appdir=$(realpath "$1")
runtime=$(realpath "$2")
output=$(realpath -m "$3")
asset=qBitRelay-x86_64.AppImage
update_info="gh-releases-zsync|ferivoq|qbitrelay|latest|$asset.zsync"

test -x "$appdir/AppRun"
test -x "$appdir/usr/bin/qbitrelay"
test -f "$appdir/io.github.ferivoq.qBitRelay.desktop"
test -f "$runtime"
parent=$(dirname "$output")
test -d "$parent"
if [ -e "$output" ]; then
    printf 'Output directory already exists: %s\n' "$output" >&2
    exit 1
fi

command -v appimagetool >/dev/null
command -v zsyncmake >/dev/null
: "${QBITRELAY_APPIMAGE_SIGNING_KEY:?Set the stable AppImage signing key fingerprint.}"
stage=$(mktemp -d "$parent/.qbitrelay-appimage.XXXXXX")
trap 'rm -rf -- "$stage"' EXIT

(
    cd "$stage"
    ARCH=x86_64 appimagetool --runtime-file "$runtime" --updateinformation "$update_info" \
        --sign --sign-key "$QBITRELAY_APPIMAGE_SIGNING_KEY" "$appdir" "$asset"
)

(
    cd "$stage"
    test "$(./"$asset" --appimage-updateinfo)" = "$update_info"
    ./"$asset" --appimage-signature | grep -q '^-----BEGIN PGP SIGNATURE-----$'
    test "$(LC_ALL=C sed -n -e 's/^Filename: //p' -e '/^$/q' "$asset.zsync")" = "$asset"
    test "$(LC_ALL=C sed -n -e 's/^URL: //p' -e '/^$/q' "$asset.zsync")" = "$asset"
    test "$(LC_ALL=C sed -n -e 's/^Length: //p' -e '/^$/q' "$asset.zsync")" = "$(stat -c %s "$asset")"
    sha256sum "$asset" "$asset.zsync" > SHA256SUMS
)

# Do not overwrite an existing release pair or publish half a build on error.
mv -T --no-clobber "$stage" "$output"
test ! -d "$stage"
