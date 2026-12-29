# M4 remote synchronization

qBitRelay can authenticate to a stock qBittorrent server and maintain an in-memory copy of its transfer list through `GET api/v2/sync/maindata`. [M3](REMOTE_CONNECTIONS.md) owns the profile, login, cookies and version checks. M4 adds an opt-in stream of validated changes. Only tests start the stream. The shipping desktop still opens the local session and makes no remote requests on startup.

## Consumer contract

1. Subscribe to [Connection](../src/desktop/connection.h) on the GUI thread before calling `open`. When the selected connection reports `Negotiated`, call `startSync()` once. A reconnect resumes synchronization automatically after repeating the protected probes.
2. Expect `Synchronizing` until a consumer accepts a full snapshot. Treat `mainDataReceived(token, update)` as one transaction. Each supplied row and category includes retained fields. Server state is complete for the current snapshot. Tracker entries replace membership sets. Removed IDs and tag changes are independent of upserts.
3. For a full update, build a replacement binding from empty collections. For a delta, retire removed rows and their pending selections, then update the retained rows and counts. Create categories and tags before assigning them to rows. Drop registry entries after clearing memberships. Keep server paths as opaque strings.
4. Call `acknowledge(token, true)` only after the entire update is applied. An asynchronous consumer should retain the implicitly shared update, schedule expensive GUI work across event-loop turns and recheck the binding before each step. On rejection use `acknowledge(token, false)` and discard any provisional view. A single consumer owns acknowledgement. Withholding it stops polling, including manual refreshes.
5. The first successful commit reports `Ready`. An established view must show stale status during recovery. Never redirect actions to a different target. Switching, forgetting or closing invalidates the generation immediately. At shutdown wait asynchronously for `drained`.

The token includes the profile UUID, connection generation, transport attempt and a monotonically increasing request sequence. Keep it with the originating connection. The API map key plus the row's incarnation identifies a torrent within that binding. Preserve the command key independently of both optional info hashes. A full replacement or removal and re-add starts a new incarnation. Ignore a late acknowledgement even if the server issued the same cursor again.

## Protocol and limits

[MainData](../src/desktop/maindata.cpp) runs on the [connection worker](../src/desktop/connection.cpp). It stages only changed entries and validates the whole frame before publishing. Committed state stays intact while the consumer applies an update. A successful acknowledgement moves a full replacement into place or merges the staged changes and commits the cursor. Ordinary updates avoid copying the complete table.

- Start with `rid=0`. Send the exact committed positive integer on the next request. The [stock controller](../src/webui/api/synccontroller.cpp) can wrap from 1,000,000 to 1. A cursor-only delta is valid. The worker never guesses a successor or orders replies by cursor.
- A full frame can omit any empty collection. Sparse fields preserve prior values on deltas. Explicit null clears the typed value and records the key in `nullFields`. Empty strings, zero, false and negative sentinels keep their meanings. Counters and epoch seconds use signed 64-bit integers. Unknown fields are ignored and unfamiliar state strings survive.
- Validate a 40-character lowercase hexadecimal torrent ID and require a name and a state for a new row. Validate optional v1 and v2 hashes separately. Reject conflicting updates and removals, invalid types, unusable new rows and tracker references to absent torrents. Prune old tracker memberships on torrent-only removals.
- The worker permits one main read through network, parse and acknowledgement. It uses the same cookie jar, TLS and redirect policy as the probes. The foreground interval defaults to 1,500 ms and clamps the server hint to 500–5,000 ms. `setBackground(true)` uses ten seconds. `refresh()` can bring forward a scheduled poll.
- The decoded body limit is 128 MiB. The store permits 100,000 entries per collection, one million tracker memberships, up to 8,192 UTF-16 code units per text field and a combined 64 × 1,024 × 1,024 UTF-16 code units for retained collection text. These are input limits. The JSON parser, Qt containers, queued update, view and temporary replacement require additional memory.
- A malformed update or rejected delivery triggers one clean snapshot at `rid=0`. A second invalid frame stops the stream. For transient network failures the M3 retry policy applies. A fresh transport obtains a private cookie jar and starts at zero. Neither successful probes nor a rejected update resets the recovery budget. A repeated authentication rejection stops. Failure events expose sanitized reasons.

