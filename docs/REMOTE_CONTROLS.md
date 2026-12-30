# M6 · Remote controls and adding torrents

See [M10 file selection](FILE_SELECTION.md) for selective stopped uploads on supported servers. See [M11](TRACKERS_AND_LIMITS.md) for rate checks, trackers and server preferences. [M13](TRANSFER_OPTIONS.md) covers magnet routing and per-torrent transfer options. See [M14](DESKTOP_UX.md) for the current toolbar, file picker and start checkbox. The direct add protocol below describes M6.

## Using the preview

1. Start on **Local** and select a saved server as in the [M5 setup guide](REMOTE_DESKTOP.md). Check its name and connection status. Connections default to read-only. [M9](DAILY_USE.md) can remember your explicit choice per server.
2. Check **Enable controls** to allow changes to that server. This temporary grant resets when you switch, reconnect or replace the remote view. Your local session continues running.
3. Select up to 100 torrents. Use **Start** or **Stop** on the toolbar, Ctrl+S or Ctrl+P, or the right-click menu. The menu also provides queue moves, a recheck confirmation, reannounce, per-torrent upload and download limits in KiB/s (zero clears a limit), and single-tag changes. Queue moves require queueing on the server.
4. To change file priority, select a torrent and open **Files**. Select up to 100 files and right-click. The choices are **Do not download**, **Normal**, **High** and **Maximum**. The server controls how skipped files are stored. No server file opens on this computer.
5. Use **Open URL** for one magnet or **Open** to choose one local `.torrent` file. Check the server in the dialog before submitting. Leave **Server save path** empty for server defaults or enter a path as the server sees it. A supplied path requests manual management for the new torrent. **Add stopped** is checked initially. The file stays on this computer. The upload includes its metadata, which may contain private tracker information.
6. Read the brief result beside the session selector. **History** keeps the last 100 operations in memory, including results for earlier sessions. If the result is uncertain, check the server before submitting again.

**Pause Session** and **Resume Session** affect every transfer on that server. Each requires explicit confirmation. They are available only with Web API 2.16.2 and a reported session state. Stopping selected torrents has a separate endpoint. [M7](REMOTE_MANAGEMENT.md) adds reviewed removal, deletion, moves, category and automatic management changes and a limited server preferences editor. Server shutdown remains unavailable.

The Linux M6 AppImage uses the M5 preview profile directory. Quit M5 before running M6. To return to read-only access, uncheck **Enable controls**. To roll back the desktop, quit M6 and launch the earlier preview. Switching or closing the client cannot undo an operation that reached the server.

## Dispatch and results

- The [desktop binding](../src/gui/remotetransferfeed.cpp) checks the selected feed and row identities. The [connection](../src/desktop/connection.cpp) checks the acknowledged profile, generation, attempt and snapshot token. Switching revokes the permission associated with queued work. The worker repeats capability and incarnation checks against committed state before sending. It refuses to dispatch during a pending snapshot. Silent IPC and automated adds stay local. The [destination picker](DAILY_USE.md) and [remote list paste](TRANSFER_OPTIONS.md) require confirmation before they send anything to a server.
- The [command encoder](../src/desktop/commands.cpp) accepts a fixed set of actions. It uses explicit canonical torrent IDs, validates the entire selection and groups matching parameters in one bounded POST. Larger selections are refused in full. An empty tag would clear all tags on some servers, so each tag change requires one nonempty name without commas. A file command needs an index from the current torrent's complete, ordered Files response and the current selection generation.
- The worker reads a deliberately selected local file of at most 16 MiB and uses the existing libtorrent metadata parser without a local session. It checks the add against the current IDs and reported info hashes. A known duplicate sends nothing. Concurrent changes by another client can still race this check. Uploads use a generic filename. Magnets are form-encoded. The client never forwards arbitrary source URLs, opens a server path locally or stores the input in the history.
- One operation may be outstanding per connection. The upload is sequential and cannot be rewound. Commands share the authenticated manager, origin, proxy prefix, TLS checks and manual redirect policy. A lost response, timeout, redirect, ambiguous response or interrupted operation yields an unknown outcome. Reconnection retries reads only. A 4xx rejection other than 408 or an explicit failure body reports rejection.
- A successful POST starts a bounded readback window of up to eight seconds. Only reads started after the reply can confirm a result. The client checks state, queue movement, limits, tags, session state, file priorities or the expected added ID. A stopped add must also appear stopped. A partial batch lists the unconfirmed IDs in the history entry's tooltip. **Confirmed** describes an observation, without attributing changes made concurrently by other clients. Queue commands at a boundary may have no observable effect. Recheck and reannounce report acceptance because completion cannot reliably be observed. An accepted add that has yet to appear stays **pending** in history. There is no background resubmission.

