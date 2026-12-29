# Upstream qBittorrent analysis

Research snapshot taken 2026-12-29. Use [release-5.3.2 at 63f3794](https://github.com/qbittorrent/qBittorrent/tree/63f379494f2a95a49a977b235e5f48f06e883877) as the first integration base. It is a tagged release with a known build configuration and Web API 2.16.2. Compare periodically with [master at 5bb7661](https://github.com/qbittorrent/qBittorrent/tree/5bb766141be56ac2597f5457b99c6129b32514ee), identified as 5.4.0alpha1 in its [version header](https://github.com/qbittorrent/qBittorrent/blob/5bb766141be56ac2597f5457b99c6129b32514ee/src/base/version.h.in). All source paths below refer to 5.3.2 unless marked otherwise.

This document records M0, when the starter repository contained project documentation and artwork and the reference builds used separate checkouts. For the integrated source and current tests, see the [M1 regression record](LOCAL_REGRESSION.md). See also the [fork comparison](REMOTE_FORK_ANALYSIS.md), [design proposal](ARCHITECTURE.md) and [implementation gates](IMPLEMENTATION_PLAN.md).

## Build verification

Both **desktop and nox** built successfully from the same unmodified checkout, detached at `63f379494f2a95a49a977b235e5f48f06e883877`. Each used a separate build directory outside the source tree. No qBitRelay code is required to reproduce either build.

| Component | Configuration used |
| --- | --- |
| Host | Ubuntu 26.04.1 LTS, x86-64, 4 logical CPUs, 7.7 GiB RAM |
| Toolchain | GCC/G++ 15.2.0, CMake 4.2.3, Ninja 1.13.2, C++20 |
| Libraries | Qt 6.10.2, libtorrent-rasterbar 2.0.12, Boost 1.90.0, OpenSSL 3.5.5, zlib 1.3.1 |
| Options | Release with C++ `-O1 -DNDEBUG` to limit build cost. WebUI, plugins and stack traces enabled for both builds. GUI, D-Bus and tests enabled for desktop only. Performance qualification is still pending. |

### Reproduction on a fresh Ubuntu build host

Run in a dedicated directory. The explicit test subdirectory matters because [testing is enabled there](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/test/CMakeLists.txt). Check the number of tests in the output. Supply temporary profiles even for `--version` because [the application initializes settings before handling that flag](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/src/app/main.cpp#L194-L221).

```sh
sudo apt-get update
sudo apt-get install -y --no-install-recommends \
    git build-essential cmake ninja-build pkg-config libboost-dev \
    libtorrent-rasterbar-dev libssl-dev zlib1g-dev qt6-base-dev \
    qt6-base-private-dev qt6-svg-dev qt6-tools-dev qt6-l10n-tools
git clone --branch release-5.3.2 --single-branch https://github.com/qbittorrent/qBittorrent.git upstream
git -C upstream checkout --detach 63f379494f2a95a49a977b235e5f48f06e883877
cmake -S upstream -B build-5.3.2 -G Ninja \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_FLAGS_RELEASE="-O1 -DNDEBUG" \
    -DGUI=ON -DWEBUI=ON -DTESTING=ON
cmake --build build-5.3.2 --parallel 4
env -u DISPLAY QT_QPA_PLATFORM=offscreen build-5.3.2/qbittorrent --profile="$PWD/build-5.3.2/version-test" --version
env -u DISPLAY QT_QPA_PLATFORM=offscreen ctest --test-dir build-5.3.2/test --output-on-failure --no-tests=error
cmake -S upstream -B build-nox -G Ninja \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_FLAGS_RELEASE="-O1 -DNDEBUG" \
    -DGUI=OFF -DWEBUI=ON -DTESTING=OFF
cmake --build build-nox --parallel 4
build-nox/qbittorrent-nox --profile="$PWD/build-nox/version-test" --version
git -C upstream status --porcelain
```

The first configuration failed at generation because the include directory for `Qt6::CorePrivate` was absent. Installing the matching `qt6-base-private-dev` fixed it without source edits. [CheckPackages.cmake](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/cmake/Modules/CheckPackages.cmake#L42-L59) requests CorePrivate explicitly on Qt 6.10+. CMake warns about private Qt ABI compatibility. Match Qt development and runtime builds. [CMake generates version.h](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/CMakeLists.txt#L57-L67) in the source tree even with an external build directory. It is ignored by Git.

### Build and smoke results

**Passed on Linux.** Ninja completed 545/545 desktop steps and 305/305 nox steps. Both executables reported `qBittorrent v5.3.2`. CTest passed **23/23** upstream tests in the desktop build. The nox build had tests disabled. The upstream checkout had no tracked changes or non-ignored untracked files after verification.

I ran each executable as an unprivileged user in a separate Linux network namespace with only loopback, a temporary home, an empty profile and a throwaway WebUI credential. The desktop used Qt's offscreen platform. No external peers or servers were involved. The following sequence produced the same results on both targets.

| Probe on the disposable instance | Observed result |
| --- | --- |
| POST `auth/login` and read `app/version` and `app/webapiVersion` with the returned cookie | HTTP 204 with zero response bytes and a `QBT_SID_<port>` cookie. Protected reads returned `v5.3.2` and `2.16.2`. |
| GET `sync/maindata?rid=0` on the empty profile | `full_update`, `rid` and `server_state` only. The `torrents` key was absent. |
| Create a test category and tag, upload a synthetic single-file torrent with `stopped=true`, then request the next delta | Add returned HTTP 200 with success, failure and pending counts and added IDs. The delta contained the torrent, category and tag. |
| Remove only that torrent by ID with `deleteFiles=false`, remove the test tag and category, then request the next delta | Only `rid`, `torrents_removed`, `categories_removed` and `tags_removed` appeared. None of the corresponding upsert keys were present. |
| POST `auth/logout` and terminate each process | Logout returned 200. Both processes exited with status 0. Temporary profiles were removed. |

These are stock API smoke checks, independent of the CTest suite. Windows, macOS, interactive rendering, cross-version interoperability, long-running transfers, TLS through proxies and large-swarm performance remain unverified. Neither the reference fork nor development master was built.

## Where the application boundary is

| Target | Role and dependency direction |
| --- | --- |
| [`qbt_app`](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/src/app/CMakeLists.txt) | Owns process startup, command line, single-instance forwarding, platform hooks, shutdown and resources. Links `qbt_base` plus `qbt_gui` and `qbt_webui` according to independent flags. `GUI=OFF` produces `qbittorrent-nox`. |
| [`qbt_base`](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/src/base/CMakeLists.txt#L239-L309) | Local BitTorrent objects and persistence, network utilities, preferences, RSS, watching, search and optional plugins. Publicly links libtorrent and Qt Network. Making its session global remote would affect non-GUI services too. |
| [`qbt_gui`](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/src/gui/CMakeLists.txt) | Qt Widgets and SVG, Designer forms, models, delegates, dialogs and platform integration. [IGUIApplication](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/src/gui/interfaces/iguiapplication.h) and the existing application component pattern provide a place to pass desktop context. |
| [`qbt_webui`](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/src/webui/CMakeLists.txt) | Optional inbound HTTP server, controllers, UI assets and serialization. Read it as the wire contract. The outbound desktop client should work even with this target disabled. |

The [top-level requirements](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/CMakeLists.txt#L1-L32) give Qt 6.6, Boost 1.76, OpenSSL 3.0.2, zlib 1.2.11 and libtorrent 1.2.19 or 2.0.10 as minimums for their respective lines. [CommonConfig](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/cmake/Modules/CommonConfig.cmake) sets C++20 and strict Qt conversion and connection rules. A desktop-only component can use Qt Core and Network without requiring an embedded browser or another HTTP framework.

### Lifecycle and ownership

1. [main.cpp](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/src/app/main.cpp#L179-L326) constructs `Application`, handles early exits, instance forwarding and startup checks. [Application's constructor](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/src/app/application.cpp#L298-L363) initializes the profile, instance manager, `SettingsStorage` and `Preferences`, runs migrations and connects cleanup. A qBittorrent `Profile` owns a local configuration/data directory. A saved remote server must not replace it.
2. [Application::exec](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/src/app/application.cpp#L901-L1026) initializes networking and `BitTorrent::Session`. The `restored` callback wires completion notifications, creates the add manager and supporting services, starts RSS and folder watching, then creates the GUI and optional HTTP service. Initializing a second global session would invalidate the assumptions of that callback.
3. [Session::initInstance](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/src/base/bittorrent/sessionimpl.cpp#L423-L443) creates `SessionImpl`. [prepareStartup](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/src/base/bittorrent/sessionimpl.cpp#L1465-L1516) chooses legacy bencoded or SQLite resume storage and handles migration. [Startup completion](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/src/base/bittorrent/sessionimpl.cpp#L1765-L1805) resumes if appropriate, schedules updates and saves, and emits `restored`. Switching views must never restart this sequence.
4. [Application::cleanup](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/src/app/application.cpp#L1434-L1533) guards repeated shutdown, releases add dialogs before window cleanup, stops the WebUI, plugins, RSS and watcher, then frees the session and remaining services. Insert desktop backend shutdown before dependants disappear. Leave the local save sequence intact.

### How local state reaches a row

[SessionImpl](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/src/base/bittorrent/sessionimpl.cpp#L1807-L1880) owns `lt::session`. Its alert notifier posts `readAlerts` through a queued Qt invocation. Periodic [torrent updates](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/src/base/bittorrent/sessionimpl.cpp#L2493-L2505) and session stats enter the [alert drain](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/src/base/bittorrent/sessionimpl.cpp#L6075-L6150). [handleStateUpdateAlert](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/src/base/bittorrent/sessionimpl.cpp#L6735-L6756) resolves native handles, updates each [TorrentImpl](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/src/base/bittorrent/torrentimpl.h#L247-L334) and emits `torrentsUpdated` in batches. The implementation retains a native handle and cached `lt::torrent_status`. Some costly detail reads already use `QFuture`.

The abstract [Session](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/src/base/bittorrent/session.h), [Torrent](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/src/base/bittorrent/torrent.h) and [TorrentContentHandler](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/src/base/bittorrent/torrentcontenthandler.h) headers contain 319, 128 and 13 lines beginning with `virtual` respectively. These are counts of declarations, not distinct Web API capabilities. They include local paths, cache control, queueing, engine tuning, native metadata and immediate getters. Implementing every method remotely would force guesses or stubs.

Two invariants matter when adapting these signals.

- [removeTorrent](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/src/base/bittorrent/sessionimpl.cpp#L2651-L2670) takes the entry out of the map **before** emitting `torrentAboutToBeRemoved`. Capture the ID from the live argument synchronously. A later lookup may already fail.
- [handleTorrentInfoHashChanged](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/src/base/bittorrent/sessionimpl.cpp#L5720-L5735) can rekey a hybrid torrent. [SyncController](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/src/webui/api/synccontroller.cpp#L1036-L1050) handles the previous and current IDs. Preserve the API map key and store full v1/v2 hashes separately. Do not equate a displayed hash with a stable row identity.

## GUI dependency inventory

A literal `git grep -F 'BitTorrent::Session::instance()' -- 'src/gui/*.cpp'` finds **108 matching lines in 27 files**. This is a lower bound. It misses unqualified calls, injected pointers, signals and indirect use through application services. In particular, `TransferListModel` uses unqualified `Session::instance()`.

| Integration point | Local dependency | Treatment |
| --- | --- | --- |
| [TransferListModel](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/src/gui/transferlistmodel.cpp#L128-L142) and [storage](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/src/gui/transferlistmodel.h#L50-L161) | Multi-column `QAbstractListModel` seeded from `torrents()`. Boost.MultiIndex stores raw `Torrent *` by position and handle. Listens for loaded, updated, removal and state signals. [setData](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/src/gui/transferlistmodel.cpp#L616-L659) mutates name/category. [Bulk refresh](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/src/gui/transferlistmodel.cpp#L695-L722) switches to a whole-table notification above half the rows. | First extract row values and formatting, keeping column numbers and roles. Route edits through commands. Replace pointer identity incrementally. |
| [Sort proxy](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/src/gui/transferlistsortmodel.cpp#L297-L330), [delegate](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/src/gui/transferlistdelegate.cpp#L65-L94) and [TorrentFilter](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/src/base/torrentfilter.cpp#L148-L246) | Sorting uses typed roles and secondary order. Progress painting consumes a typed state and progress. Filtering still calls `torrentHandle()` and pointer predicates. | Compare value-based predicates to local results, including sentinel ordering, regex, category hierarchy and tracker membership. Preserve the existing WebUI caller of the base filter. |
| [MainWindow](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/src/gui/mainwindow.cpp#L203-L343), [TransferListWidget](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/src/gui/transferlistwidget.cpp#L319-L501) and [StatusBar](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/src/gui/statusbar.cpp#L170-L276) | Direct actions, session-wide pause, queueing, limits, transfer stats, DHT and disk space. Delete callbacks can read the selection again on acceptance. | Route actions and stats together. Freeze remote targets before showing a dialog. Keep [exit and suspend decisions](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/src/gui/mainwindow.cpp#L1868-L1888) local. |
| [Category](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/src/gui/transferlistfilters/categoryfiltermodel.cpp#L186-L199), [tag](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/src/gui/transferlistfilters/tagfiltermodel.cpp#L78-L101), status and [tracker filters](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/src/gui/transferlistfilters/trackersfilterwidget.cpp#L172-L205) | Each maintains membership or counts from session and per-torrent events. Updating just the list would leave counts and menus pointing at local data. | Apply old/new row contributions and collection changes together. Disable unsupported predicates and never fetch remote tracker favicons automatically. |
| [PropertiesWidget](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/src/gui/properties/propertieswidget.cpp#L305-L339), peers, trackers, pieces and [content](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/src/gui/torrentcontentwidget.cpp#L484-L536) | Selection passes a live torrent to child widgets and a content handler. [Async reads](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/src/gui/properties/propertieswidget.cpp#L467-L484) already check a guarded selection. File actions construct paths for the client OS. | Introduce selection-scoped reads. Separate remote display paths, priorities and file IDs from local open, preview and reveal. |
| [GUIAddTorrentManager](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/src/gui/guiaddtorrentmanager.cpp#L95-L145), [AddNewTorrentDialog](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/src/gui/addnewtorrentdialog.cpp#L808-L835) and add parameters | Local URLs may download on the desktop. Native `lt::add_torrent_params` and libtorrent file indexes determine priority mapping. | Keep the local path intact. Extract shared inputs, label the target and use remote metadata or explicit upload semantics. |
| [Options](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/src/gui/optionsdialog.cpp), [advanced settings](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/src/gui/advancedsettings.h#L31-L112), stats and creator | Local settings, engine options and WebUI hosting share forms. Compile-time libtorrent features and operating system guards reflect this machine. | Keep local forms authoritative. Expose a separately scoped allowlist for remote preferences, based on the server. |
| [Watched folders](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/src/base/torrentfileswatcher.cpp#L309-L313), [RSS](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/src/base/rss/rss_autodownloader.cpp#L144-L164), [application hooks](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/src/app/application.cpp#L778-L876), search, desktop notifications and the inbound API | Several run without the transfer view. Some resolve the singleton at event time. Completion can launch programs, send mail or shut down the machine. | Never redirect these services through the selected remote. Keep local-only controls explicitly local or unavailable in a remote view. |

## Server evidence and upgrade risks

The [official API guide](https://github.com/qbittorrent/qBittorrent/wiki/WebUI-API-%28qBittorrent-5.0%29) is a starting point. Use tagged code and real response fixtures to resolve differences.

- [WebApplication](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/src/webui/webapplication.cpp#L682-L780) validates request origin and host, handles cookies and bearer authentication, and dispatches to per-session controllers. An unauthenticated protected call [can return 403](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/src/webui/webapplication.cpp#L321-L339). A host or CSRF issue can return 401. Authentication errors need context.
- [maindataAction](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/src/webui/api/synccontroller.cpp#L488-L547) tracks last sent and accepted response IDs. It can resend accumulated changes, reset to a full snapshot, and wrap IDs at 1,000,000. [Serialization](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/src/webui/api/synccontroller.cpp#L705-L803) sends sparse fields, independent removal arrays and replacement membership lists per tracker. An empty full snapshot can omit entire collections.
- [Bulk action dispatch](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/src/webui/api/torrentscontroller.cpp#L175-L195) accepts `all` and skips unknown IDs. [Delete](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/src/webui/api/torrentscontroller.cpp#L1694-L1707) takes a separate content flag. [Set location](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/src/webui/api/torrentscontroller.cpp#L1761-L1786) can create directories and disable automatic management. A successful response alone cannot confirm each effect.
- [Master's CMake file](https://github.com/qbittorrent/qBittorrent/blob/5bb766141be56ac2597f5457b99c6129b32514ee/CMakeLists.txt#L9-L17) raises the Qt minimum to 6.10. [API 2.17.0 changes](https://github.com/qbittorrent/qBittorrent/blob/5bb766141be56ac2597f5457b99c6129b32514ee/WebAPI_Changelog.md#L3-L36) include omitted sensitive preference fields and a new required share-limit parameter. Master also moves login processing into [WebApplication](https://github.com/qbittorrent/qBittorrent/blob/5bb766141be56ac2597f5457b99c6129b32514ee/src/webui/webapplication.cpp#L470-L507). Track both protocol and native UI drift independently.

## Source and distribution responsibilities

[Upstream COPYING](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/COPYING) identifies GPL-2.0-or-later source, GPL-3.0-or-later binary distribution because of included assets, and an OpenSSL exception. Preserve [AUTHORS](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/AUTHORS), both GPL texts, file headers, exceptions and third-party notices when bringing in history. Review added assets and dependencies individually. Prepare corresponding source and build instructions for distributed binaries under the [applicable GPL terms](https://www.gnu.org/licenses/gpl-3.0.en.html). No binary publication or name change is part of this phase.
