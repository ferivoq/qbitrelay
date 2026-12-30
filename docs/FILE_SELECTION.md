# M10 · Choose remote files before downloading

See [M14](DESKTOP_UX.md) for updated controls. The Linux preview adds file selection to both remote **Add file** and the [file-manager destination picker](DAILY_USE.md#open-a-torrent-file). The local add dialog and silent adds keep their existing behavior.

## Using the preview

1. Open a `.torrent` and choose a saved server, or use **Add file** while managing that server. Check the target. Choosing a file loads the preview on this computer.
2. Uncheck unwanted files or [whole folders](ORGANIZATION.md#select-files-and-folders). Use the filter to narrow the list. **Select visible** and **Clear visible** affect only matching files. The count and size cover the entire selection. Select rows to assign **Skip**, **Normal**, **High** or **Maximum**. **Reset** restores server defaults.
3. Choose **Add to server**. An explicit selection replaces the server's default filename exclusions for this torrent. The app requires at least one wanted file and locks **Start torrent** off for custom selections.
4. Look for **File priorities verified** in the session bar or **History**. Select the torrent and choose **Start** when ready. If confirmation is missing, inspect the server's list and **Files** tab first. An interrupted add may already be present. The client never resends it automatically.

| Stock server tested | Web API | File selection |
| --- | --- | --- |
| 5.3.2 desktop and nox | 2.16.2 | Choose before upload and verify while stopped |
| 5.2.4 nox | 2.15.1 | Choose before upload and verify while stopped |
| 5.1.4 and 5.0.5 nox | 2.11.4 and 2.11.2 | Add stopped and set priorities from the [Files tab](REMOTE_CONTROLS.md#using-the-preview) before starting |

Other API versions keep the existing read-only policy. Magnets retain their existing workflow. They do not include the local file list needed for this preview. File selection is available for up to 20,000 non-padding entries. Larger torrents retain the ordinary upload route within the 16 MiB metadata limit. A selection controls file priorities. BitTorrent pieces can overlap adjacent files.

## Protocol and safety

- The [shared editor](../src/gui/remoteupload.cpp) loads local metadata on the thread pool. Results are scoped to the current file and widget lifetime. The model stays on the GUI thread. The [metadata reader](../src/desktop/uploadmetadata.cpp) skips libtorrent padding entries and preserves the original file order independently of filtering and local form edits.
- The [encoder](../src/desktop/commands.cpp) reopens the input on the connection worker and compares its complete SHA-256 fingerprint with the preview. It checks IDs, duplicates, category, queue capability, valid priority values and the stopped flag. Both hashes are considered for hybrid torrents. An unchanged priority form uses the original direct multipart upload and keeps server defaults.
- On explicit selective upload, the [worker](../src/desktop/connection.cpp) sends the metadata once to `torrents/parseMetadata`. The server receives the whole torrent, including any private tracker data, even if the add subsequently fails. The response must contain exactly one matching torrent, its hashes, private flag and the exact ordered paths and lengths. No tracker or comment text enters history.
- The worker rechecks permission, connection identity, attempt, current snapshot and duplicate status. A concurrent sync can advance while metadata uploads. An unacknowledged frame prevents submission. The client sends one form-encoded `torrents/add` with the full v2 hash when available, otherwise v1, plus the ordered priorities and `stopped=true`. The [stock controller](../src/webui/api/torrentscontroller.cpp) uses its metadata cache for this form and rejects priorities if that cache entry has expired. There is no fallback add.
- A fresh acknowledged sync must show the expected torrent stopped. A separate `torrents/files` read must match every index, length and priority while the same row incarnation remains stopped. Layout changes may affect display paths. Metadata and file responses are bounded to 8 MiB each. Qt may retry a dropped read. Neither POST is rewindable. No step sends a start, delete or compensating write.
- Server state can still change outside this client. Verification reports the observed state. In particular, another user can start or remove a transfer. Closing the desktop does not undo a submitted add.

## Verification

Use the [isolated Linux wrapper](LOCAL_REGRESSION.md#additional-network-isolation) and [stock server matrix](REMOTE_SYNC.md#reproduction-on-linux) with synthetic data only. The preview uses the existing M5–M9 profile layout. Quit older previews before testing. To roll back, quit and launch M9. Already submitted transfers remain on the server.

```sh
out="$HOME/Code/qbitrelay-build"
b="$out/desktop"
cmake --build "$b" --parallel 3
run_qbitrelay_isolated "$b/test/testremoteconnection" uploadSelection selectiveRequests
run_qbitrelay_isolated "$b/test/testlocalsession" testResume
run_qbitrelay_isolated "$b/test/testremoteconnection" management:delete management:delete management:delete
for name in desktop desktop-no-webui desktop-asserts nox; do
    cmake --build "$out/$name" --parallel 3
    run_qbitrelay_isolated env QBITRELAY_TEST_NOX="$out/nox/qbittorrent-nox" \
        ctest --test-dir "$out/$name/test" --output-on-failure --no-tests=error
done
```

- On Ubuntu 26.04 with Qt 6.10.2, CTest passed 27/27 in each desktop configuration (standard, assertions enabled, and WebUI and QtKeychain disabled) and 24/24 headless. The [isolated keychain checks](DAILY_USE.md#verification) also passed. The local resume test waits for the completed file to reach its expected size. The removal test now revokes the review before the fixture sends its reply, avoiding a race with a timer.
- The [protocol tests](../test/testremoteconnection.cpp) exercise private v1, v2 and hybrid files, padding, a changed source, invalid priorities, mismatched and reordered metadata, revoked consent, a duplicate appearing during upload, cache expiry, lost replies and incorrect readback. The [GUI tests](../test/testlocalsession.cpp) cover both resume formats, filtered selections, empty selections, priority preservation, changing files and destinations, and the older read-only preview.
- Stock 5.2.4 and 5.3.2 accepted each synthetic format and reported the selected priorities, stopped state and zero downloaded bytes. Stock 5.0.5 and 5.1.4 passed the ordinary upload and post-add priority tests and refused selective dispatch in the client.
- On Xvfb with Openbox, the Linux AppImage sent a three-file torrent to a disposable stock 5.3.2 instance. The server's saved resume data contained priorities 0, 7 and 0, a stopped transfer and zero downloaded bytes. The local queue stayed empty and the source remained on disk with auto-delete set to Always. Opening from the remote toolbar and canceling submitted nothing. Headless Weston exercised startup and clean exit.
- The native [release checks](RELEASE_QUALIFICATION.md#release-decision) remain open. Linux fixture results do not qualify Windows or macOS.
