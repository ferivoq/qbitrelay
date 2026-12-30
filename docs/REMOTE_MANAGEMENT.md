# M7 · Server files and preferences

See [M15](SERVER_PREFERENCES.md) for the current server editor and [M17](CONTENT_MANAGEMENT.md) for renaming server content. For display names, categories and tags, see [M12](ORGANIZATION.md). For the expanded server editor and tracker changes, see [M11](TRACKERS_AND_LIMITS.md). The settings below describe the initial M7 scope.

## Using the preview

Start on **Local**, [connect to a saved server](REMOTE_DESKTOP.md#try-the-preview) and check its name. Every connection starts read-only. Check **Enable controls** to allow changes on a [tested Web API version](REMOTE_CONTROLS.md#dispatch-and-results). Switching, replacing the view or reconnecting clears that permission. The local engine keeps running.

Select 1–100 remote torrents and right-click. The review shows the server name and address, count, names, IDs, paths, categories and management modes. If the server has not supplied enough information or a transfer is moving, wait for the next update. Use a disposable torrent to try file operations.

| Action | What to check before confirming |
| --- | --- |
| Remove torrents | **Remove and keep files** is the default, including for Delete and Shift+Delete. Local removal preferences have no effect. |
| Also delete files on this server | Check this box, choose **Continue…**, then explicitly choose **Delete server files**. Cancel is the default. Shared files may be lost. An absent or root content path disables this option. |
| Set location | Enter a new absolute server folder or use the [server folder picker](DESKTOP_UX.md). The server may create the directory and move data. This turns off automatic management for the selection. |
| Set category | Choose a reported category or **Uncategorized**. The server may move files or disable automatic management. |
| Automatic management | Choose Enable or Disable. Enabling can move data according to server defaults and category rules. |

**Check the server after a removal.** The Web API can confirm disappearance from the list. It cannot prove that files were deleted or preserved. A matching save path after a move also provides no filesystem guarantee. If an operation is partial or uncertain, check the server before making another change. Hover over the result in the operation history for unconfirmed IDs or setting names when available.

**Server preferences…** opens a separate editor for normal and alternative download and upload limits. Values are in KiB/s. Zero means unlimited. Save sends only fields you changed. On conflict, reopen the editor and review the current values. This editor cannot change the local engine, the desktop, the active rate mode, credentials, Web UI access, network binding, shell hooks or server lifecycle.

The Linux M7 AppImage uses the same explicit profile as M5 and M6. Quit the previous preview before launching it. To roll back, quit M7 and reopen the earlier preview. Switching clients cannot undo changes already made on a server.

## Implementation and limits

- [RemoteTransferFeed](../src/gui/remotetransferfeed.cpp) projects changed rows into review data. [Native dialogs](../src/gui/remotemanagement.cpp) freeze the original targets and never look up a local torrent. Changing the selection, losing the connection, revoking controls or changing reviewed data invalidates an open review. A selection change during the final network check also revokes permission for that operation.
- [Command validation](../src/desktop/commands.cpp) checks the current snapshot, explicit canonical IDs, incarnations, count, confirmation state and payload. The [connection worker](../src/desktop/connection.cpp) fetches `torrents/info?hashes=…` for exactly the selected IDs and checks the name, added time, category, management mode and all three paths. Missing, duplicate, unexpected, moving or changed targets stop the entire request. It checks the permission and committed connection token again before posting. A concurrent sync can conservatively invalidate an operation. Review it again.
- Both removal modes use `torrents/delete` with explicit `hashes` and `deleteFiles`. The other actions use `torrents/setLocation`, `torrents/setCategory` and `torrents/setAutoManagement`. Only a later sync can confirm the requested list state. The API has no atomic compare-and-set. Another client can still change a torrent between the last check and the write. A timeout, disconnect or ambiguous response never triggers automatic replay.
- [ServerPath](../src/desktop/management.cpp) accepts absolute POSIX, drive and UNC paths independently of the desktop OS. It preserves the input for transmission and compares separators lexically for drive and UNC paths. The client rejects relative paths, dot components, control characters, unsupported syntax and inputs over 4,096 characters. The server decides filesystem validity and permissions. No desktop path resolution, file operations or local picker are used for server destinations.
- Folder reads use `app/getDirectoryContent` with `mode=dirs` and a percent-encoded `dirPath`. An empty field browses from `/` without changing the destination. Enter a drive or share root on a Windows server. Only direct children are shown. Invalid, denied or oversized listings leave manual entry available. There is one cancellable dialog read per connection. Replies to management reads are bounded at 2 MiB and folder lists at 10,000 entries.
- The worker extracts only `dl_limit`, `up_limit`, `alt_dl_limit` and `alt_up_limit` from `app/preferences`. Missing or unrepresentable fields stay disabled. Editable values must fit a nonnegative signed 32-bit byte count in whole KiB/s. Before saving, the worker rereads the fields and compares each edited value against its baseline. Unrelated changes are preserved. It sends a JSON patch in the `json` form field to `app/setPreferences` and verifies the changed values with another read. Raw preferences never enter the GUI, settings or operation history.

## Reproduction on Linux

Reuse the [build configurations](LOCAL_TRANSFERS.md#local-build-record), [isolated test wrapper](LOCAL_REGRESSION.md#additional-network-isolation) and [stock server builds](REMOTE_SYNC.md#reproduction-on-linux). These tests launch their own subprocesses in disposable profiles. Pass paths to executables only. Never point destructive tests at a running service or a user profile.

```sh
out="$HOME/Code/qbitrelay-build"
stock="$HOME/Code/qbitrelay-research"
for name in nox desktop desktop-asserts desktop-no-webui; do
    b="$out/$name"
    cmake --build "$b" --parallel 3
    run_qbitrelay_isolated env QBITRELAY_TEST_NOX="$out/nox/qbittorrent-nox" \
        ctest --test-dir "$b/test" --output-on-failure --no-tests=error
done
b="$out/desktop"
run_qbitrelay_isolated "$b/test/testremoteconnection" serverPaths management
run_qbitrelay_isolated "$b/test/testlocalsession" testResume
run_qbitrelay_isolated env QBITRELAY_SCALE_ROWS=10000 QBITRELAY_SCALE_STEPS=15 \
    "$b/test/testsyncscale" sortedList
for version in 5.0.5 5.1.4 5.2.4; do
    run_qbitrelay_isolated env QBITRELAY_TEST_NOX="$out/nox-$version/qbittorrent-nox" \
        "$b/test/testremoteconnection" localServer
done
run_qbitrelay_isolated env QBITRELAY_TEST_NOX="$stock/build-nox/qbittorrent-nox" \
    "$b/test/testremoteconnection" localServer
run_qbitrelay_isolated env QBITRELAY_TEST_DESKTOP="$stock/build-5.3.2/qbittorrent" \
    "$b/test/testremoteconnection" localServer
```

## Verification record

On Ubuntu 26.04 x86-64 with Qt 6.10.2, each desktop configuration passed 27 of 27 CTest entries. The headless configuration passed 24 of 24.

- The [protocol tests](../test/testremoteconnection.cpp) passed nine focused Qt Test entries. They cover path syntax, directory boundaries, exact encoded requests, stale or replaced targets, revocation during review, conflicts, failed reads, partial removal, lost responses and deadlines. A matching client-side sentinel retained its original contents. The partial-removal case verifies one write followed by two sync reads.
- The [desktop regression](../test/testlocalsession.cpp) passed four focused entries covering both resume storage formats. It exercises cancellation, selection changes, separate deletion confirmation against a rejecting mock, browsing without setting a default, a one-field preferences patch and an unchanged local upload limit.
- Stock nox 5.0.5, 5.1.4, 5.2.4 and 5.3.2 and desktop 5.3.2 passed. The fixture checks actual payloads inside a temporary server directory after relocation and both removal modes. It checks a category assignment, automatic management, directory listing, stale preference conflict and unchanged values for the three unedited limits.
- A short sorted-list check with 10,000 rows and 15 ordinary updates measured 1.90 ms p95 GUI work, 265 ms for first delivery and application and 181 ms for a 5,000-row burst. These are single-run offscreen measurements.
- The x86-64 AppImage connected to stock nox 5.3.2 under Xvfb, opened and cancelled the removal and preferences dialogs, browsed server directories, exercised existing controls and exited while the server continued running. Headless Weston covered Wayland startup and clean exit.

See the [M8 qualification record](RELEASE_QUALIFICATION.md) for updated platform, installer and endurance results.
