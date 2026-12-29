#!/bin/sh
# Regenerate native qBitRelay resources with librsvg, icoutils and libicns.
set -eu
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
for size in 16 24 32 48 64 128 256 512; do
    rsvg-convert -w "$size" -h "$size" -o "$tmp/$size.png" assets/icon.svg
done
icotool -c -o "$tmp/qbitrelay.ico" "$tmp/16.png" "$tmp/24.png" "$tmp/32.png" \
    "$tmp/48.png" "$tmp/64.png" "$tmp/128.png" "$tmp/256.png"
png2icns "$tmp/qbitrelay.icns" "$tmp/16.png" "$tmp/32.png" "$tmp/48.png" \
    "$tmp/128.png" "$tmp/256.png" "$tmp/512.png"
cp "$tmp/256.png" src/icons/qbitrelay.png
cp "$tmp/qbitrelay.ico" src/icons/
cp "$tmp/qbitrelay.icns" dist/mac/
