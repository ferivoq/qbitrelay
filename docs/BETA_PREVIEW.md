# qBitRelay M19 beta preview

**Linux x86-64 preview.** Quit the previous preview before starting this one. The AppImage uses the same `$XDG_DATA_HOME/qbitrelay-m5` profile as earlier previews. The default is `~/.local/share/qbitrelay-m5`. Installed builds and explicit custom profiles keep their [existing layout](REMOTE_DESKTOP.md#desktop-identity-and-profiles). Keep a backup of a closed profile before testing upgrades.

## Daily use

1. Start on **Local**. Choose a saved server, or use **Add server…**. [Sign in and enable controls](DAILY_USE.md#sign-in-once) for an account you want to manage. Saved control consent applies to explicit connections. A recovery that revokes controls needs fresh consent.
2. Open one or more torrent files from the file manager and check **Add to**. Local opens the original review. Choosing a server loads its settings. Submitting to a server shares the torrent metadata or original magnet, including private tracker links. The original files stay on this computer.
3. For an individual upload, review the [files and priorities](FILE_SELECTION.md). For several sources, choose the items to send and shared settings in the [batch review](BATCH_ADDS.md). **Start torrent** defaults to off. Custom file selections always start stopped.
4. Use the gear for [server preferences](SERVER_PREFERENCES.md). Right-click transfers for management actions. **F2** changes a display name in the list. In **Files** it [renames server content](CONTENT_MANAGEMENT.md). Review the affected files before confirming.
5. Press **F5** for a fresh poll while connected, or to reconnect after automatic retries finish. Check **History** after a lost response. Verify the current state before repeating an operation.

## Desktop behavior and limits

| Task | Local | Server |
| --- | --- | --- |
| Open several sources together | Review individually | Up to 100 sources with shared settings and per-item results. File selection and custom names require a single upload. |
| Save at | Local folder picker and disk space | Browse server directories, type a server path or pick a recent folder. Free space refers to the server's default download volume. |
| Torrent management | Local defaults | Inspect the server's automatic or manual mode and layout. Leave the path empty to inherit defaults. A category may change the actual destination. |
| Transfer options | Existing desktop commands | Choose **Enable for N** or **Disable for N** on a selection. Only rows needing a change are submitted. Missing state disables the affected option. |
| Settings | Existing local preferences | Five sections with 28 editable settings. The global save path is read-only. Changing it could move existing downloads. |
| Files | Local integration and file access | File priorities, availability, piece ranges, copy relative path and same-parent rename. No local open, shell action or automatic path mapping. |
| Magnets | Optional local metadata discovery | Preview the ID and name before submission. The server needs metadata before files can be edited. |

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
image="$out/m19-appimage/qBitRelay-M19-preview-x86_64.AppImage"
stage=$(mktemp -d)
(cd "$stage" && "$image" --appimage-extract >/dev/null)
run_qbitrelay_isolated env QBITRELAY_TEST_PACKAGED_DESKTOP="$stage/squashfs-root/usr/bin/qbitrelay" \
    "$b/test/testremoteconnection" localServer
```

Ubuntu 26.04, Qt 6.10.2, libtorrent 2.0.12, four CPU cores and 7.7 GiB RAM. Release builds used `-O1`. Standard desktop, assertions with warnings as errors, and desktop without inbound Web UI or QtKeychain each passed 27/27 CTest entries. Headless passed 24/24. The dedicated keychain checks covered successful access and unavailable storage.

- Stock nox 5.0.5, 5.1.4, 5.2.4 and 5.3.2 plus Web UI enabled desktop 5.3.2 passed the isolated integration suite. Content checks verified the renamed files and bytes on disk.
- 100 session switches per resume format passed. The two-minute recovery test completed 116 cycles. A simulated clock-age test rejected a stale command without a POST and required fresh controls after recovery.
- Xvfb and Openbox covered the AppImage with a stock nox 5.3.2 fixture. Two files opened together reached the server stopped with zero bytes downloaded. A selective upload preserved Skip, Maximum, Skip. A separate upload started in a manual folder. Direct and forwarded magnets arrived once. On a selection of three torrents with one already using first and last piece priority, **Enable for 2** left all three enabled and stopped. Local state stayed empty and source files survived. The add controls remained visible at 910 × 710 and 790 × 560. The gear followed the selected session. Headless Weston verified Wayland startup and exit.
- The packaged loopback probe and AppImage version and checksum checks passed locally. The bundle dependency inventory matched 111 artifacts to 78 packages. This inventory alone does not establish redistribution readiness.

The offscreen scale fixture used a sorted, category-filtered table, 60 ordinary frames of 100 rows, a 5,000-row burst, removals and a full replacement. Times below are milliseconds from the repeat after compilation.

| Rows | First delivery and apply | Ordinary GUI p95 | Event delay p95 | Burst | Removal | Replacement |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 10,000 | 303 | 2.03 | 2.14 | 185 | 15 | 140 |
| 50,000 | 2,023 | 5.94 | 6.00 | 372 | 81 | 802 |

With concurrent builds the 50,000-row run reached 23.24 ms p95 and 2,594 ms for initial delivery. Large bursts and full replacements remain visible costs. Short runs cannot establish sustained performance or memory stability.

## Before wider distribution

Keep the build in preview. Check [native CI](https://github.com/ferivoq/qbitrelay/actions) on the candidate commit. Windows and macOS package execution, their oldest and newest stock server cases, real sleep and wake, WAN and reverse proxy behavior, longer endurance tests, accessibility, signing, notarization and dependency source review remain [release gates](RELEASE_QUALIFICATION.md#release-decision).

Quit before switching back to a previous package. Restoring a desktop profile cannot undo server changes. Check the server directly if a command result was uncertain. Use the [launch restrictions](RELEASE_QUALIFICATION.md) to disable affected controls while investigating.
