# M1 local regression baseline

The [M1 exit criteria](IMPLEMENTATION_PLAN.md#m1--establish-the-source-line-and-local-regression-harness) cover the native desktop on Linux, Windows and macOS, plus two additional Linux configurations. Check the [hosted runs on main](https://github.com/ferivoq/qbitrelay/actions?query=branch%3Amain) for the exact revision under review. No remote client code, branding change or engine patch is part of this baseline.

This document records M1 at `f57736b1d`. The [M2 record](LOCAL_TRANSFERS.md) describes the additional widget checks and loopback HTTP fixtures now included in the same suite.

## Source and provenance

The first parent of merge `c805e008793df0585c0aa1352f6d73f65b2c19e7` is [qBittorrent release-5.3.2](https://github.com/qbittorrent/qBittorrent/tree/63f379494f2a95a49a977b235e5f48f06e883877). Its full history contains 14,033 commits. The second parent, `a0b339d903dc432198698cb099b09c02ab61703c`, holds the starter README, icon, contributor instructions and four research documents. Both root documents retain upstream material below the project guidance.

The development checkout uses `upstream` for `https://github.com/qbittorrent/qBittorrent.git` and keeps `origin` for qBitRelay. Remotes are local Git configuration. In a new clone without an upstream remote, add it with `git remote add upstream https://github.com/qbittorrent/qBittorrent.git`. Fetch the tag with `git fetch upstream tag release-5.3.2` if needed.

Verify ancestry and review the production diff in a full clone. The sole M1 source change in [optionsdialog.cpp](../src/gui/optionsdialog.cpp) excludes four unused helpers and their constants when WebUI is disabled. The original M1 Ubuntu run exposed this with `-Werror`. The guards match the existing call sites and leave WebUI-enabled builds unchanged.

```sh
base=63f379494f2a95a49a977b235e5f48f06e883877
test "$(git rev-parse release-5.3.2^{commit})" = "$base"
git merge-base --is-ancestor "$base" HEAD
git merge-base --is-ancestor a0b339d903dc432198698cb099b09c02ab61703c HEAD
git rev-list --count "$base"
git diff "$base" f57736b1d -- src/gui/optionsdialog.cpp
git diff --exit-code "$base" f57736b1d -- src cmake CMakeLists.txt AUTHORS COPYING COPYING.GPLv2 COPYING.GPLv3 ':(exclude)src/gui/optionsdialog.cpp'
```

For a future upstream update, run this suite before and after the merge. Review changed settings, storage paths, signal timing, log messages and model roles against the new release before changing the expected values.

## Linux reproduction

Use the [Ubuntu development packages](UPSTREAM_ANALYSIS.md#reproduction-on-a-fresh-ubuntu-build-host) and install `libqt6sql6-sqlite` and `qt6-qpa-plugins` for the SQLite driver and offscreen Qt tests. Run from this checkout. Reduce parallelism on small machines. Keep each configuration in its own build directory.

```sh
set -eu
out="$HOME/Code/qbitrelay-build"
for config in desktop nox desktop-no-webui; do
    gui=ON
    webui=ON
    case "$config" in
        nox) gui=OFF ;;
        desktop-no-webui) webui=OFF ;;
    esac
    b="$out/$config"
    cmake -S . -B "$b" -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_CXX_FLAGS_RELEASE="-O1 -DNDEBUG" \
        -DGUI="$gui" -DWEBUI="$webui" -DTESTING=ON
    cmake --build "$b" --parallel 4
    env -u DISPLAY QT_QPA_PLATFORM=offscreen ctest --test-dir "$b/test" \
        --output-on-failure --no-tests=error
    env -u DISPLAY QT_QPA_PLATFORM=offscreen ctest --test-dir "$b/test" \
        -L '^local-session$' --repeat until-fail:5 --output-on-failure --no-tests=error
done
```

M1 registered **24 tests** in the `test` subdirectory. [M3](REMOTE_CONNECTIONS.md#linux-verification) added a 25th test on desktop builds. [M4](REMOTE_SYNC.md#reproduction-on-linux) brings the desktop total to 27. The 23 upstream cases and one [Qt Test executable](../test/testlocalsession.cpp) run in every configuration. Use CTest so the [test registration](../test/CMakeLists.txt) supplies the path to the matching application on Linux. For a version check, run the executable with `--profile=<temporary-directory> --version` and a temporary home and temp directory.

### Additional network isolation

The recorded Linux verification ran CTest unprivileged in a fresh network namespace with only loopback. On a Linux host with `unshare`, `ip`, `setpriv` and local sudo access, the following optional wrapper reproduces that isolation. Only namespace setup needs privilege. It assumes system-installed Qt and libtorrent. Use the same wrapper for the focused repeats.

```sh
run_qbitrelay_isolated() (
    set -eu
    profile=$(mktemp -d)
    trap 'rm -rf -- "$profile"' EXIT
    sudo -n unshare --net -- sh -ec '
        ip link set lo up
        uid=$1
        gid=$2
        profile=$3
        shift 3
        exec setpriv --reuid="$uid" --regid="$gid" --init-groups env -i \
            PATH=/usr/bin:/bin LANG=C.UTF-8 QT_QPA_PLATFORM=offscreen \
            HOME="$profile" TMPDIR="$profile" XDG_RUNTIME_DIR="$profile" "$@"
    ' sh "$(id -u)" "$(id -g)" "$profile" "$@"
)

run_qbitrelay_isolated ctest --test-dir "$HOME/Code/qbitrelay-build/desktop/test" \
    --output-on-failure --no-tests=error
```

## What the regression catches

At M1, each data row uses a new temporary custom profile and private single-piece v1 torrents generated in memory. There are no trackers, web seeds or external fixtures. The profile binds to IPv4 loopback and disables DHT, local peer discovery, peer exchange, port forwarding and the WebUI. No existing resume data or credentials are required.

| Stage | Expected behavior |
| --- | --- |
| First session | Restore an empty session. Add a stopped seed over a known ten-byte file. Observe one add and one load batch. Close the session and verify the selected store on disk. |
| Second session | Restore the same ID, stopped state, category, tag and save path in one batch without a new-add signal. Check legacy `BT_backup/<id>.fastresume` and SQLite `torrents.db` independently. |
| Desktop models | Read display, underlying and additional roles. Expect `alpha.bin`, `Completed`, `100%`, size 10, category `Local` and tag `offline`. Insert `beta.bin`, reverse the sort and confirm selection follows the same torrent. Category and tag each match one row. Both rows are stopped and trackerless. |
| Start, stop and remove | Wait for a running seed with no peers, then a stopped seed. Check signal counts. Remove with `KeepContent`. The selection clears and only the other row remains on desktop. |
| Third session | Confirm the removed ID stays absent after storage flush and compare every byte of the original file. |
| Linux application | Launch the real executable twice per storage format with an isolated home, temp directory and profile. Verify the saved network settings before each launch. Wait for a new stopped command-line add on each run and verify restoration of the original item on the second. Send SIGTERM and require resume-save completion, clean session shutdown and exit code zero. |

The Linux smoke test uses English log messages from this pin. A restored-torrent message precedes main window creation. Waiting for the second command-line add ensures the application has processed its startup queue before shutdown. The offscreen test exercises the application lifecycle and models. Interactive keyboard, tray and native window-system behavior require separate desktop checks.

## M1 model issue resolved in M2

At the pin, [TransferListModel](../src/gui/transferlistmodel.cpp) derives from `QAbstractListModel` and ignores the parent in `rowCount()` and `columnCount()`. Attaching `QAbstractItemModelTester` to the populated model in `checkTransferList()` reported inconsistent `hasChildren()` and parent indexes on Qt 6.10.2 for both stores. M1 checks specific roles, row notifications, filter counts and selection. It leaves the original implementation intact. M2 fixed the parent counts before the extraction in commit `650c6e763`. The tester now observes the source and proxy during insertion, update, rekey and removal.

## Verification record

Measured on 2026-12-29 on Ubuntu 26.04.1 x86-64 with GCC 15.2.0, CMake 4.2.3, Ninja 1.13.2, Qt 6.10.2 and libtorrent 2.0.12. All configurations use the release flags shown above. The initial integrated desktop passed 23/23 before the new test was added.

| Linux configuration | Executable | CTest | Focused repeats |
| --- | --- | --- | --- |
| Desktop with WebUI | `qbittorrent` | 24/24 | 5/5 |
| Headless with WebUI | `qbittorrent-nox` | 24/24 | 5/5 |
| Desktop without WebUI | `qbittorrent` | 24/24 | 5/5 |

All three binaries reported `qBittorrent v5.3.2`. The desktop process test also passed 20 additional rounds (80 launches). The test source passed GCC syntax checks with `-Werror -DQT_FORCE_ASSERTS` in all three configurations.

Two harness defects surfaced during development. An early disposable desktop run read defaults and briefly listened beyond loopback because the driver and application used different profile directory names. The driver now uses the application's name and checks the on-disk settings before either launch. A shutdown timed out when the test used the first restore message as its readiness check. The results above use the later command-line add event and the loopback-only namespace.

## Hosted build verification

The [Ubuntu](../.github/workflows/ci_ubuntu.yaml), [Windows](../.github/workflows/ci_windows.yaml) and [macOS](../.github/workflows/ci_macos.yaml) workflows use the upstream toolchain matrices. They run the local regression separately from the other tests and fail on an empty test selection. Ubuntu also builds a desktop without WebUI against the 2.0 line. Each workflow supports manual dispatch on `main` if a push does not start a run.

Check all three workflows against the same commit. Expect six Ubuntu jobs, six macOS jobs and three Windows jobs covering libtorrent 1.2.20, 2.0.16 and 2.1.3. Confirm the extra Ubuntu step runs the full desktop suite. The builds exercise offscreen models and storage. Packaged application launches, signing and interactive desktop checks are separate release tests.

Private checkouts require `contents: read`. Public repositories run CodeQL automatically. A private repository with GitHub Code Security enabled can set the Actions variable `CODE_SCANNING_ENABLED` to `true`. Otherwise the file health workflow saves its zizmor report as an artifact.