## Supported servers

| Stock server tested on Linux | Web API | Add response | Session pause and resume |
| --- | --- | --- | --- |
| nox 5.0.5 | 2.11.2 | Legacy text | Disabled |
| nox 5.1.4 | 2.11.4 | Legacy text | Disabled |
| nox 5.2.4 | 2.15.1 | JSON counts and IDs | Disabled |
| nox and desktop 5.3.2 | 2.16.2 | JSON counts and IDs | Verified |

The four tested Web API versions allow torrent controls. Other versions accepted by the read-only client stay read-only. Server permissions still apply. Newer add responses are checked for a single consistent success, pending or failure count and the expected ID where present. The client sends one add per operation to avoid ambiguous per-input results.

## Reproduction on Linux

Reuse the [build configurations](LOCAL_TRANSFERS.md#local-build-record), [network isolation function](LOCAL_REGRESSION.md#additional-network-isolation) and [stock binaries](REMOTE_SYNC.md#reproduction-on-linux). All servers run in disposable profiles with only loopback available. No existing server or user data is required.

```sh
out="$HOME/Code/qbitrelay-build"
for name in desktop desktop-asserts desktop-no-webui nox; do
    b="$out/$name"
    cmake --build "$b" --parallel 3
    run_qbitrelay_isolated env QBITRELAY_TEST_NOX="$out/nox/qbittorrent-nox" \
        ctest --test-dir "$b/test" --output-on-failure --no-tests=error
done
b="$out/desktop"
run_qbitrelay_isolated "$b/test/testremoteconnection" commands commandValidation incompleteCommands
run_qbitrelay_isolated "$b/test/testlocalsession" testResume
run_qbitrelay_isolated env QBITRELAY_SCALE_ROWS=10000 QBITRELAY_SCALE_STEPS=15 \
    "$b/test/testsyncscale" sortedList
for version in 5.0.5 5.1.4 5.2.4; do
    run_qbitrelay_isolated env QBITRELAY_TEST_NOX="$out/nox-$version/qbittorrent-nox" \
        "$b/test/testremoteconnection" localServer
done
stock="$HOME/Code/qbitrelay-research"
run_qbitrelay_isolated env QBITRELAY_TEST_NOX="$stock/build-nox/qbittorrent-nox" \
    "$b/test/testremoteconnection" localServer
run_qbitrelay_isolated env QBITRELAY_TEST_DESKTOP="$stock/build-5.3.2/qbittorrent" \
    "$b/test/testremoteconnection" localServer
```

[Protocol tests](../test/testremoteconnection.cpp) exercise all 17 actions, exact form and multipart inputs, rejected and lost responses, deadlines, redirects, stale tokens, partial batches, pending adds, duplicates and reconnection. [Desktop tests](../test/testlocalsession.cpp) cover read-only defaults, selected IDs, unsupported operations, cancellation, a switch during a write and independent local state for both resume storage modes.

### Linux verification record

- Desktop, assertion-enabled desktop and desktop without the inbound WebUI each passed 27 of 27 CTest entries. The headless build passed 24 of 24.
- On Ubuntu 26.04 x86-64 with Qt 6.10.2, the focused command run passed 21 Qt Test entries. The focused resume run passed four. All five stock server runs passed, including explicit server save paths containing spaces and a plus sign. The server observed stopped adds and the local upload file remained present.
- The x86-64 AppImage was checked with isolated Xvfb and headless Weston. Under X11 the desktop connected to stock nox 5.3.2, started and stopped a synthetic torrent, added a stopped magnet, opened the file upload dialog, displayed the context menu and cancelled the whole-session pause confirmation. The server continued running after the desktop exited. The Wayland smoke check covered startup and clean exit.
- A short offscreen scale run used 10,000 rows and 15 ordinary updates. Ordinary GUI work measured 1.98 ms at p95, first delivery and application took 270 ms and a 5,000-row burst took 224 ms across slices. These are single-run results. The extended M4 performance and soak runs were not repeated.

Linux tests do not qualify Windows, macOS, a real WAN, alternative libtorrent builds or installer packages. The [release qualification matrix](IMPLEMENTATION_PLAN.md#test-matrix-and-proposed-performance-gates) remains open.
