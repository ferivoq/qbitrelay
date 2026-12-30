# M17 · Rename remote files and folders

## Using Files

1. Select one remote torrent with metadata and open **Files**. The server supplies file size, progress, priority, availability and the first and last piece numbers. An unavailable value means the server did not report a usable measurement.
2. Select a file or folder. Press **Ctrl+C** (**⌘C** on macOS) or choose **Copy relative path** to copy its path within the torrent. This also works in a read-only session. Filtering shows matching files with their full relative paths.
3. With controls enabled, press **F2** while the tree has focus or choose **Rename file…** or **Rename folder…** from the context menu. Review the server, torrent, current path, proposed path and number of files affected. Enter a new name in the same folder and confirm. A folder rename covers all its descendants.
4. Keep **Files** open to see the refreshed paths. Check **History** for confirmation. If the result is uncertain, check the current paths on the server before trying again.

**F2 in the transfer list** changes the torrent's [display name](ORGANIZATION.md#rename-a-torrent). **F2 in Files** can rename actual content on the server. Ensure the destination is unused. Another torrent, a media library or a script might rely on the current paths. To relocate the entire transfer, use [Set location](REMOTE_MANAGEMENT.md#using-the-preview).

[File priorities](ORGANIZATION.md#select-files-and-folders) still apply to up to 100 selected files per command. Renaming is a separate action on one file or one folder. The server may apply folder changes to individual files over time.

## Preconditions and limits

- Renaming requires an authorized session, a [supported API](REMOTE_CONTROLS.md#supported-servers), enabled management and details, a complete torrent review and an indexed file list of at most 20,000 entries. The fresh file response is limited to 8 MiB. Missing, duplicate or reordered file indexes prevent submission.
- The [validator](../src/desktop/commands.cpp) accepts a single portable name of at most 255 UTF-8 bytes. It rejects absolute or relative paths as names, control characters, dot components, trailing dots, common reserved device names, and collision or case-only changes. Relative paths in the reviewed layout are bounded to 4,096 UTF-16 units and 64 separators. A server may impose additional constraints.
- The [Files view](../src/gui/remotedetails.cpp) freezes the selected torrent and the entire ordered list of relative paths and sizes. Changing the selection, changing tabs, rebuilding the tree or revoking controls invalidates the review before dispatch. Ordinary progress updates preserve it.
- The [worker](../src/desktop/connection.cpp) compares a fresh `torrents/info` result to the reviewed transfer, then compares a fresh `torrents/files` result to the frozen layout. It rechecks the connection, selection, permission and committed generation before sending one `torrents/renameFile` or `torrents/renameFolder` request with `hash`, `oldPath` and `newPath`.
- Confirmation requires a later Files read for the same torrent incarnation. Every indexed path and size must match the predicted layout, including unchanged siblings. The [stock API](../src/webui/api/torrentscontroller.cpp) cannot lock the torrent against concurrent changes or prove physical filesystem state. A lost response never triggers automatic replay. Returning to an older desktop build leaves completed changes on the server.

## Verification

Run the following from the source root using [isolated temporary homes and loopback networking](LOCAL_REGRESSION.md#additional-network-isolation) and [dedicated stock binaries](REMOTE_SYNC.md#reproduction-on-linux). These tests create, rename and delete disposable content.

```sh
out="$HOME/Code/qbitrelay-build"
stock="$HOME/Code/qbitrelay-research"
b="$out/desktop"
run_qbitrelay_isolated "$b/test/testremoteconnection" contentRename
run_qbitrelay_isolated "$b/test/testlocalsession" testRemoteFileTree testResume
for version in 5.0.5 5.1.4 5.2.4; do
    run_qbitrelay_isolated env QBITRELAY_TEST_NOX="$out/nox-$version/qbittorrent-nox" \
        "$b/test/testremoteconnection" localServer
done
run_qbitrelay_isolated env QBITRELAY_TEST_NOX="$stock/build-nox/qbittorrent-nox" \
    "$b/test/testremoteconnection" localServer
run_qbitrelay_isolated env QBITRELAY_TEST_DESKTOP="$stock/build-5.3.2/qbittorrent" \
    "$b/test/testremoteconnection" localServer
```

[Protocol tests](../test/testremoteconnection.cpp) cover read-only access, invalid names, stale reviews, indexed layout changes, revocation during preflight, lost responses and exact file and folder request bodies. The stock-server fixture creates an independent multi-file payload and checks the resulting names and bytes on disk. [Widget tests](../test/testlocalsession.cpp) cover file and folder shortcuts, selection and tab changes, collisions, filtered paths, availability and piece ranges.

On Ubuntu 26.04, the M17 development build passed the protocol case and the file tree tests with both local storage formats. The rename and disk checks passed against stock nox 5.0.5, 5.1.4, 5.2.4 and 5.3.2 and desktop 5.3.2 with Web UI enabled. These isolated checks cover Linux filesystems. Native Windows and macOS checks remain part of [release qualification](RELEASE_QUALIFICATION.md#release-decision).
