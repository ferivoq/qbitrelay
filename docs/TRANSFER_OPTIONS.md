# M13 · Magnet destinations and transfer options

See the [M19 preview](BETA_PREVIEW.md) for current behavior, including [batch adds](BATCH_ADDS.md), [server preferences](SERVER_PREFERENCES.md) and [content renames](CONTENT_MANAGEMENT.md). The following record describes the earlier milestone.

Quit the previous preview before launching M13. The Linux AppImage uses the same profile directory as M5–M12. Startup stays on **Local**. Saved accounts and their control settings carry over.

## Open a magnet

With at least one saved server and the interactive add dialog enabled, open a magnet link in qBitRelay. The **Add to** picker also handles a direct info hash that the local parser recognizes.

- **Local** starts selected. Click **Add locally** to add with the current settings. Use **Load files locally** first if you want to retrieve metadata and choose files on this computer. This step may contact trackers and peers. Choosing a server later cancels a pending local preview, but cannot undo those contacts.
- Choose a saved server to connect or reuse the current connection. Enable controls if needed. Review the ID, name, category, tags, location and download options, then choose **Add to server**. The server receives the original magnet, including its trackers. The form shows the ID and uses the display name as a hint. It leaves tracker URLs out of the preview and action history.
- In [M14](DESKTOP_UX.md), **Start torrent** starts unchecked. A magnet carries no file list. If you need file priorities before starting a transfer, use a [selective torrent file upload](FILE_SELECTION.md) on a supported server. A stopped magnet may need to run to obtain metadata on the server.
- With a writable server connected, focus its torrent list and press **Ctrl+V** (**⌘V** on macOS) to review one magnet or info hash. This shortcut ignores HTTP URLs and multiline input. Canceling leaves both sessions unchanged. You can also use **Open URL** for a magnet.

A failed server connection or submission never falls back to Local. Silent adds, watched folders, automated jobs and HTTP downloads including redirects remain local. Without saved servers, with the add dialog skipped, or with remote adds [disabled](RELEASE_QUALIFICATION.md), the original local flow applies.

## Change an existing transfer

Select **one** remote torrent, right-click and choose **Transfer options**. Checkmarks reflect the last synchronized server settings. A missing setting is disabled. Options require controls, a supported API, the management feature and a complete review of a torrent that is not moving.

| Setting | Effect | Web API method | Sync field |
| --- | --- | --- | --- |
| Force start | Start immediately and bypass the queue. Uncheck to return to regular queueing. Use **Stop** to stop the transfer. | `torrents/setForceStart` | `force_start` |
| Download in sequential order | Request pieces in order from the beginning. | `torrents/toggleSequentialDownload` | `seq_dl` |
| Download first and last pieces first | Prioritize the beginning and end of files. | `torrents/toggleFirstLastPiecePrio` | `f_l_piece_prio` |

The existing **Ctrl+M** shortcut on Linux and Windows enables force start for one selected torrent. Pressing it again leaves a forced torrent alone. Commands for all visible rows cannot force start remote torrents.

The [menu](../src/gui/remotecontrols.cpp) records the current selection and reviewed values. The [command worker](../src/desktop/commands.cpp) checks the selected server, torrent identity and current snapshot, then requests `torrents/info` for exactly that hash. A missing, malformed or changed flag blocks the write. A subsequent sync must show the requested value on the same torrent before the action is confirmed.

The two download-order endpoints are toggles. Another client can still change a setting between the read and the write. If the result is uncertain, check **History** and reopen the menu after the next update. qBitRelay never repeats the toggle automatically.

## Local preview lifetime

The [destination picker](../src/gui/addnewtorrentdialog.cpp) retains the original link even if local metadata arrives. The [local session](../src/base/bittorrent/sessionimpl.cpp) owns the temporary libtorrent handle. Cancellation may happen before libtorrent delivers that handle. In this case the session removes the newly created handle when it arrives, leaving content untouched. It refuses to adopt a duplicate as a preview. An explicit local add for the same ID waits for this cleanup without blocking the GUI thread. This queue is local to the libtorrent session. It holds no server commands.

## Verification

Run the following from the source root using the [isolated Linux wrapper](LOCAL_REGRESSION.md#additional-network-isolation) and [dedicated server binaries](REMOTE_SYNC.md#reproduction-on-linux). These tests make changes to disposable torrents and profiles.

```sh
out="$HOME/Code/qbitrelay-build"
stock="$HOME/Code/qbitrelay-research"
b="$out/desktop"
for name in desktop desktop-no-webui desktop-asserts nox; do
    cmake --build "$out/$name" --parallel 3
    run_qbitrelay_isolated env QBITRELAY_TEST_NOX="$out/nox/qbittorrent-nox" \
        ctest --test-dir "$out/$name/test" --output-on-failure --no-tests=error
done
run_qbitrelay_isolated "$b/test/testremoteconnection" transferOptions management syncSwitching
run_qbitrelay_isolated "$b/test/testlocalsession" testCancelMetadata testResume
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

- [Protocol tests](../test/testremoteconnection.cpp) cover stale and incomplete records, disabled controls, invalid or multiple targets, revocation during review, lost responses, single writes and confirmation from a sparse update. The 100-switch test now allows 30 seconds for loaded CI hosts. It still checks all 303 requests and stale results. Application timeouts are unchanged.
- [Local regression tests](../test/testlocalsession.cpp) cover legacy and SQLite resume storage, early cancellation, local acceptance during a pending preview, no peer discovery before a choice, an unavailable flag, paste review and a rejected remote add. The cancellation regression failed on both storage modes before the fix and passed 20 consecutive paired runs afterward.
- Stock nox 5.0.5, 5.1.4, 5.2.4 and 5.3.2 plus desktop 5.3.2 passed. All five confirmed both directions of all three options on disposable transfers.
- The x86-64 AppImage under Xvfb and Openbox sent one stopped magnet to stock 5.3.2, canceled another via paste and left the local resume directory empty. A second launch forwarded a magnet to a running client connected to a server. The picker still opened on Local and delivered once to the chosen server. A separate local preview and add left the server unchanged.
- Server resume data confirmed the menu changes, force start after two presses of **Ctrl+M** and file priorities after a selective upload. With `QBITRELAY_DISABLE_REMOTE=management,adds`, the options were disabled and the shortcuts left both sessions unchanged. Tracker, queue, rate, renaming and category checks passed. Headless Weston covered Wayland startup and exit. The [isolated keychain checks](DAILY_USE.md#verification) passed with both an available and an unavailable secret store.
- A short offscreen check with 10,000 sorted rows and 15 updates during a build measured 2.39 ms p95 ordinary GUI work, 283 ms for first delivery and application and 317 ms for a 5,000-row burst. This single run does not qualify sustained performance.
- Ubuntu 26.04, Qt 6.10.2 and libtorrent 2.0.12 passed all 105 CTest entries. Standard desktop, desktop with assertions and desktop without inbound WebUI or QtKeychain each passed 27/27. Headless passed 24/24. Windows and macOS still require [native release qualification](RELEASE_QUALIFICATION.md#release-decision).
