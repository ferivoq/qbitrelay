# Updating the Linux AppImage

The stable Linux release uses `qBitRelay-x86_64.AppImage` and its matching `qBitRelay-x86_64.AppImage.zsync`. The AppImage points to the latest stable [GitHub Release](https://github.com/ferivoq/qbitrelay/releases). GitHub Actions artifacts and prereleases are outside that update channel.

## Replace an integrated preview once

M24 and earlier previews have no update information. When the first stable release is available, quit qBitRelay and download the stable AppImage, its checksum manifest, and [the replacement script](../dist/unix/replace-installed-appimage.sh). Find the existing AppImage path from the qBitRelay launcher entry. AppImageLauncher normally places it in `~/Applications` and may add a hash to the filename.

Keep a backup outside the integration directory if you want to roll back. Replace the file at the launcher entry's existing path before opening the new download.

```sh
installed="$HOME/Applications/<filename from your existing launcher entry>"
sh replace-installed-appimage.sh qBitRelay-x86_64.AppImage "$installed" SHA256SUMS
```

The script checks the new file against the release checksum and replaces the executable at the same path. Your launcher entry keeps pointing to that path. The stable AppImage uses the preview AppImage's profile, so the existing local torrents and saved servers remain available. **Integrate and Run** on a separately downloaded file can add a second launcher entry.

## Update that same AppImage from GitHub

With the signed stable AppImage installed, quit qBitRelay and run [AppImageUpdate's command-line tool](https://github.com/AppImageCommunity/AppImageUpdate) on the installed path.

```sh
appimageupdatetool --overwrite --remove-old "$installed"
```

The updater finds the stable GitHub asset, downloads changed blocks and checks the signatures. The overwrite option keeps your launcher entry pointing to the same file. Omitting `--remove-old` keeps a `.zs-old` backup. AppImageLauncher also offers an **Update** action. In the tested version, that action saved the updated AppImage next to the integrated file. Use the overwrite command when you want a single launcher entry and in-place replacement.

## Build the stable release assets

Use the qualified x86-64 AppDir with the [existing AppImage profile launcher](REMOTE_DESKTOP.md#desktop-identity-and-profiles). Install `appimagetool` and `zsyncmake`, and make the project's GPG signing key available in the release signing environment. Pass the approved key fingerprint and a new output directory.

```sh
export QBITRELAY_APPIMAGE_SIGNING_KEY=<release-signing-key-fingerprint>
dist/unix/build-release-appimage.sh path/to/qBitRelay.AppDir path/to/runtime-x86_64 path/to/new-release-assets
(cd path/to/new-release-assets && sha256sum --check SHA256SUMS)
```

The script signs the image, then builds and checks the delta index for those signed bytes. Keep the two asset names fixed and publish them together on the stable GitHub Release. Include the release checksum manifest, complete corresponding sources and dependency notices. Test an update between signed images before publication. After publishing, check that the latest stable release resolves to the same asset pair. Retain the previous signed package for rollback.

## Verification

AppImageLauncher v3.0.0-beta-3 integrated M24 in a temporary Linux profile. The replacement script rejected a wrong checksum, then installed the test-signed candidate at the original executable path. The desktop entry was byte-identical and the launcher had one AppImage. The updated image started successfully.

A separate test served two images signed by the same disposable key over loopback. AppImageLauncher's update action validated the signature and created a sibling image. AppImageUpdate 2.0.0-alpha-1 applied the same update with `--overwrite --remove-old`. The result matched the new image byte for byte and the original launcher entry started it. The stable candidate's embedded GitHub update information and matching delta index were verified separately. There is no stable GitHub Release yet. The public feed and CachyOS remain to be tested.