## Verification

The [state tests](../test/testmaindata.cpp) replay the observed [stock response shapes](UPSTREAM_ANALYSIS.md#build-and-smoke-results) with synthetic data. They check empty replacement, independent removals, rekeys, explicit null, unknown fields, wraparound, integer values above 2^53 and atomic rejection. A generator seeded with `0x4D34` compares all collections and server fields to an independently maintained full state after each of 500 commits.

The [connection tests](../test/testremoteconnection.cpp) cover acknowledgement backpressure, stale tokens, partial responses, reconnects, expired sessions, bounded retries, a delayed response across a switch and 100 alternating profile opens with identical torrent IDs. A Linux-only integration case launches an isolated server with a stopped, private, single-file torrent and category, authenticates, checks the first full response and a subsequent delta, then drains the connection and terminates the child. Credentials and payloads stay inside the disposable fixture.

| Stock Linux server | Web API | Authenticated snapshot and delta |
| --- | --- | --- |
| qbittorrent-nox 5.0.5 | 2.11.2 | Passed |
| qbittorrent-nox 5.1.4 | 2.11.4 | Passed |
| qbittorrent-nox 5.2.4 | 2.15.1 | Passed |
| qbittorrent-nox 5.3.2 | 2.16.2 | Passed |
| qBittorrent desktop 5.3.2 with WebUI | 2.16.2 | Passed |

All stock servers came from upstream release tags. For 5.0.5, Qt 6.10 needed an external CMake project include containing `find_package(Qt6 REQUIRED COMPONENTS Core CorePrivate)`. The server source stayed unchanged. Earlier servers use the `Preferences/WebUI` group. The fixture writes loopback-only settings to both layouts.

### Reproduction on Linux

Reuse the [M1 configurations](LOCAL_REGRESSION.md#linux-reproduction), [assertion configuration](LOCAL_TRANSFERS.md#local-build-record) and [isolation function](LOCAL_REGRESSION.md#additional-network-isolation). Run the following in the same shell from the source root. Keep the optional long runs outside the short CTest timeouts.

```sh
set -eu
out="$HOME/Code/qbitrelay-build"
for name in nox desktop desktop-no-webui desktop-asserts; do
    b="$out/$name"
    cmake --build "$b" --parallel 2
    run_qbitrelay_isolated env QBITRELAY_TEST_NOX="$out/nox/qbittorrent-nox" \
        ctest --test-dir "$b/test" --output-on-failure --no-tests=error
done
b="$out/desktop-asserts"
run_qbitrelay_isolated env QBITRELAY_TEST_NOX="$out/nox/qbittorrent-nox" \
    ctest --test-dir "$b/test" -L '^remote-(connection|sync)$' \
    --repeat until-fail:5 --output-on-failure --no-tests=error

for version in 5.0.5 5.1.4 5.2.4; do
    run_qbitrelay_isolated env QBITRELAY_TEST_NOX="$out/nox-$version/qbittorrent-nox" \
        "$b/test/testremoteconnection" localServer
done
stock="$HOME/Code/qbitrelay-research"
run_qbitrelay_isolated env QBITRELAY_TEST_NOX="$stock/build-nox/qbittorrent-nox" \
    "$b/test/testremoteconnection" localServer
run_qbitrelay_isolated env QBITRELAY_TEST_DESKTOP="$stock/build-5.3.2/qbittorrent" \
    "$b/test/testremoteconnection" localServer

run_qbitrelay_isolated env QTEST_FUNCTION_TIMEOUT=1900000 QBITRELAY_SOAK_SECONDS=1800 \
    /usr/bin/time -v "$b/test/testremoteconnection" syncRecoveryCycles
for scenario in '10000 0' '10000 250' '50000 0'; do
    set -- $scenario
    run_qbitrelay_isolated env QTEST_FUNCTION_TIMEOUT=990000 QBITRELAY_SCALE_ROWS="$1" \
        QBITRELAY_SCALE_STEPS=600 QBITRELAY_SCALE_DELAY="$2" \
        /usr/bin/time -v "$b/test/testsyncscale"
done
```

### Linux results

The final code and tests at `dc9e7a823` ran on Ubuntu 26.04.1 x86-64, Intel Xeon E3-1220 v5, four logical CPUs and 7.7 GiB RAM. GCC 15.2, Qt 6.10.2 and libtorrent 2.0.12 match the M1 host. The remote suites passed five successive runs in the assertion build.

| Linux configuration | Passed CTest entries |
| --- | --- |
| Desktop with WebUI | 27/27 |
| Desktop with assertions and warnings as errors | 27/27 |
| Desktop without WebUI | 27/27 |
| Headless with WebUI | 24/24 |

The [state tests](../test/testmaindata.cpp) also passed with AddressSanitizer, leak detection and UndefinedBehaviorSanitizer. A separate local capacity probe committed 16 frames of 512 distinct 8,192-character tags each. The next tag exceeded the aggregate limit, left the cursor intact and could be added after a removal.

Valgrind 3.26.0 found zero definitely, indirectly or possibly lost bytes in the switching and recovery cases. With the default event dispatcher, descriptor tracking reported one open GLib `eventfd` from `g_main_context_default`. A control run of `testmaindata snapshotAndDeltas` without networking showed the same descriptor. With `QT_NO_GLIB=1`, Valgrind reported zero errors and only the three inherited descriptors. No client or test server socket remained open.

```sh
san="$out/m4-sanitize"
cmake -S . -B "$san" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_CXX_FLAGS_RELEASE="-O1 -g1 -DNDEBUG -fsanitize=address,undefined -fno-omit-frame-pointer" \
    -DGUI=ON -DWEBUI=OFF -DTESTING=ON
cmake --build "$san" --target testmaindata --parallel 1
run_qbitrelay_isolated env ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=halt_on_error=1 \
    "$san/test/testmaindata"
run_qbitrelay_isolated env QT_NO_GLIB=1 QTEST_FUNCTION_TIMEOUT=180000 \
    valgrind --leak-check=full --show-leak-kinds=definite --errors-for-leak-kinds=definite \
    --error-exitcode=42 --track-fds=yes "$b/test/testremoteconnection" syncSwitching syncRecoveryCycles
```

A separate diagnostic build counted construction and destruction in the worker during `syncSwitching` and `syncRecoveryCycles`. It created 318 replies, 104 network managers and two workers across both tests. Peak live counts were two replies, two managers and one worker. Qt can retain a finished reply or retired manager until deferred deletion runs. All three live counts returned to zero after shutdown. The worker allows only one active main request. Each native scale run also asserted destruction of the previous model on full replacement.

### Local idle comparison

M1 (`f57736b1d`) and M4 used the same desktop Release configuration with WebUI compiled in, `-O1 -DNDEBUG` and Qt offscreen. Each launched with an isolated home, WebUI disabled and only loopback available. The populated run supplied 1,000 private one-piece torrents with unique names using the [local fixture format](../test/testlocalsession.cpp) and `--skip-dialog=true --add-stopped=true`. Wait for 1,000 resume records, warm up for ten seconds and sample Linux `/proc` once per second for 30 seconds.

| Stopped local torrents | M1 median RSS | M4 median RSS | M1 CPU | M4 CPU |
| --- | --- | --- | --- | --- |
| 0 | 65.32 MiB | 65.56 MiB | 0.033% | 0.067% |
| 1,000 | 91.42 MiB | 91.75 MiB | 0.067% | 0.067% |

CPU is process time divided by wall time on one core. Each sample covers a single launch. At this duration a single scheduler tick changes the reported value by about 0.033 percentage points. The small differences do not establish a regression or an improvement.

### Scale and responsiveness

The [scale fixture](../test/testsyncscale.cpp) shows the native transfer widget using Qt's offscreen platform, filters to half the rows by category and sorts by download speed. A test feed projects the columns under test. The loopback server uses deterministic IDs, an offset of 101 per tick and a stride of 317. The test applies 100 changed rows per second for 600 ticks, a 5,000-row burst, 100 scattered removals and a full replacement.

The worker sends a single shared update to the GUI per accepted frame. A pilot exposed repeated index repairs on scattered removals. [TransferFeed](../src/gui/transferfeed.cpp) now groups a batch at the end in stable order, remaps persistent indexes and removes one range. The existing single-removal path stays in place. [Model tests](../test/testlocalsession.cpp) cover source and proxy selection, stable targets, invalidation of deleted rows and the absence of resets.

The first-list timer starts immediately before the loopback server writes the complete response. It includes local transfer, parsing, delivery, filter and sort, and a viewport repaint. Parse time comes from a separate replay of the exact fixture in the test process. GUI time includes value projection and synchronous model and proxy updates. A zero-delay event posted before each batch measures queued event delay. This approximates responsiveness on the offscreen backend and excludes physical input and display latency.

| Rows | Added delay | First list | Full parse | p95 patch parse | p95 GUI | p95 event delay | Resort |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 10,000 | 0 ms | 203 ms | 95 ms | 1.17 ms | 1.24 ms | 2.13 ms | 2.20 ms |
| 10,000 | 250 ms | 447 ms | 100 ms | 4.47 ms | 1.20 ms | 1.62 ms | 2.46 ms |
| 50,000 | 0 ms | 1,034 ms | 488 ms | 0.45 ms | 9.06 ms | 9.46 ms | 17.63 ms |

The 10,000-row runs met the [proposed budgets](IMPLEMENTATION_PLAN.md#test-matrix-and-proposed-performance-gates) for first list (2,000 ms), p95 ordinary GUI work (16 ms) and queued event delay (50 ms). Large operations can still stall the GUI, especially full replacement at 50,000 rows.

| Rows | Added delay | Burst GUI | Remove 100 | Replace GUI | Steady RSS | Peak RSS | CPU |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 10,000 | 0 ms | 24.5 ms | 13.5 ms | 54.3 ms | 117.5 MiB | 140.9 MiB | 3% |
| 10,000 | 250 ms | 26.2 ms | 16.4 ms | 58.0 ms | 116.6 MiB | 135.9 MiB | 3% |
| 50,000 | 0 ms | 38.7 ms | 85.2 ms | 311.3 ms | 355.9 MiB | 461.6 MiB | 4% |

These measurements include the fixture server, generated frames, replay and native table in one process. Steady RSS is the median of 32 samples at 15-second intervals between minutes one and nine. Peak RSS and CPU are from `/usr/bin/time -v`. The three runs overlapped on a shared build host, with compilation active during part of the test. Treat the results as regression baselines. The slow scenario adds fixed response latency and compensates with a shorter server refresh hint. It does not simulate bandwidth limits or packet loss.

Each run made exactly 606 requests, including two version probes, one full read, 600 ordinary polls, a burst, a removal and a replacement. No per-torrent requests or model resets occurred. Full replacement creates a new binding. The fixture checks the surviving row count, sort order and retirement of the previous model.

### Recovery endurance

The 30-minute loopback run completed 1,737 recovery cycles in 1,800.07 seconds. After each accepted snapshot the fixture returned HTTP 503 on the next poll. It checked the last acknowledged cursor, a new login and probes, a fresh request at `rid=0` and successful delivery. The test process used 17.73 CPU seconds. All 120 samples showed four threads, with RSS below 30 MiB throughout and a 4 KiB increase between the first and last samples of the final five minutes. Shutdown drained the worker and cleared the fixture sockets.

This endurance run started before the final aggregate text limit, per-row tag conversion and failed-status capability cleanup. The recovery loop itself stayed unchanged. The final build repeated the short recovery, switching, parsing and scale tests.

### Next integration

M5 should prepare a read-only binding offscreen, commit the visible switch after the first validated snapshot and retain the current local target on candidate failure. Split expensive work across GUI turns with cancellation checks. Keep commands, local file actions, remote detail reads and preference writes disabled until their own gates pass. Windows, macOS, interactive input, a real WAN and TLS-terminating reverse proxies remain outside this Linux verification.
