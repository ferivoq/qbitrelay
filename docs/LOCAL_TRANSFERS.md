# M2 · Native transfer list and command routing

The desktop still starts one local engine. The current [main window](../src/gui/mainwindow.cpp) constructs a [local feed](../src/gui/localtransferfeed.cpp) from the restored session and passes it to the existing list. The only other implementation lives in [Qt Test](../test/testlocalsession.cpp). There is no target selector, remote connection, new setting or additional dependency.

## Reading the list

- The application continues to own the BitTorrent session. The main window owns the local feed. An injected feed must outlive the list and its filters. The feed, source model, proxy and widgets run on the GUI thread.
- [TransferRow](../src/gui/transferfeed.h) contains values for 38 columns. The feed keeps one ordered list and a hash index by torrent ID. Identity is independent of the two display hashes. The local adapter provides both stored and display path strings. The model never opens or resolves those paths.
- The adapter subscribes before seeding from the restored session. Loaded torrents enter in batches. Periodic status updates only refresh known IDs. Metadata, state, tracker, path, tag and category changes can also refresh a row immediately. Removal consumes the ID before the engine object expires. A correlated hash change replaces the row at its current source index.
- [TransferListModel](../src/gui/transferlistmodel.cpp) brackets inserts and removals with Qt model notifications. Consecutive changed rows share a data notification. Existing formatters, sort keys, theme colors and delegates remain in the GUI. A reference into the row array is valid only for a synchronous read. Capture a target before entering a dialog or event loop.
- The [proxy](../src/gui/transferlistsortmodel.cpp) and [sidebar](../src/gui/transferlistfilterswidget.cpp) consume the same filter values. The shared [filter](../src/base/torrentfilter.cpp) retains its live-object entry point for existing callers. Both paths use the same status definitions and tracker matching rules. The feed maintains status and announce counts. Category and tag models count memberships in one pass on startup and update from deltas. Tracker counts use distinct hosts per torrent. Empty categories and tags come from the feed's registry.
- A feed must publish a new category and its ancestors or a new tag before assigning it to rows. Clear memberships before removing the registry entry. The local adapter forwards the existing session signals. A future sync adapter must order its own batches accordingly.

The classes are part of the existing GUI target. The filter value type in the base library has no dependency on the desktop. The headless binary keeps its existing lifecycle, inbound WebUI and engine. This first adapter reuses upstream IDs, status enums and tracker values. A remote decoder will need to handle missing fields, unknown enum values and server-specific IDs before exposing any remote row.

## Command identity and safety

A [target](../src/gui/transferfeed.h) carries the feed's unique binding, a torrent ID and a monotonically allocated incarnation. A remove and re-add or explicit rekey invalidates older targets. An ordinary update preserves them. Filtering or sorting changes the visible positions only.

[Dispatch](../src/gui/transferfeed.cpp) checks capability and rejects empty, duplicate, foreign or stale target lists before invoking the implementation. The local adapter resolves current objects through its borrowed session and preserves grouped queue operations. The return value describes local dispatch. Engine signals establish the eventual state. Commands are synchronous local calls. Future network commands need per-target asynchronous results and cancellation rules from the [architecture](ARCHITECTURE.md).

## Action inventory

The [list widget](../src/gui/transferlistwidget.cpp) maps proxy rows to source targets before invoking commands. The [main window](../src/gui/mainwindow.cpp) still supplies application menus, toolbar, shortcuts and tray integration.

| Entry point | Routing in M2 |
| --- | --- |
| Start, force start and stop from the toolbar, menu, context menu or shortcuts | Dispatch selected targets. Sidebar actions snapshot all visible targets. The original Start and Stop shortcuts and Ctrl+M for force start are preserved. |
| Queue up, down, top and bottom, including Ctrl with plus or minus and the Shift variants | Check the active tab and queue capability. Pass one ordered ID list to the existing session method. |
| Recheck, including Ctrl+R, and reannounce | Capture targets before recheck confirmation. Local reannounce retains both tracker and DHT calls. |
| F2, rename dialog, name or category model edits, assign category, add or remove tags, clear tags | Dispatch IDs with the edited value. Multi-row operations retain their original targets even if the proxy immediately filters out edited rows. Creating or modifying the registry itself remains local. |
| Delete, permanent delete, and sidebar or context-menu removal | Only local feeds expose removal. Respect local confirmation settings. Snapshot targets before the dialog and check content paths again before deleting files. A filter change cannot extend the operation. Server deletion remains unavailable. |
| Double click, Return or Enter | Use the configured action for finished or unfinished rows. Toggle start or stop by target. Preview, open destination and options require a local object. |
| File and URL drops, open, add from URL, create torrent | The transfer widget accepts drops only for the local feed. Application add paths continue to use the local add manager. |
| Selection, properties, content management, options and tracker editing | Resolve a local object for the existing detail widgets. A feed without local objects supplies no live detail handle. Tracker replacement resolves captured targets again on acceptance. Registry and remove-tracker actions are local. |
| Change location, automatic management, super seeding, sequential mode, first and last piece priority | Local operations only. Location and automatic management keep the original targets across dialogs. |
| Open folder, preview, export and copy name, path, magnet, hashes, ID or comment | Keep local path handling, clipboard, dialogs and export behavior behind the local bridge. Export resolves frozen targets after the folder picker closes. |
| Status, tag, category, tracker and announce filters, search, sort and column menus | Read the feed, proxy and local presentation preferences. Nonlocal feeds cannot initiate tracker favicon downloads. Context menus that depend on local objects are gated. |
| Pause or resume session, including tray and Ctrl+Shift+P or S | The shared actions reach local-only list slots. Tray visibility, speed limits, add actions and quit remain application operations. |

