# M11 · Remote trackers, speed limits and queueing

Start on **Local** and [connect to a saved server](DAILY_USE.md#sign-in-once). Check the server name before enabling controls. Only [tested Web API versions](REMOTE_CONTROLS.md#supported-servers) allow these changes. The local engine keeps running.

## Limit selected torrents

Right-click 1–100 remote torrents. **Download limit** and **Upload limit** show the current per-torrent values. Choose a direction and enter a whole number of KiB/s. Use **Unlimited** or enter zero to clear the limit. **Apply limit** sets the same rate on each selected torrent. Two torrents set to 100 KiB/s can use 200 KiB/s between them, subject to server-wide limits.

- A common rate fills the editor. **Mixed** or a value that does not convert exactly to KiB/s requires a new choice. An unavailable rate disables its action.
- The [feed](../src/gui/remotetransferfeed.cpp) captures the rates and selected torrent identities. The [command worker](../src/desktop/commands.cpp) checks the snapshot and fetches `torrents/info` for exactly those hashes. A missing, repeated or changed value stops the entire operation. Changing the selection cancels the review.
- A single `torrents/setDownloadLimit` or `torrents/setUploadLimit` request carries the explicit hashes and the rate in bytes per second. A subsequent sync verifies each result. A partial batch lists unconfirmed IDs in **History**.

## Manage trackers

Select one torrent and open **Trackers → Manage trackers** or right-click inside the tracker table. **Add tracker** takes one HTTP, HTTPS or UDP URL. UDP requires an explicit port. Select one real tracker row to **Replace tracker** or **Remove tracker**. DHT, PeX and LSD are discovery methods and cannot be edited. The removal dialog defaults to Cancel.

Check the server, torrent, host and tier. The server may announce the torrent to a newly added tracker. Only add trackers you trust, especially for private torrents. Removing the last tracker can prevent peer discovery. Existing paths, queries and server messages are excluded from the editor and history. Enter a complete replacement URL. New input is masked unless you check **Show new URL**. URLs with user information, fragments, whitespace or a literal pipe are refused.

- The [detail reader](../src/desktop/details.cpp) shows hosts, status, counts and tier. The [tracker reader](../src/desktop/trackers.cpp) computes a revision from ordered URLs and tiers. Routine peer counts and status changes do not invalidate a review. The editor uses the revision and row index. It never needs the old URL.
- The [connection worker](../src/desktop/connection.cpp) checks the current torrent, incarnation, tab, selection generation and controls. It fetches `torrents/trackers` again, verifies the revision and resolves the original URL on that thread. Duplicate URLs, changed order or tiers, invalid data and stale reviews block submission. Edits are limited to 2,048 rows including discovery entries, 4,096 characters per URL and a 2 MiB preflight response. Unsupported lists remain viewable.
- Each change uses a single torrent hash and a form POST. The stock [controller](../src/webui/api/torrentscontroller.cpp) decodes removal URLs a second time after splitting the list. The client encodes the original URL accordingly. The edit parameter depends on the negotiated version.

| Server | API | Original URL field for `torrents/editTracker` |
| --- | --- | --- |
| 5.0.5 nox | 2.11.2 | `origUrl` |
| 5.1.4 nox | 2.11.4 | `origUrl` |
| 5.2.4 nox | 2.15.1 | `url` |
| 5.3.2 nox and desktop | 2.16.2 | `url` |

Keep **Trackers** visible until verification finishes. After the POST, a new sync and tracker read must show exactly the expected set of URLs for the same torrent. The server controls tier assignment. Closing the tab early can leave a change unconfirmed. There is no automatic replay. Another client can still change server state between the last check and the write. Inspect the server after any uncertain result.

## Server preferences

**Server preferences…** opens the selected server's [settings editor](../src/gui/remotemanagement.cpp). These settings can affect all its torrents. Only changed fields are sent.

| Tab | Fields | Units and behavior |
| --- | --- | --- |
| Speed | Normal and alternative download and upload limits | Whole KiB/s, zero for unlimited. The active mode stays unchanged. |
| Speed | Apply limits to µTP, transport overhead and LAN peers | Independent switches |
| Queueing | Enable queueing, maximum active downloads, uploads and total torrents | Counts from 0 to 99,999 or Unlimited. The API represents Unlimited with −1. Changing the queue can start or stop transfers. |
| Queueing | Exclude slow torrents, download and upload thresholds, inactivity timer | Whole KiB/s and seconds, up to 86,400 seconds |

The [allowlist](../src/desktop/management.cpp) accepts 15 fields. The four bandwidth caps use bytes per second on the wire. Slow-torrent thresholds use KiB/s. Rates are bounded at 2,097,151 KiB/s. JSON booleans and integers are checked separately. Missing, invalid and unrepresentable fields stay disabled. Sensitive or unrelated preferences never leave the worker. Before saving, the worker rereads the edited fields, checks the baseline, sends a minimal JSON patch to `app/setPreferences` and verifies the result with another read. On conflict, reopen and review the current values.

The [launch overrides](RELEASE_QUALIFICATION.md) still apply. Disabling either `details` or `management` blocks tracker edits. Disabling `preferences` blocks the server editor. Disabling `controls` blocks all remote writes. Quit previous previews before launching M11. M11 preserves the existing profile layout. Returning to M10 does not undo server changes.

## Verification

Run the [isolated Linux wrapper](LOCAL_REGRESSION.md#additional-network-isolation) with synthetic data and [disposable stock builds](REMOTE_SYNC.md#reproduction-on-linux). The stock tests modify settings and remove temporary torrents. Supply executable paths only.

```sh
out="$HOME/Code/qbitrelay-build"
stock="$HOME/Code/qbitrelay-research"
for name in desktop desktop-no-webui desktop-asserts nox; do
    cmake --build "$out/$name" --parallel 3
    run_qbitrelay_isolated env QBITRELAY_TEST_NOX="$out/nox/qbittorrent-nox" \
        ctest --test-dir "$out/$name/test" --output-on-failure --no-tests=error
done
b="$out/desktop"
run_qbitrelay_isolated "$b/test/testremoteconnection" commands management serverPaths
run_qbitrelay_isolated "$b/test/testremoteconnection" serverLimits trackerCommands trackerReview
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

- [Connection tests](../test/testremoteconnection.cpp) exercise exact forms, mixed rate baselines, malformed values, tracker identity changes, duplicate endpoints, revoked reviews and lost replies. A dropped tracker POST produced exactly one write. Stock tests use a stopped synthetic torrent and loopback tracker URLs.
- [Desktop tests](../test/testlocalsession.cpp) cover the rate editor, masked input, discovery rows, selection changes, cancellation, typed queue patches and isolation from local preferences.
- Repeated integration runs exposed a race in the M7 fixture. The server can report automatic management enabled while it is still moving data. The test now waits for the temporary payload to leave its old location and a subsequent sync to report the transfer outside the moving state. Production checks still refuse changes during a move.
- With Xvfb and Openbox, the packaged x86-64 AppImage added a loopback tracker and set a 64 KiB/s per-torrent download limit. The disposable stock 5.3.2 server saved both in its resume data and stored the requested maximum of six active downloads in its configuration. The [M10 selective upload](FILE_SELECTION.md#verification) and [isolated keychain tests](DAILY_USE.md#verification) also passed. Headless Weston covered Wayland startup and exit.
- A short sorted-list check with 10,000 rows and 15 ordinary updates measured 1.89 ms p95 GUI work, 268 ms for first delivery and application and 217 ms for a 5,000-row burst. These are single-run offscreen measurements.
- Stock nox 5.0.5, 5.1.4, 5.2.4 and 5.3.2 and desktop 5.3.2 passed. All five returned the 15 supported preferences, confirmed a multi-field patch, rejected the stale baseline in the client and retained the unedited values. Each passed tracker add, replacement and removal with an encoded slash in the URL, plus torrent rate changes and clearing a limit.
- On Ubuntu 26.04 with Qt 6.10.2, CTest passed 27/27 in each desktop build (standard, assertions enabled, and WebUI and QtKeychain disabled) and 24/24 headless. These results cover Linux only. Native Windows and macOS checks remain part of [release qualification](RELEASE_QUALIFICATION.md#release-decision).
