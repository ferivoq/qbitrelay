# M5 · Read-only remote sessions

This record describes M5. [M6](REMOTE_CONTROLS.md) and [M7](REMOTE_MANAGEMENT.md) add opt-in remote commands while retaining the read-only default.

The desktop starts on **Local**. Selecting a saved server changes the native transfer view and leaves the local BitTorrent engine running. A saved profile never initiates a connection at startup. The headless build has no outbound desktop client.

## Try the preview

1. From **Local**, choose **Servers… → Add server…**. Enter a unique display name, the server's Web UI base URL and its username. For example, use `https://example.org/qbt/` when the WebUI is mounted at that prefix. Leave the API suffix out.
2. In [M9](DAILY_USE.md), enter the password and choose **Save & connect**. Use **Connect without a password** only for an endpoint that already accepts anonymous requests. M19.2 also offers the system keychain for HTTP profiles with explicit HTTP permission on supported builds. Check the per-server controls option if you want to make changes upon connecting.
3. Check the target, connection state and last update above the table. Use the sidebar or the name filter to narrow the list. Choose a row and one of the six detail tabs. The bottom line reports rates, free space and DHT node count. Hover over it for the peer connection status.
4. Use **Reconnect** to try a fresh connection. **Cancel** abandons an in-progress attempt. **Local** restores the existing local tabs, selection and actions. Return to Local to edit, remove or forget a saved connection. Close open dialogs before switching.

In [M8](RELEASE_QUALIFICATION.md), the platform Find shortcut focuses the remote search field and selects its text. Esc clears it and returns focus to the list. The count shows matches out of all torrents when filtered. The title keeps the server, permission and connection state visible. The last update stays in the session bar. History can collapse without losing results. A new result opens it again.

Use a separate test profile for development. The Linux M5 preview AppImage supplies its own profile root at `$XDG_DATA_HOME/qbitrelay-m5`, defaulting to `~/.local/share/qbitrelay-m5`. Quit the earlier preview before starting the new one. The new build picks up saved profiles under the same root. The preview does not install a system client or change file associations. Local transfers and automation remain real, including when a remote view is visible.

## Desktop identity and profiles

The desktop identifies itself as **qBitRelay**. Linux builds produce `qbitrelay` with desktop ID `io.github.ferivoq.qBitRelay`. The version number tracks the upstream base. The normal application, tray, splash, Windows and macOS icons use the [project icon](../assets/icon.svg). The packaged PNG, ICO and ICNS files are rasterizations of that asset made with librsvg, icotool and png2icns. Upstream attribution remains in About and the license files.

The default GUI configuration and data roots now use the qBitRelay application name. On Linux they normally resolve to `~/.config/qBitRelay` and `~/.local/share/qBitRelay`. Stock settings and torrents are left in their existing directories. No default profile is copied or migrated. Explicit `--profile` roots and portable profiles retain the existing `qBittorrent` subdirectory and any configuration suffix. The internal settings file name, Web API, torrent protocol and headless executable keep their upstream conventions. Never point two clients at the same live profile.

## Switching and ownership

[SessionPanel](../src/gui/sessionpanel.cpp) owns the [profile store](REMOTE_CONNECTIONS.md), connection objects and a stack of native pages. The existing local tabs remain constructed. A candidate has its own worker, cookie jar and [main-data cursor](REMOTE_SYNC.md). The previous binding remains current through login, version probes and preparation of the first full snapshot. The worker must acknowledge a successful commit by reporting Ready before the initial switch. Failure or cancellation retires only the candidate. A dialog opened during connection also prevents a target change.

[RemoteTransferFeed](../src/gui/remotetransferfeed.cpp) projects validated values into the [M2 transfer list](LOCAL_TRANSFERS.md). A full snapshot gets a fresh feed and target identity. Each feed tracks reported categories and tags separately from references by rows. Parent categories are registered first. Empty children are retired first. Tracker-only changes use a reverse membership index. Tracker hosts are displayed without credentials, paths or query strings. Missing values can show as unavailable. Unknown states remain visible.

The GUI applies up to 512 row upserts per event-loop turn. The first list and filters attach after projection. Deltas update the existing models. The consumer acknowledges a frame only after finishing it. The main-data protocol bounds the input, but registry changes, removal processing and construction of the native filters can still occupy a GUI turn. Large updates can be visible in progress. A full replacement resets the remote selection and filters.

[MainWindow](../src/gui/mainwindow.cpp) resolves shared transfer actions against the active list. It disables local menus and tray commands, guards clipboard adds and tab shortcuts, hides local statistics and identifies the remote target in the title. Remote feeds reject every mutation at dispatch. Remote paths are display strings. Remote rows have no local torrent pointer, filesystem action, drop handler or favicon request. Inbound WebUI, IPC, RSS, watched folders, shutdown rules and resume data stay local. Stale pages disable the view and cancel detail reads. A confirmed window exit retires active and pending connections and waits asynchronously for their workers to drain.