The full window remains local. Before enabling target selection, audit the remaining application-wide controls, property tabs, drop handlers outside the list and tray state. An unsupported or unconfirmed remote operation must stay disabled. Remote paths must never reach shell, preview, export or local filesystem helpers.

## Verification

Use the [baseline build and isolation wrapper](LOCAL_REGRESSION.md#additional-network-isolation). The source and proxy now run under `QAbstractItemModelTester` during both fake and local changes. The M2 suite kept the same 24 CTest entries.

| Scenario | Assertions |
| --- | --- |
| Fake feed without a BitTorrent session | Construct the native transfer list and sidebar. Check nested categories, tags, trackerless and distinct-host counts, status changes, filtered and selected commands, disabled capabilities, inline rename and local-only guards. |
| Identity and batch handling | Exercise identical IDs in different feeds, rekeys, remove and re-add, stale mixed batches, duplicate IDs, persistent indexes and no model resets. A 5,000-row feed test checks one insertion batch, sparse change ranges and a dense update. Frame-time measurements are separate. |
| Restored local session | Compare types and values of all 38 underlying roles with the live getters. Check alternate sort values, representative display strings, detail selection, category and tag edits, and start and stop signals. Change the filter during the real removal dialog and check that only the original row disappears and its content survives restart. |
| Linux application services | A temporary watched folder supplies a private torrent. A Qt loopback server supplies a ten-byte web seed, an RSS article and a second torrent. A temporary RSS rule must add the second torrent. Completion runs only a marker command inside the disposable profile. Verify the bytes, marker, completion log and clean process restart with both stores. |

The offline HTTP fixture exists only in the Linux test process. It never uses the qBittorrent Web API. M2 added no production network client. [M3](REMOTE_CONNECTIONS.md) adds a separate outbound client. Native interactive desktop and tray checks, other operating systems and performance measurements remain separate verification work.

## Local build record

On 2026-12-29, source revision `8efa74893` built on Ubuntu 26.04.1 x86-64 using the M1 toolchain. The desktop with WebUI, the same desktop with assertions and warnings as errors, the desktop without WebUI and the headless build each passed all 24 CTest entries. Each also passed five consecutive runs of the local-session suite.

After the Finder guard in `74ef52cf9`, all four configurations passed the full 24-test suite again. All binaries reported qBittorrent v5.3.2. These checks cover Linux only. Windows and macOS builds of this revision remain unverified.

The desktop ran offscreen with isolated profiles and only the loopback interface available. The offscreen plugin emitted a size hint warning when the removal dialog opened. Neither model tester reported a failure.

Use the three [baseline configurations](LOCAL_REGRESSION.md#linux-reproduction) and the additional assertion build below. The initial desktop build used two parallel jobs. The final incremental builds used three. These commands reuse the isolation function defined in the [network isolation instructions](LOCAL_REGRESSION.md#additional-network-isolation).

```sh
out="$HOME/Code/qbitrelay-build"
cmake -S . -B "$out/desktop-asserts" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_CXX_FLAGS_RELEASE="-O1 -DNDEBUG -DQT_FORCE_ASSERTS -Werror -D_GLIBCXX_ASSERTIONS -D_FORTIFY_SOURCE=3" \
    -DGUI=ON -DWEBUI=ON -DTESTING=ON
for name in desktop desktop-asserts desktop-no-webui nox; do
    b="$out/$name"
    cmake --build "$b" --parallel 3
    run_qbitrelay_isolated ctest --test-dir "$b/test" --output-on-failure --no-tests=error
    run_qbitrelay_isolated ctest --test-dir "$b/test" -L '^local-session$' \
        --repeat until-fail:5 --output-on-failure --no-tests=error
    bin=qbittorrent
    if test "$name" = nox; then bin=qbittorrent-nox; fi
    run_qbitrelay_isolated sh -ec 'exec "$1" --profile="$HOME" --version' sh "$b/$bin"
done
```
