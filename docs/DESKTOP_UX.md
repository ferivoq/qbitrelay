# M14 · Desktop controls and torrent destinations

See the [M19 preview](BETA_PREVIEW.md) for current behavior, including [batch adds](BATCH_ADDS.md), [server preferences](SERVER_PREFERENCES.md) and [content renames](CONTENT_MANAGEMENT.md). The following record describes the earlier milestone.

## Add a torrent

Open a `.torrent` from your file manager. With a saved server and the interactive add dialog enabled, **Add to** starts on **Local**. Pick a server to see its settings, then confirm with **Add to server**. Switch back to **Local** for the original form and **Add locally**. Changing the destination never sends an add. Closing the dialog leaves the selected server connected.

When you are already managing a server, you can start from its transfer list.

| Action | Linux shortcut | What opens |
| --- | --- | --- |
| **Add file** | **Ctrl+O** | Choose a local torrent file, then review it for this server. |
| **Add magnet** | **Ctrl+Shift+O** | Enter one magnet link or info hash and review the settings. |
| Drop or paste into the list | **Ctrl+V** to paste | Review a single copied file, magnet or info hash for this server. |
| Find files in a torrent | **Ctrl+F** in the upload dialog | Filter the file tree when file selection is available. |
| **Server preferences…** | **Alt+O** | Review the selected server's speed limits and queueing settings. |

Drop and paste accept one local `.torrent` file from a file manager. Plain path text, network file URLs, HTTP links and multiple items are ignored. The app always requests a copy. Canceling leaves the original in place. A server receives the torrent metadata or magnet, including private tracker information, only when you confirm. [Magnet previews](TRANSFER_OPTIONS.md) still require an explicit choice before local peer discovery. [Silent adds and automation](DAILY_USE.md#open-a-torrent-file) stay local.

### Settings on the left

- Leave **Torrent Management Mode** on **Server default** to use the server's own settings. **Automatic** lets the server determine the location. Entering a folder in **Save at** selects **Manual**.
- Use the folder button to browse the server. Double-click to enter a folder, use **Alt+Up** to go up, or type an absolute server path and press **Enter**. Choose **Select folder** to use the selected subfolder or the current directory. **Cancel** preserves the previous path. You can also type a path directly when the server does not allow browsing.
- Choose an existing server category. Click **…** beside **Tags** for the same picker as Local, populated from this server and your current entry. You can also type tags separated by commas.
- **Start torrent** starts unchecked for a server. Check it to request an immediate start. It stays off when you customize file priorities. The message next to **Add to server** tells you what will happen.

### Files on the right

Uncheck a file or folder to skip it. Select rows and right-click or use **Set priority…** to change their priority. The selection count and size cover all files, including those hidden by the filter. **Reset** returns to the server's defaults. Drag the divider to give long filenames more room.

With a [supported server](FILE_SELECTION.md#using-the-preview), qBitRelay adds custom selections stopped and verifies the priorities. Check **History** or **Files** before pressing **Start**. On older servers, leave **Start torrent** unchecked and set priorities from **Files** after adding. Magnets have no local file tree. If a response is lost, check the server before retrying.

## Find controls and details

Choose **Add server…** on first use. Once you have saved profiles, return to **Local → Servers…** to manage them. The [sign-in guide](DAILY_USE.md#sign-in-once) explains password storage and saved control consent. If the bar says **Read only**, enable controls on a server you intend to change. Reconnection after an outage requires fresh consent.

The toolbar follows the active session. Local tools return when you switch back. On a server, select torrents to enable actions such as **Start**, **Stop** and **Remove**. The gear opens [server preferences](TRACKERS_AND_LIMITS.md). Hover over the connection status to see the last update and versions. Results briefly appear next to **History**, which retains the last 100 actions in memory.

Select one transfer and open **General** for progress, **Transfer** statistics and **Information**. The values are selectable. Paths and hashes have full rows, and the number of columns adapts to the pane width. Server paths refer to the server's filesystem.

## Verification

Run from the source root with [isolated temporary homes and loopback networking](LOCAL_REGRESSION.md#additional-network-isolation). The [stock server fixtures](REMOTE_SYNC.md#reproduction-on-linux) use disposable data.

```sh
out="$HOME/Code/qbitrelay-build"
stock="$HOME/Code/qbitrelay-research"
b="$out/desktop"
for name in desktop desktop-no-webui desktop-asserts nox; do
    cmake --build "$out/$name" --parallel 3
    run_qbitrelay_isolated env QBITRELAY_TEST_NOX="$out/nox/qbittorrent-nox" \
        ctest --test-dir "$out/$name/test" --output-on-failure --no-tests=error
done
run_qbitrelay_isolated "$b/test/testlocalsession" testResume testRemoteFileTree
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

[Widget regressions](../test/testlocalsession.cpp) cover both resume formats, the destination switch, controls, server tags, folder selection and cancellation, drop acceptance, paste validation, selective upload constraints, details and stale replies. The [upload form](../src/gui/remoteadd.cpp) uses the existing command and confirmation paths. The [folder picker](../src/gui/remotemanagement.cpp) cancels obsolete reads. Neither requires changes on the server.

### Linux preview results

- The x86-64 AppImage under Xvfb and Openbox showed the interactive file dialog at 910 × 710 and 790 × 560 with the confirmation row visible. The toolbar opened the file chooser directly. **Ctrl+F** narrowed the tree. **Alt+O** opened server preferences while connected and local preferences after switching back. Canceling left both torrent lists unchanged. Headless Weston covered Wayland startup and exit.
- On stock nox 5.3.2, a synthetic three-file torrent reached the server stopped. Its resume data recorded Skip, Maximum, Skip in the original order and zero bytes downloaded. A separate add with **Start torrent** checked started in the requested manual directory. Neither operation added a local torrent or removed the original file.
- A direct magnet and a magnet forwarded to a running instance each reached the chosen server once in separate runs. Canceling a pasted magnet added nothing. With `QBITRELAY_DISABLE_REMOTE=management,adds`, paste and the tested management shortcuts left both sessions unchanged.
- Stock nox 5.0.5, 5.1.4, 5.2.4 and 5.3.2 and Web UI enabled desktop 5.3.2 passed the loopback integration suite. A short offscreen check with 10,000 sorted rows and 15 updates measured 1.93 ms p95 ordinary GUI work, 279 ms for first delivery and application and 188 ms for a 5,000-row burst. Sustained performance remains a separate release check.
- Ubuntu 26.04, Qt 6.10.2 and libtorrent 2.0.12 passed all 105 CTest entries. Standard desktop, desktop with assertions and desktop without inbound Web UI or QtKeychain each passed 27/27. Headless passed 24/24. Windows and macOS still require [native qualification](RELEASE_QUALIFICATION.md#release-decision).