## Detail reads

[RemoteDetails](../src/gui/remotedetails.cpp) observes the selected row of the sorted view. It resolves the source row to a binding, ID and incarnation. Changing the tab, hiding the view, losing the selection or changing connections invalidates previous results. [Connection](../src/desktop/connection.cpp) permits one detail request alongside the main poll. It verifies membership in the committed snapshot, uses the negotiated network manager and refreshes the current tab after main commits. No requests originate in model data access.

| Tab | GET resource under `api/v2/` | Presentation |
| --- | --- | --- |
| General | `torrents/properties` | Server save path, sizes, pieces, connections and time |
| Files | `torrents/files` | Server-relative name, size, progress and priority |
| Trackers | `torrents/trackers` | Host, status and counts |
| Peers | `sync/torrentPeers` | Address, port, client, progress and speeds |
| Web Seeds | `torrents/webseeds` | Host only |
| Pieces | `torrents/pieceStates` | Consecutive runs of missing, downloading and completed pieces |

Every request uses the selected torrent's API ID. The [worker-side reader](../src/desktop/details.cpp) starts the peer cursor at zero for each selection, merges sparse fields and removes departed peers. It retains only the displayed fields. The decoded response limit is 16 MiB. The table permits 100,000 rows or piece runs and the peer cache permits 10,000 entries. Failed, malformed or oversized responses make that tab unavailable until reselected. A successful empty collection shows **No entries**. The first preview offers viewing only. Adding, starting, stopping, deleting, renaming, editing server settings and opening server paths are outside M5.

## Verification on Linux

Reuse the [isolated shell function](LOCAL_REGRESSION.md#additional-network-isolation) and [build directories and stock server commands](REMOTE_SYNC.md#reproduction-on-linux). Run from the source root.

```sh
out="$HOME/Code/qbitrelay-build"
for name in desktop desktop-asserts desktop-no-webui nox; do
    b="$out/$name"
    cmake --build "$b" --parallel 3
    run_qbitrelay_isolated env QBITRELAY_TEST_NOX="$out/nox/qbittorrent-nox" \
        ctest --test-dir "$b/test" --output-on-failure --no-tests=error
done
run_qbitrelay_isolated env QBITRELAY_SCALE_ROWS=10000 QBITRELAY_SCALE_STEPS=15 \
    "$out/desktop/test/testsyncscale" sortedList
```

- [Local regression](../test/testlocalsession.cpp) exercises both legacy and SQLite resume storage, two local torrents including one running, the same ID on both servers, a failed login, an open dialog, delayed details, removals, stale state, return to Local and shutdown during a pending snapshot. The fake servers record only reads and the expected login. Local restart and automation checks remain enabled.
- [Connection tests](../test/testremoteconnection.cpp) cover independent peer cursors, sparse peer updates, removal, new selections, redirects, absent IDs and shutdown. An isolated private torrent verified all six resources on stock nox 5.0.5, 5.1.4, 5.2.4 and 5.3.2 and desktop 5.3.2 with WebUI.
- [Scale test](../test/testsyncscale.cpp) now uses the production remote feed. A short 10,000-row release run on Ubuntu x86-64 with Qt 6.10.2 offscreen used 15 ordinary updates of 100 rows each. First delivery through table paint took 245 ms. Ordinary GUI work measured 1.7 ms at p95. A 5,000-row burst took 177 ms across slices, 100 removals took 14 ms and replacement took 103 ms. These timings describe one synthetic run. The longer M4 measurements used the earlier test adapter.
- The x86-64 AppImage was smoke tested in isolated Xvfb and headless Weston sessions. The X11 check used the password prompt to connect to stock nox 5.3.2, verified the displayed test torrent, category and counts, exercised shortcuts and quit with the server still running.
- An upgrade check used the original preview to create a disposable server from the UI, quit, then opened the branded preview with the same home directory. It started on Local and connected using the saved entry. The server file was byte-identical. An independent check started stock desktop and qBitRelay together under a temporary home and verified separate default settings and logs.
- The desktop, assertion-enabled desktop and desktop without inbound WebUI each passed 27 CTest entries. The headless build passed 24.

The branded package was tested on Ubuntu. CachyOS, Windows, macOS, real WAN conditions, platform secret stores and the full long-duration M5 performance matrix remain unverified for this build. Read-only behavior is enforced by this client. Server-side account permissions still apply to the underlying session.
