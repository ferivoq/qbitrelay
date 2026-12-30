# M8 · Release qualification

See the [M24 preview](BETA_PREVIEW.md) for current behavior and [native package results](BETA_PREVIEW.md#native-package-checks). The earlier M8 record follows the current release checklist.

## M26 signing and sources

- **Linux.** Use the [stable AppImage packager](APPIMAGE_UPDATES.md#build-the-stable-release-assets) with the project's release GPG key. Sign before generating the zsync index. The M24 payload maps 111 bundled ELF files to 78 Ubuntu binary packages. All 52 distinct source name and version pairs resolved in signed Ubuntu source indexes. Record the exact runtime and static dependency sources separately from the AppDir inventory.
- **Windows.** Sign the staged executable before creating the installer, then sign and timestamp the installer. Compare the signed staged payload with the installed files and verify Authenticode using `signtool verify /pa`. See [Microsoft SignTool](https://learn.microsoft.com/en-us/windows/win32/seccrypto/signtool).
- **macOS.** Use the project's Developer ID Application identity and `macdeployqt -sign-for-notarization=<identity>` for the release bundle. Submit the disk image with `notarytool`, staple and validate the ticket, and launch the installed copy through Gatekeeper. See [Qt deployment](https://doc.qt.io/qt-6/macos-deployment.html) and [Apple notarization](https://developer.apple.com/documentation/security/customizing-the-notarization-workflow/).

CI uses ad hoc signing for the macOS smoke test. The test-signed Linux assets use a disposable key. Stable promotion requires the project's signing identities, notarization access and the remaining native and source checks.

## Release decision

**Linux x86-64 preview.** The application revision is [c227c19bc](https://github.com/ferivoq/qbitrelay/commit/c227c19bc3a91bfad7e63d4e5bce2152f1f7856c), based on qBittorrent 5.3.2. Keep stable distribution on hold. The following gates remain open.

- Verify all native [Ubuntu](https://github.com/ferivoq/qbitrelay/actions/runs/52597607063), [Windows](https://github.com/ferivoq/qbitrelay/actions/runs/52597607068) and [macOS](https://github.com/ferivoq/qbitrelay/actions/runs/52597607147) jobs for the release revision. A CI artifact alone does not establish support. Repeat stock 5.0.5 and 5.3.2 connections on both Windows and macOS.
- Exercise installed binaries alongside stock qBittorrent, including upgrades, uninstall, native file dialogs, screen readers, tray behavior, real sleep/wake, close and system shutdown. Confirm no change to default handlers, existing profiles or local automation. Test a real WAN and a TLS reverse proxy before expanding compatibility claims.
- Verify platform signing, notarization where applicable, redistributable runtime dependencies, complete notices and the source for each shipped dependency. Review the new strings with translators. The English fallback is still visible in some locales.
- Stop distribution for any wrong-target operation, unexpected replay, credential disclosure, content loss, failed local resume or undrained shutdown. Reproduce in a disposable profile and rerun the affected tests before lifting the hold.

## Using the preview

These instructions describe M8. See [M9 daily use](DAILY_USE.md) for updated sign-in, password storage, controls and upload destinations. The native release checks still apply.

Quit the previous preview first. The Linux preview launcher keeps the existing `$XDG_DATA_HOME/qbitrelay-m5` profile, normally `~/.local/share/qbitrelay-m5`. Installed desktop builds use their own [qBitRelay defaults](REMOTE_DESKTOP.md#desktop-identity-and-profiles). Explicit and portable profiles retain their layout. Never share a live profile between processes.

- **Local** is always the startup target. Open a [saved server](REMOTE_DESKTOP.md#try-the-preview) to see its name, access mode and connection state in the title. Hover over the session status for the application and API versions.
- Use the platform Find shortcut to focus the name filter. Esc clears the search and returns to the list. The count updates as the filters change. **History** retains up to 100 results for this application run. Warnings include text and an icon.
- Connections begin read-only. [Opt-in controls](REMOTE_CONTROLS.md) reset on switch or reconnect. [Server file operations and preferences](REMOTE_MANAGEMENT.md) require fresh state. Removal keeps files by default. Keep the two-step confirmation for deletion. After an uncertain response inspect the server before issuing another command.
- Prefer HTTPS. A non-loopback HTTP profile needs an explicit exception. M8 restricted remembered passwords to HTTPS and held them only until exit. See [current password storage](DAILY_USE.md#sign-in-once) for the later keychain and HTTP opt-ins. Locked and denied provider results are simulated in the [connection tests](REMOTE_CONNECTIONS.md). No credentials or cookies belong in saved profiles.
- **Help → qBitRelay releases** opens the project releases page on demand. The desktop does not offer a stock qBittorrent upgrade. The version number tracks the upstream base.

## Feature rollback

Quit all preview instances. Set `QBITRELAY_DISABLE_REMOTE` for one launch. The desktop reads this once, with comma-separated lower-case names. Empty or unset means normal features with the read-only default. Unknown names disable remote sessions. These restrictions never grant server permissions.

| Value | Effect |
| --- | --- |
| `all` | Stay on Local and skip loading saved servers. |
| `controls` | Keep remote viewing and prevent writes, adds, management and preference changes. |
| `details` | Disable selection detail reads, file-priority changes and tracker edits. |
| `adds` | Disable remote adds, including the interactive destination picker and paste into the remote list. |
| `management` | Prevent transfer option changes on existing torrents, removal, relocation, renaming, category and tag management, category assignment, automatic management changes and tracker edits. Per-torrent tag assignment uses the separate controls gate. |
| `preferences` | Disable the server speed and queueing editor and its requests. |
| `browsing` | Disable server directory lookup. Server paths remain server-side strings. |

```sh
QBITRELAY_DISABLE_REMOTE=controls,details ./qBitRelay-M8-preview-x86_64.AppImage
QBITRELAY_DISABLE_REMOTE=all ./qBitRelay-M8-preview-x86_64.AppImage
```

For a binary rollback, fully exit and reopen the previous preview with the same profile or restore an offline backup. M8 has no profile migration. A rollback cannot reverse a command the server has already applied. Do not retry unknown outcomes automatically.

## Linux evidence

Tests used disposable profiles, a loopback-only network namespace and synthetic private torrents. The host ran Ubuntu 26.04, GCC 15.2, Qt 6.10.2 and libtorrent 2.0.12 on four Xeon E3-1220 v5 virtual CPUs with 7.7 GiB RAM. Release used `-O1 -DNDEBUG`. Qt Test ran offscreen except for the interactive packaging checks.

| Configuration | Passed |
| --- | --- |
| Desktop with WebUI | 27/27 |
| Desktop with WebUI, Qt and standard library assertions, warnings as errors | 27/27 |
| Desktop without WebUI | 27/27 |
| Headless with WebUI | 24/24 |
| Stock nox 5.0.5, 5.1.4, 5.2.4 and 5.3.2, desktop 5.3.2 | 5/5 |

The server fixtures exercised [real disposable files, conflict handling and unchanged local limits](REMOTE_MANAGEMENT.md#verification-record). Only Web API versions 2.11.2, 2.11.4, 2.15.1 and 2.16.2 allow supported writes. Other accepted versions remain read-only. Per-action checks still apply.

- The desktop replaced the page 100 times for each resume format. Weak references to retired views and models cleared, controls reset, the previous target stayed invalid, one connection remained active and returning to Local released it. A separate 100-switch protocol test checked stale replies, tokens and socket cleanup.
- The [loopback test](../test/testlocalsession.cpp) now counts command reads separately from earlier search-related reads. It checks dialog lifetime and uses a separate delayed endpoint to test shutdown during a pending snapshot.
- ASan and UBSan passed local session (12), main data (5), connections (64) and scale (3) with leak detection. The first restart run exposed a race between queued disposal of the RSS parser and serializer and the end of their worker thread. Both now also retire on thread finish. Parsing captures the worker directly. The restart subprocess uses isolated D-Bus addresses to avoid contacting the host power manager. Earlier runs reported allocations inside Qt D-Bus introspection on a live bus. The isolated check does not qualify a live desktop bus.
- The Qt 6.6.3 jobs exposed a dropped-login failure. Authentication now shares the non-rewindable upload path with commands. The regression checks for one POST and a network failure. The [libtorrent 2.0](https://github.com/ferivoq/qbitrelay/actions/runs/52597607063/job/162754900645) and [2.1](https://github.com/ferivoq/qbitrelay/actions/runs/52597607063/job/162754900139) desktop jobs passed the WebUI-enabled test steps after the fix. Valgrind initially reported a possible 432-byte thread allocation when this particular test ended the process before its asynchronous cleanup. The test now waits for the drained signal.
- On Xvfb with Openbox the packaged client connected to stock 5.3.2, used Find and Esc, started and stopped a disposable transfer, opened and cancelled removal and preferences, browsed a server directory, added a synthetic magnet and exited while the server remained alive. A seven-second process pause and resume exercised delayed event handling. Physical sleep and wake still need a native test.
- Local-only startup preserved a synthetic profile byte-for-byte. At 200% scale Hungarian menus loaded and both color and monochrome tray icons restored the minimized window. With `controls,details`, the client showed a disabled checkbox, a reason in the details panel and a stopped transfer after attempted shortcuts. Headless Weston covered Wayland startup and clean exit.
- `lupdate` extracted 269 source strings from the remote desktop, main window and backend subset. `lrelease` compiled the existing Hungarian catalog with 2,637 translations and two untranslated entries. Generated catalogs stayed outside the checkout.
- Valgrind reported zero errors, zero definitely, indirectly or possibly lost bytes, and just the three inherited file descriptors. Separate diagnostic counters around the worker and Qt network objects during 100 switches and 60 seconds of recovery counted 598 replies, 160 managers and two workers. Peak live counts were 2, 2 and 1. All three ended at zero. These counters were in a temporary instrumented build.

## Responsiveness and endurance

The paced runs began on the M7 baseline while M8 was being built. They used the production remote feed, a visible offscreen table sorted by download speed and a category filter matching half the rows. The fixture deterministically chooses 100 updates per second for 600 seconds, then a 5,000-row burst, removal of 100 rows and full replacement. Every run made 606 requests without ordinary model resets. Runs overlapped one another and compilation. Queued event delay approximates responsiveness. It does not measure physical input latency.

| Rows | Network delay | First list | Ordinary GUI p95 | Event delay p95 | Burst | Replacement | Steady / peak RSS | CPU |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| 10,000 | 0 ms | 637 ms | 3.53 ms | 3.71 ms | 289 ms | 173 ms | 121 / 139 MiB | 3% |
| 10,000 | 250 ms | 514 ms | 2.22 ms | 3.34 ms | 275 ms | 142 ms | 120 / 140 MiB | 3% |
| 50,000 | 0 ms | 2,097 ms | 11.13 ms | 11.40 ms | 434 ms | 912 ms | 354 / 438 MiB | 5% |

Both 10,000-row runs met the [ordinary update targets](IMPLEMENTATION_PLAN.md#test-matrix-and-proposed-performance-gates). First-list time includes delivery. The runs are independent samples. The 250 ms case does not imply a benefit from latency. RSS uses the median of five-second samples after startup and the process high-water mark, including the fixture.

**Large changes remain noticeable.** The [M4 harness](REMOTE_SYNC.md#scale-and-responsiveness) projected fewer fields and submitted one batch. The current feed projects complete rows and splits work into groups of 512, yielding to Qt in between. The burst measurement spans all slices. A short repeat on the preview revision with 10,000 rows and 20 ordinary frames gave 325 ms to first list, 1.72 ms GUI p95, 1.78 ms event p95 and a 188 ms burst. Profile repeated proxy sorting and per-slice notification cost before claiming smooth large replacements.

The [local idle procedure](REMOTE_SYNC.md#local-idle-comparison) ran once per configuration with a ten-second warmup and 30 one-second samples. With no torrents, median RSS changed from 65.67 MiB on M1 to 66.55 MiB on the M8 desktop and CPU from 0.033% to 0.099% of one core. With 1,000 stopped torrents, median RSS changed from 91.07 to 92.27 MiB, with 0.10% CPU on both. A scheduler tick represents about 0.033 percentage points. These measurements preceded the final RSS cleanup and authentication changes.

The 30-minute M7 baseline soak completed 1,742 HTTP 503 recovery cycles in 1,800.65 seconds. Each cycle used the committed cursor before failure and requested a full snapshot on recovery. Checks included a drained worker and no open mock sockets at exit. Samples every five seconds settled around 30.7 MiB, four threads and eight file descriptors. Peak RSS was 31.9 MiB and CPU was 1%. The preview changes authentication uploads, so the shorter repeat with live object counters is relevant to that change. Repeat the full soak on the final signed candidate.

## Packaging and maintenance

- The Linux GUI installs as `qbitrelay` with desktop ID `io.github.ferivoq.qBitRelay`. The nox executable remains `qbittorrent-nox`. Staging under a temporary `DESTDIR` verified the executable, icon, desktop entry, AppStream metadata, man pages and four project notice files. Desktop entry and offline AppStream validation passed.
- The [Windows installer](../dist/windows/qbitrelay.nsi) targets the current user's Programs directory and uses a separate uninstall key and Start menu shortcut. Uninstall removes only the named payload. NSIS compiled against a synthetic staging directory on Linux. Windows CI exercises install and uninstall with a user-created sentinel. Confirm a real installed launch on an independent system before distribution.
- The [macOS bundle](../dist/mac/Info.plist) is `qBitRelay.app` with its own identifier and icon. The workflow deploys Qt, copies notices and verifies ad hoc signing. Developer ID signing and notarization remain outstanding.
- The [vector logo](../assets/icon.svg) is the source for [PNG, ICO and ICNS generation](../assets/build-icons.sh). The monochrome SVGs reuse its paths. Preserve upstream and third-party notices when updating resources.
- [COPYING](../COPYING) specifies GPLv2 or later for source, GPLv3 or later for binary distribution and the OpenSSL exception. Retain AUTHORS, COPYING, both GPL texts and bundled notices. The Linux preview matched the ELF build IDs of 84 libraries and 26 plugins to 77 Ubuntu packages. It carries their copyright files and a `DEPENDENCIES.tsv` mapping paths to binary and source package versions. The inventory includes Qt 6.10.2, libtorrent 2.0.12 and OpenSSL 3.5.5. The Git archive covers the application source. Complete the separate dependency and AppImage runtime source review before public redistribution.
- Stable upstream `v5_3_x` pointed at `63f379494`, already an ancestor of the preview. The rehearsal returned the identical tree and preserved the index. A separate trial against development `master` at `5bb766141` reported 157 conflicting paths. No merge or history rewrite was applied. Repeat the stable rehearsal and the full matrix on a new stable tag. Keep upstream integration separate from desktop changes.

The local preview reuses the M5 launcher and a linuxdeploy Qt runtime. The launcher sets the plugin and data search paths inside the image and passes the preview profile explicitly. The Linux CI AppImage uses the normal installed defaults. The preview executable links against the bundled libraries with the relative search path `$ORIGIN/../lib`. Host graphics drivers, glibc and the C++ standard library remain system dependencies. The build host resolved every `ldd` entry. Older distributions still need independent testing.

| Local preview file | SHA-256 |
| --- | --- |
| `qBitRelay-M8-preview-x86_64.AppImage` | `c7e4af191e9063b4e357f14a2ced8b9bb87953657ff2f7c3f21791229d132d38` |
| `qBitRelay-M8-source.tar.gz` | `2f1fcc2c736034e1dc04880b458f550cd6a0030962b1ce5bc7a312527e4b3097` |

## Reproduction

Use the [Linux configurations](LOCAL_TRANSFERS.md#local-build-record), [isolated shell function](LOCAL_REGRESSION.md#additional-network-isolation) and [stock server fixtures](REMOTE_SYNC.md#reproduction-on-linux). Run from the repository root. Keep the long cases out of short CTest timeouts.

```sh
set -eu
out="$HOME/Code/qbitrelay-build"
stock="$HOME/Code/qbitrelay-research"
for name in desktop desktop-asserts desktop-no-webui nox; do
    b="$out/$name"
    cmake --build "$b" --parallel 2
    run_qbitrelay_isolated env QBITRELAY_TEST_NOX="$out/nox/qbittorrent-nox" \
        ctest --test-dir "$b/test" --output-on-failure --no-tests=error
done
b="$out/desktop"
for v in 5.0.5 5.1.4 5.2.4; do
    run_qbitrelay_isolated env QBITRELAY_TEST_NOX="$out/nox-$v/qbittorrent-nox" \
        "$b/test/testremoteconnection" localServer
done
run_qbitrelay_isolated env QBITRELAY_TEST_NOX="$stock/build-nox/qbittorrent-nox" \
    "$b/test/testremoteconnection" localServer
run_qbitrelay_isolated env QBITRELAY_TEST_DESKTOP="$stock/build-5.3.2/qbittorrent" \
    "$b/test/testremoteconnection" localServer
run_qbitrelay_isolated env QBITRELAY_SWITCHES=100 "$b/test/testlocalsession" testResume
run_qbitrelay_isolated env QTEST_FUNCTION_TIMEOUT=1900000 QBITRELAY_SOAK_SECONDS=1800 \
    /usr/bin/time -v "$b/test/testremoteconnection" syncRecoveryCycles
for scenario in '10000 0' '10000 250' '50000 0'; do
    set -- $scenario
    run_qbitrelay_isolated env QTEST_FUNCTION_TIMEOUT=990000 QBITRELAY_SCALE_ROWS="$1" \
        QBITRELAY_SCALE_STEPS=600 QBITRELAY_SCALE_DELAY="$2" \
        /usr/bin/time -v "$b/test/testsyncscale"
done
run_qbitrelay_isolated env QT_NO_GLIB=1 QTEST_FUNCTION_TIMEOUT=180000 \
    valgrind --leak-check=full --show-leak-kinds=definite,possible \
    --errors-for-leak-kinds=definite --error-exitcode=42 --track-fds=yes \
    "$b/test/testremoteconnection" syncSwitching syncRecoveryCycles rejection:disconnect

san="$out/m8-sanitize"
cmake -S . -B "$san" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_CXX_FLAGS_RELEASE="-O0 -g0 -DNDEBUG -fsanitize=address,undefined -fno-omit-frame-pointer" \
    -DGUI=ON -DWEBUI=OFF -DTESTING=ON
cmake --build "$san" --target testmaindata testremoteconnection testsyncscale testlocalsession --parallel 2
for t in testlocalsession testmaindata testremoteconnection testsyncscale; do
    run_qbitrelay_isolated env QBITRELAY_TEST_NOX="$stock/build-nox/qbittorrent-nox" \
        QBT_TEST_APP="$san/qbitrelay" ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 \
        UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 "$san/test/$t"
done
```

For the merge rehearsal compare with a freshly verified stable ref. A new upstream release should change the tree. Resolve and review that update on a separate integration branch.

```sh
git ls-remote --heads upstream v5_3_x master
git rev-list --left-right --count upstream/v5_3_x...c227c19bc
git merge-tree --write-tree c227c19bc upstream/v5_3_x
git rev-parse c227c19bc^{tree}
git archive --prefix=qBitRelay-M8/ --format=tar.gz -o "$out/qBitRelay-M8-source.tar.gz" c227c19bc
DESTDIR="$out/m8/stage" cmake --install "$b" --prefix /usr
desktop-file-validate dist/unix/io.github.ferivoq.qBitRelay.desktop
appstreamcli validate --no-net dist/unix/io.github.ferivoq.qBitRelay.metainfo.xml
```
