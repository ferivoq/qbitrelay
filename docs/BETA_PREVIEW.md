# qBitRelay M24 beta preview

**Linux x86-64 preview M24.** The server add review keeps the destination folder visible below the options. The session bar shows the last update of a stale list. Use **History** to check an uncertain result. [Search, inspect and copy](#find-and-inspect-torrents) also work in read-only mode.

M19.2 includes the M19.1 fix for content renames. Ubuntu CI with Qt 6.6.3 caught temporary string references in the first M19 source. The client now owns the generated paths and request URL before using them.

Quit the previous preview before starting this one. The AppImage uses the same `$XDG_DATA_HOME/qbitrelay-m5` profile as earlier previews. The default is `~/.local/share/qbitrelay-m5`. Installed builds and explicit custom profiles keep their [existing layout](REMOTE_DESKTOP.md#desktop-identity-and-profiles). Keep a backup of a closed profile before testing upgrades.

## Daily use

1. Start on **Local**. Choose a saved server, or use **Add server…**. [Sign in and enable controls](DAILY_USE.md#sign-in-once) for an account you want to manage. Saved control consent applies to explicit connections. A recovery that revokes controls needs fresh consent.
2. Open one or more torrent files from the file manager and check **Add to**. Local opens the original review. Choosing a server loads its settings. Submitting to a server shares the torrent metadata or original magnet, including private tracker links. The original files stay on this computer.
3. For an individual upload, review the [files and priorities](FILE_SELECTION.md). For several sources, choose the items to send and shared settings in the [batch review](BATCH_ADDS.md). **Start torrent** defaults to off. Custom file selections always start stopped.
4. Use the gear for [server preferences](SERVER_PREFERENCES.md). Right-click transfers for management actions. **F2** changes a display name in the list. In **Files** it [renames server content](CONTENT_MANAGEMENT.md). Review the affected files before confirming.
5. Press **F5** for a fresh poll while connected, or to reconnect after automatic retries finish. Check **History** after a lost response. Verify the current state before repeating an operation.

## Find and inspect torrents

1. Press **Ctrl+F** (**Command+F** on macOS) in the server list. **Filter by** starts on **Name**. You can also choose **Category**, **Tags**, **Save Path**, **Incomplete Save Path**, **Tracker**, **Info Hash v1** or **Info Hash v2**. The search uses the desktop's pattern setting and combines with the sidebar. Tracker searches use the displayed host only. The count shows how many rows remain.
2. Press **Enter** in the filter to select the first match. Press **Enter** on one selected torrent, double-click it or choose **Show files** to open the server's Files tab. This expands a collapsed pane and leaves the server files untouched. Local keeps its configured double-click actions.
3. Use **Ctrl+F** in Files to filter the file tree. Press it again to return to the torrent filter. **Esc** clears a file query, then returns to the list. In the torrent filter, **Esc** clears the query and returns to the list in one step.
4. Right-click one or more torrents and choose **Copy**. Names, server save paths and reported v1 or v2 info hashes are copied one per line. A choice is unavailable when any selected torrent lacks a single-line value. The clipboard can be shared with other apps. Copy only values you intend to share.

The server list starts from the Local column layout and gives **Name** more space when its width is still the default. Drag column dividers or right-click a heading to customize the list. All servers share the resulting layout within this desktop profile. Local keeps its own layout. Search text stays on this computer and resets with a new full snapshot.

## Desktop behavior and limits

This audit follows the [original action inventory](LOCAL_TRANSFERS.md#action-inventory), [window routing](../src/gui/mainwindow.cpp), [list shortcuts](../src/gui/transferlistwidget.cpp), [server menus](../src/gui/remotecontrols.cpp) and [detail actions](../src/gui/remotedetails.cpp). The table describes available interactions. The Linux verification section lists the checks actually run.

| Task | Local | Server |
| --- | --- | --- |
| Open several sources together | Review individually | Up to 100 sources with shared settings and per-item results. File selection and custom names require a single upload. |
| Save at | Local folder picker and disk space | Browse server directories, type a server path or pick a recent folder. Free space refers to the server's default download volume. |
| Torrent management | Local defaults | Inspect the server's automatic or manual mode and layout. Leave the path empty to inherit defaults. A category may change the actual destination. |
| Transfer options | Existing desktop commands | Choose **Enable for N** or **Disable for N** on a selection. Only rows needing a change are submitted. Missing state disables the affected option. |
| Settings | Existing local preferences | Five sections with 28 editable settings. The global save path is read-only. Changing it could move existing downloads. |
| Files | Local integration and file access | File priorities, availability, piece ranges, copy relative path and same-parent rename. No local open, shell action or automatic path mapping. |
| Magnets | Optional local metadata discovery | Preview the ID and name before submission. The server needs metadata before files can be edited. |
| Startup and accounts | The local engine starts with the desktop | One selected server at a time. Profiles are saved independently. A failed switch leaves the existing target intact. |
| Search, sort and filters | Native column search and filter menus | Search eight fields, use the sidebar and customize columns. The desktop never requests tracker favicons on a server's behalf. |
| Start, stop and queue | Native toolbar, list and shortcuts | Selected transfers only. Queue actions require server queueing. **Ctrl+M** force starts one transfer on Linux. Use the menu for groups. |
| Recheck and reannounce | Local engine actions | Confirm recheck for the selected IDs. Reannounce uses the server endpoint. No independent DHT action. |
| Double-click and Enter | Run the configured local action for the transfer | Show the selected torrent's server files. |
| Delete and permanent delete | Follow local confirmation preferences | Both shortcuts start with keeping content. Check the target and confirm separately to delete server files. No whole-filter deletion. |
| Move and management | Native location and management dialogs | Review **Set location**, category or automatic management with the current paths. Category changes can move files. |
| Categories and tags | Native registry and torrent menus | Manage labels in the sidebar. Only empty leaf categories may be deleted or have their paths edited. Only unused tags may be deleted. Apply tags to transfers by name. |
| Limits and queueing | Local speed and queue controls | Per-torrent download and upload limits, including mixed selections. Server-wide limits and queueing use the gear. Some local scheduling and rate-mode controls are absent. |
| Trackers and peers | Native tracker, peer and web seed tools | Manage trackers on one transfer. Peer, piece and web seed details are read-only. Private tracker URLs stay out of the list and history. |
| Advanced torrent tools | Options, preview, export, creation and copy commands | Copy names, server save paths or hashes from the list, a relative path from Files or a value from General. No server super seeding, torrent creation, export or local file launch. |
| Session and tray | Local pause and resume, tray, statistics and completion behavior | Pause and resume require a supported API with reported state and a confirmation. Window and tray identify the target. Quitting the desktop leaves the server running. |
| Search plugins, RSS, logs and automation | Configured on this computer | Local tools are hidden while using a server. History shows commands from this desktop. Local watched folders, incoming Web UI adds, resume files, hooks and power decisions remain local. |

M15 reads allowlisted add hints asynchronously. A successful response is reused for up to one minute on the same feed. Submitting a preferences change invalidates that cache. Late hints preserve typed paths, explicit layout and queue choices. The history arrow appears after using a manual folder. Up to eight recent paths are kept per account in memory. **Remember this folder after quitting** saves that specific path in the profile's `qBitRelay/folders.ini` in plain text. Paths can reveal private information. **Clear recent folders** removes stored and in-memory entries. Forgetting the account or changing its identity clears them too.

M16 uses the combined destination picker for supported interactive groups received together. Separate launches may produce separate reviews. On a connected server use **Ctrl+O** to pick files, drop a group, or paste one magnet or hash per line into the list. Silent automation stays local. A rejected or ambiguous write never falls back to Local. Review each batch result before retrying. The Web API has no batch transaction or compare-and-set for download order toggles. A second client could still change a setting after the preflight read.

## M18 recovery and responsiveness

The [connection worker](../src/desktop/connection.cpp) keeps the [M4 acknowledgement contract](REMOTE_SYNC.md#consumer-contract). Hiding the panel slows main polling to ten seconds and suppresses idle details. A pending operation may still need verification. Returning to the panel brings a scheduled poll forward. Repeated visibility events and refresh requests cannot create overlapping polls.

The worker measures age from the start of the main request. A clock reversal or snapshot older than 30 seconds blocks new writes, including a dispatch that was waiting for a preflight. The next poll requires a full update with `rid=0`. Late replies and acknowledgements are checked too. Recovery cancels obsolete reads and invalidates controls. An unresolved write is never replayed. A second failed full refresh takes the normal failure path.

[MainData](../src/desktop/maindata.cpp) still validates repeated and unknown-field-only updates. Identical projected torrent data can advance the cursor without rebuilding that row. Changed memberships and removals remain independent. A frame cannot both remove and update the same ID.

## M19 stable base and packages

On 30 December 2026 the fetched [stable maintenance branch](https://github.com/qbittorrent/qBittorrent/tree/v5_3_x) and [release 5.3.2](https://github.com/qbittorrent/qBittorrent/tree/release-5.3.2) both resolved to `63f379494f2a95a49a977b235e5f48f06e883877`. The branch was already an ancestor and a trial merge returned the same tree. No upstream change was needed. Development master at `5bb766141be56ac2597f5457b99c6129b32514ee` remains a separate comparison. A GitHub behind count against master includes development work outside the stable line.

```sh
git fetch --no-tags upstream refs/heads/v5_3_x:refs/remotes/upstream/v5_3_x \
    refs/heads/master:refs/remotes/upstream/master refs/tags/release-5.3.2:refs/tags/release-5.3.2
git merge-base --is-ancestor upstream/v5_3_x HEAD
test "$(git merge-tree --write-tree HEAD upstream/v5_3_x)" = "$(git rev-parse HEAD^{tree})"
```

All three package workflows generate SHA-256 manifests. The [Linux job](../.github/workflows/ci_ubuntu.yaml) exercises the AppImage. The [macOS job](../.github/workflows/ci_macos.yaml) mounts the disk image read-only and checks the signature, executable identity and version. The [Windows job](../.github/workflows/ci_windows.yaml) compares the installed files to staging and checks that uninstall preserves an unrelated file. The installer has its own checksum.

For GUI packages, [the fixture](../test/testremoteconnection.cpp) launches the packaged executable with its own temporary profile and synthetic stopped torrent. It authenticates over loopback, verifies the version, observes two sync frames and reads General, Files, Trackers, Peers, Web Seeds and Pieces with controls disabled. Only the fixture's own child process is closed. This checks packaged startup and the client's interaction with the built-in server. Stock server compatibility requires independent binaries.

## M21–M24 verification

The [package probe](../test/testremoteconnection.cpp) signs in to the packaged build over loopback, reads the torrent details and verifies one explicitly stopped upload to a temporary folder. It checks that read-only access rejects the upload. The Windows job runs the probe after installing and reinstalling and checks that uninstall preserves an unrelated file. The macOS job verifies and launches a copy of the app from the DMG.

Keep the **Server folder** field in view when reviewing an add. With **Manual** mode it shows the chosen path. In **Automatic** mode or when a category can supply a folder, the summary indicates that the server chooses the folder. An inherited default stays inherited. The form labels unavailable queueing beside **Start torrent**.

The [loopback proxy fixture](../test/loopback_https_proxy.py) serves TLS and forwards requests under `/relay/qbt/` to unmodified nox. The test trusts a disposable certificate with a loopback IP SAN in its own Qt process. It leaves WebUI host and origin checks enabled. One accepted add loses its reply, which produces **Outcome unknown**. The next sync sees the new torrent and the proxy records one request for that upload. Stopping and restarting the proxy then forces a new login and full snapshot. Writes remain disabled after recovery. The test passed with nox 5.0.5 and 5.3.2. The outage affects the real loopback transport. Physical sleep and network changes on the target operating systems are separate checks.

Use the [isolated Linux wrapper](LOCAL_REGRESSION.md#additional-network-isolation). For the proxy check, use Python 3 and OpenSSL 3. Run this from the source root.

```sh
out="$HOME/Code/qbitrelay-build"
test_bin="$out/desktop/test/testremoteconnection"
for server in "$out/nox-5.0.5/qbittorrent-nox" "$HOME/Code/qbitrelay-research/build-nox/qbittorrent-nox"; do
    run_qbitrelay_isolated env QBITRELAY_TEST_NOX="$server" QBITRELAY_TEST_STOCK_SMOKE=1 "$test_bin" localServer
    run_qbitrelay_isolated env QBITRELAY_TEST_NOX="$server" \
        QBITRELAY_TEST_HTTPS_PROXY="$PWD/test/loopback_https_proxy.py" "$test_bin" localServer
done
```

On Windows and macOS the stock executable test always uses the short probe. Pass a test binary with `QBITRELAY_TEST_DESKTOP` or `QBITRELAY_TEST_NOX`. The probe starts its own server with a newly generated profile and loopback port.

On Ubuntu 26.04, the desktop suite passed 27/27 CTest entries with Qt 6.6.3, 6.10.2 and 6.12.1. The Linux AppImage passed Wayland startup and the stopped-upload probe. The file-manager review at 790 × 560 kept the folder and confirmation visible. Canceling preserved the original file and both torrent lists. In a separate run, submitting to a manual folder added one stopped torrent to the server with zero downloaded bytes. The local list stayed empty and the source file remained.

In an Xvfb run with a disposable keyring, M20 saved a password, the new preview reused it, and M20 reused it after rollback. Each exit preserved the synthetic local torrent metadata and resume data.

The Linux AppImage ships the project license and copyright files, plus the bundled libraries' notices and package inventory. The inventory matched 111 library and plugin files to 78 Ubuntu binary packages with source names and versions. The [AppImage runtime revision](https://github.com/AppImage/type2-runtime/commit/fedfad5) is embedded in the binary. Verify the complete corresponding sources for the static runtime dependencies and redistribution terms before promoting this preview.

## M20 verification

Use the [isolated Linux wrapper](LOCAL_REGRESSION.md#additional-network-isolation), the [desktop configurations](#qt-compatibility) and [stock server fixtures](REMOTE_CONTROLS.md#reproduction-on-linux). These commands assume the same build directories. Put the matching Qt kit's `bin` on PATH before building each SDK configuration.

```sh
out="$HOME/Code/qbitrelay-build"
stock="$HOME/Code/qbitrelay-research"
for name in desktop desktop-no-webui desktop-qt66 desktop-qt612; do
    b="$out/$name"
    cmake --build "$b" --parallel 2
    run_qbitrelay_isolated env QBITRELAY_TEST_NOX="$stock/build-nox/qbittorrent-nox" \
        ctest --test-dir "$b/test" --output-on-failure --no-tests=error
done
b="$out/desktop"
run_qbitrelay_isolated "$b/test/testlocalsession" testRemoteBrowsing
run_qbitrelay_isolated env QBITRELAY_SWITCHES=100 "$b/test/testlocalsession" testResume
run_qbitrelay_isolated "$b/test/testremoteconnection" incompleteCommands contentRename
run_qbitrelay_isolated env QBITRELAY_SCALE_ROWS=50000 QBITRELAY_SCALE_STEPS=60 "$b/test/testsyncscale" sortedList
```

The [browsing fixture](../test/testlocalsession.cpp) exercises eight fields, a hidden tracker URL path, copying reported hashes that differ from the API ID, missing values in a group, reopening a collapsed pane and menu dismissal on deselection. The server sees only GET requests. The switch test restores a changed column width on another server and checks that the Local header setting stayed unchanged. Both resume storage formats passed 100 additional page replacements each.

On Ubuntu 26.04, all four desktop configurations passed 27/27 CTest entries each. The two Qt 6.10.2 builds covered the standard desktop and a build without the inbound Web UI or QtKeychain. The Qt 6.6.3 and 6.12.1 builds used the [assertion flags](#qt-compatibility). The final Qt 6.12.1 run used `ctest --parallel 2`. These 108 entries repeat the same suite across configurations.

The Linux desktop client passed the stock `localServer` integration case against nox 5.0.5, 5.1.4, 5.2.4 and 5.3.2 and the upstream 5.3.2 desktop. Each ran in a separate loopback namespace with disposable data. The [M19.2 sign-in checks](#m192-sign-in-verification) at 96 and 144 DPI showed the complete warning and the enabled password choices after HTTP approval.

The previous [macOS run](https://github.com/ferivoq/qbitrelay/actions/runs/52658799471) exposed two races in the [command test fixture](../test/testremoteconnection.cpp). A scheduled sync could consume the response for the next command. On Linux Qt 6.12.1, pausing the fixture before the eighth submission in `incompleteCommands` for 260 ms and before the 22nd submission in `contentRename` for 490 ms reproduced both failures. The tests now wait for the pending sync and selected file reads and verify their order. Both passed under the same delays and in five consecutive focused runs. Production networking is unchanged. Native macOS confirmation remains outstanding.

With 50,000 synthetic transfers and 60 ordinary frames, the sorted-list fixture recorded a 7.26 ms 95th-percentile GUI update. The burst, removal and full replacement took 393, 91 and 893 ms of GUI time respectively. First delivery and application took 2.18 seconds. These timings include concurrent test activity. Typing and clipboard latency were outside this benchmark.

The x86-64 AppImage passed Wayland startup and shutdown and the packaged desktop loopback probe. With stock nox 5.3.2, Xvfb, Openbox and a disposable GNOME Keyring, the app reconnected after a restart without asking for the password. Settings held only the keychain reference. **Enter** selected the filtered result and opened Files on the next press. **Ctrl+F** filtered server files. Copying a synthetic name to the X11 clipboard worked in both read-only mode and with controls enabled. A separate dark-theme check of the packaged executable with qt6ct showed full toolbar labels at 1150 × 740.

## M19.2 sign-in verification

Run the following checks after the [Linux builds](DESKTOP_UX.md#verification) using [loopback isolation](LOCAL_REGRESSION.md#additional-network-isolation). Run the [two dedicated keyring checks](DAILY_USE.md#verification) in their own temporary profiles as well.

```sh
out="$HOME/Code/qbitrelay-build"
b="$out/desktop"
run_qbitrelay_isolated "$b/test/testremoteconnection" desktopAccess profileValidation passwordPrompt rememberedHttp negotiation
run_qbitrelay_isolated "$b/test/testlocalsession" testResume
run_qbitrelay_isolated env QBITRELAY_TEST_NOX="$HOME/Code/qbitrelay-research/build-nox/qbittorrent-nox" \
    ctest --test-dir "$b/test" --output-on-failure --no-tests=error
```

On Ubuntu 26.04 with Qt 6.10.2, the standard desktop, assertions build and desktop without inbound Web UI or QtKeychain each passed 27/27 CTest entries. The HTTP fixture tests cover opt-in, reuse after switching sessions, revocation during lookup, account separation and clearing the remembered password without reconnecting. The widget test changes the URL of an open dialog and checks the warning height. The keyring tests cover both HTTPS and approved HTTP, including a failed keyring write with memory-only fallback.

Under Xvfb with Openbox, a disposable GNOME Keyring and a stock nox 5.3.2 server on loopback, the M19.2 AppImage saved a password through **Edit server**. After a clean exit and restart, selecting the same server connected without another prompt. The client settings contained a keychain reference and no copy of the test password. Repeating the test with **Remember until I quit** left no credential reference and prompted again after restart. Dark-theme captures at 96 and 144 DPI showed the entire HTTP warning and the enabled menu for an approved profile. The packaged desktop also passed the loopback probe and a Wayland startup and exit check. The dependency inventory includes the host's updated SQLite package. Native Windows and macOS checks for M19.2 remain pending.

## Linux verification

Use the [isolated wrapper](LOCAL_REGRESSION.md#additional-network-isolation) and [stock binaries](REMOTE_SYNC.md#reproduction-on-linux). Run from the source root. The [desktop matrix](DESKTOP_UX.md#verification) gives the build, CTest and stock commands. The [keychain checks](DAILY_USE.md#verification) use a disposable D-Bus session. For 600 paced frames use the [long test commands](REMOTE_SYNC.md#reproduction-on-linux), including `QTEST_FUNCTION_TIMEOUT=990000`. The default five-minute Qt Test watchdog expires before a ten-minute run finishes.

```sh
out="$HOME/Code/qbitrelay-build"
b="$out/desktop"
run_qbitrelay_isolated "$b/test/testremoteconnection" foregroundRecovery syncAcknowledgement \
    recentServerFolders serverLimits management serverPaths transferOptions contentRename
run_qbitrelay_isolated "$b/test/testmaindata"
run_qbitrelay_isolated env QBITRELAY_SWITCHES=100 "$b/test/testlocalsession" testResume
run_qbitrelay_isolated env QBITRELAY_SOAK_SECONDS=120 "$b/test/testremoteconnection" syncRecoveryCycles
for rows in 10000 50000; do
    run_qbitrelay_isolated env QBITRELAY_SCALE_ROWS="$rows" QBITRELAY_SCALE_STEPS=60 \
        "$b/test/testsyncscale" sortedList
done
image="$out/m19-appimage/qBitRelay-M19.1-preview-x86_64.AppImage"
stage=$(mktemp -d)
(cd "$stage" && "$image" --appimage-extract >/dev/null)
run_qbitrelay_isolated env QBITRELAY_TEST_PACKAGED_DESKTOP="$stage/squashfs-root/usr/bin/qbitrelay" \
    "$b/test/testremoteconnection" localServer
```

Ubuntu 26.04, Qt 6.10.2, libtorrent 2.0.12, four CPU cores and 7.7 GiB RAM. Release builds used `-O1`. Standard desktop, assertions with warnings as errors, and desktop without inbound Web UI or QtKeychain each passed 27/27 CTest entries. Headless passed 24/24. The dedicated keychain checks covered successful access and unavailable storage.

- Stock nox 5.0.5, 5.1.4, 5.2.4 and 5.3.2 plus Web UI enabled desktop 5.3.2 passed the isolated integration suite. Content checks verified the renamed files and bytes on disk.
- 100 session switches per resume format passed. The two-minute recovery test completed 116 cycles. A simulated clock-age test rejected a stale command without a POST and required fresh controls after recovery.
- Xvfb and Openbox covered the AppImage with a stock nox 5.3.2 fixture. Two files opened together reached the server stopped with zero bytes downloaded. A selective upload preserved Skip, Maximum, Skip. A separate upload started in a manual folder. Direct and forwarded magnets arrived once. On a selection of three torrents with one already using first and last piece priority, **Enable for 2** left all three enabled and stopped. Local state stayed empty and source files survived. The add controls remained visible at 910 × 710 and 790 × 560. The gear followed the selected session. Headless Weston verified Wayland startup and exit.
- The packaged loopback probe and AppImage version and checksum checks passed locally. A disposable M14 profile opened in M19 with its server file byte-for-byte unchanged. The packaged client recovered read-only after a 33-second process suspension and remained read-only after F5. The Files shortcut copied the expected relative path and F2 renamed a real fixture file with its original bytes intact. The bundle dependency inventory matched 111 artifacts to 78 packages. This inventory alone does not establish redistribution readiness.

The M19.1 offscreen scale fixture used a sorted, category-filtered table, 60 ordinary frames of 100 rows, a 5,000-row burst, removals and a full replacement. Times below are milliseconds from the repeat after compilation.

| Rows | First delivery and apply | Ordinary GUI p95 | Event delay p95 | Burst | Removal | Replacement |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 10,000 | 290 | 1.92 | 1.98 | 216 | 16 | 128 |
| 50,000 | 1,897 | 5.09 | 5.16 | 351 | 61 | 807 |

With concurrent builds the original M19 50,000-row run reached 23.24 ms p95 and 2,594 ms for initial delivery. Large bursts and full replacements remain visible costs. To measure ordinary updates over ten minutes, three M19 fixtures ran concurrently while other builds ran. Each completed 600 paced updates and 606 requests in total. The synchronization and table code stayed the same in M19.1. Times are milliseconds. Peak resident memory is for the test process and does not establish long-term memory stability.

| Rows | Simulated delay | Ordinary GUI p95 | Event delay p95 | Burst | Replacement | Peak RSS (MiB) |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 10,000 | 0 | 1.80 | 1.93 | 178 | 116 | 139 |
| 10,000 | 250 | 1.89 | 2.26 | 191 | 115 | 142 |
| 50,000 | 0 | 8.09 | 8.48 | 312 | 845 | 446 |

### Qt compatibility

Full Linux desktop builds with Qt 6.6.3 and 6.12.1 each passed 27/27 CTest entries. Together with the four system configurations above this gives 159 successful CTest entries across six builds. The suites repeat tests across configurations. Keychain access was disabled for the two additional SDKs. Qt 6.6.3 exercised the string lifetime fix. Qt 6.12.1 required an explicit element type for two batch input list appends on GCC. The SHA-256 hashes of the Qt 6.10.2 Release executable and add dialog object file were unchanged after the fix.

Clients compiled with all three Qt versions passed the packaged loopback probe against the same extracted M19.1 AppImage. The two additional builds also passed separate stock nox 5.0.5 and 5.3.2 tests and the read-only loopback check against their own desktop executable. These are Linux results.

Use the matching Linux desktop kits and the same isolated wrapper as above. Adjust the kit directory to your installation.

```sh
for version in 6.6.3 6.12.1; do
    kit="$out/m19/qt/$version/gcc_64"
    if test "$version" = 6.6.3; then
        flags="-O2"
        build="$out/desktop-qt66"
    else
        flags="-O1 -Wno-error=deprecated-declarations"
        build="$out/desktop-qt612"
    fi
    flags="$flags -g0 -DNDEBUG -DQT_FORCE_ASSERTS -Werror -D_GLIBCXX_ASSERTIONS -D_FORTIFY_SOURCE=3"
    "$kit/bin/qt-cmake" -S . -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo \
        -DCMAKE_CXX_FLAGS_RELWITHDEBINFO="$flags" -DCMAKE_EXPORT_COMPILE_COMMANDS=ON \
        -DGUI=ON -DTESTING=ON -DWEBUI=ON -DCMAKE_DISABLE_FIND_PACKAGE_Qt6Keychain=TRUE
    cmake --build "$build" --parallel 3
    run_qbitrelay_isolated ctest --test-dir "$build/test" --output-on-failure --no-tests=error
done
```

### Shutdown and idle use

The M19.1 AppImage and source archive correspond to [this revision](https://github.com/ferivoq/qbitrelay/tree/02c81a36c3b2729582fe33e2c126a283215a0cd3). A test-only follow-up makes the standalone rename and foreground recovery cases wait for the worker and socket shutdown that the desktop already requests. Previously, ending the test process immediately after the final rename could leave a Qt network allocation at exit. The drag-and-drop fixture also uses explicit coordinates to resolve a constructor ambiguity reported by the macOS Qt 6.12.1 build. The updated test translation unit passed a syntax check on Linux with Qt 6.12.1 and deprecated declarations treated as errors.

```sh
for options in '' 'GLIBC_TUNABLES=glibc.pthread.stack_cache_size=0'; do
    run_qbitrelay_isolated env $options QT_NO_GLIB=1 QTEST_FUNCTION_TIMEOUT=240000 \
        valgrind --leak-check=full --num-callers=28 --show-leak-kinds=definite,indirect,possible \
        --errors-for-leak-kinds=definite,indirect,possible --error-exitcode=42 --track-fds=yes \
        "$b/test/testremoteconnection" syncSwitching syncRecoveryCycles foregroundRecovery contentRename
done
```

With those checks, Valgrind 3.26.0 reported zero errors, zero definitely, indirectly or possibly lost bytes and only the three inherited file descriptors in both runs. A separate [diagnostic build](REMOTE_SYNC.md#linux-results) counted 921 replies, 220 network managers and four workers over the same tests with a two-minute recovery interval. Peak live counts were two, two and one respectively. All returned to zero. The same run before the test changes ended with one of each still alive.

The [sanitizer configuration](REMOTE_SYNC.md#linux-results) with stack-use-after-return detection passed all six main-data cases. Linking the regular connection test object against the instrumented desktop backend passed 89 cases including stock nox 5.3.2. The keychain case ran separately with a disposable keyring and again without a provider. Neither AddressSanitizer nor UndefinedBehaviorSanitizer reported an error.

The [30-minute recovery test](REMOTE_SYNC.md#reproduction-on-linux) at the archive revision completed 1,739 HTTP 503 recovery cycles in 1,800.32 seconds. Every recovery required a new login and full snapshot. The worker drained and no fixture sockets survived shutdown. CPU time was 18.01 seconds with a peak resident size of 34,096 KiB. Sampling the test process every ten seconds from 33 seconds after launch gave 177 readings, three to four threads and seven to nine open file descriptors. All 30 final memory samples were 32,508 KiB. This checks repeated controlled failures on loopback. Real sleep, WAN conditions and longer runs still need separate testing.

The [M1 idle comparison](REMOTE_SYNC.md#local-idle-comparison) was repeated with the same 30-second sampling window, one launch per cell and other compilations running. With no torrents, median resident memory was 65.66 MiB for M1 and 66.68 MiB for M19.1. With 1,000 stopped local torrents it was 91.61 and 93.69 MiB. Both builds used at most 0.1% of one core during the sample. The CPU differences are within a few scheduler ticks.

## Native package checks

All three [M24 Windows x64 jobs](https://github.com/ferivoq/qbitrelay/actions/runs/52749002443) passed with libtorrent 1.2.20, 2.0.16 and 2.1.3. Each built the installer, checked reinstall and uninstall, compared installed files to staging and verified a stopped upload over loopback. The [M24 Ubuntu matrix](https://github.com/ferivoq/qbitrelay/actions/runs/52749002519) also passed. The [macOS jobs](https://github.com/ferivoq/qbitrelay/actions/runs/52749002490) were canceled without executing. M25 retries the GUI job and adds separate probes against the official stock binaries. Native GUI interaction, the stock server matrix and macOS package execution still need to be recorded.

The M25 probes use four SHA-256-pinned files from the qBittorrent release archive. The downloads matched upstream's PGP signatures during fixture verification. Windows extracts the stock executable from each installer. macOS mounts each stock disk image read-only. The test binary starts its own stock server profile and verifies a stopped upload. This checks native Web API interoperability. Credential persistence, visual behavior and physical sleep and wake still require installed client tests.

## Before wider distribution

Keep the build in preview. Check [native CI](https://github.com/ferivoq/qbitrelay/actions) on the candidate commit. Windows and macOS package and stock-server qualification, physical sleep and wake, WAN conditions, accessibility and longer endurance runs remain open. Obtain and verify trusted signatures and macOS notarization, then complete the runtime source review before public distribution. See the [release criteria](RELEASE_QUALIFICATION.md#release-decision).

Quit before switching back to a previous package. Restoring a desktop profile cannot undo server changes. Check the server directly if a command result was uncertain. Use the [launch restrictions](RELEASE_QUALIFICATION.md) to disable affected controls while investigating.
