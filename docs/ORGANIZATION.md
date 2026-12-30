# M12 · Organize remote torrents

Quit any earlier preview before starting the new one. Saved profiles and control consent carry over. Connect to a saved server and check its name before making a change. Reading details works with controls off.

## Select files and folders

Open a local `.torrent` and choose a saved server, or use [**Add file**](DESKTOP_UX.md) while managing that server. In the [upload preview](FILE_SELECTION.md), expand folders, check or uncheck a branch, or select rows and assign a priority. A partially checked folder contains both wanted and skipped files. Checking it keeps existing High and Maximum choices. **Reset** restores server defaults.

Type part of a path to see matching files with their full relative paths. **Select visible** and **Clear visible** affect only those matches. Clearing the filter restores the tree and keeps your choices. The count and byte total always cover the entire selection.

| Workflow | Limits and behavior |
| --- | --- |
| Before upload | Up to 20,000 non-padding files on the tested 5.2.4 and 5.3.2 APIs. A custom selection forces a stopped add. Check **History** for verification before starting. |
| After adding | Select one torrent and open **Files**. Right-click a folder, a file or a selection to set priority. Each command accepts up to 100 distinct files. A larger selection must be narrowed first. |
| Older tested servers | On 5.0.5 and 5.1.4, add stopped and use **Files** before starting. Magnets require metadata before the server can list their files. |

The [shared Qt model](../src/gui/remotefiletree.cpp) groups paths for display. It preserves original file order and sends each file index once, including when a folder and its child are both selected. Progress for a folder is weighted by file size. When the server updates progress or priorities, expansion, search and selection survive. Changed paths rebuild the tree. Missing or unordered API indexes disable changes. The model limits nesting to 32 levels and 50,000 folder nodes, retaining deeper path components in the leaf name. The desktop never opens a server path on the local filesystem.

## Rename a torrent

Select one remote torrent and press **F2** or right-click and choose **Rename torrent**. Edit the display name and press Enter. The content path and the files on disk stay unchanged. The command needs complete server information and an idle management queue. The client checks the selected torrent's identity, name, paths, category and automatic management state against a fresh server read. A changed selection or stale review stops submission. The next acknowledged sync must report the new name for the same torrent.

## Manage categories and tags

Right-click a row under **Categories** or **Tags** in the sidebar. The **All** row works even on an empty server.

- Choose **New category**. Enter a name such as `Music/Live`. Use the default location, type an absolute server folder or choose **Browse server…**. Server settings determine how subcategories work.
- Choose **New tag** and enter one name without commas.
- Right-click an existing label to edit its category path or delete the definition. Only unused tags and empty categories without children qualify. To free a label, select the affected torrents and use **Remove tag** or **Set category** first. Review any category changes carefully because automatic management can move content.
- To organize a selection without changing definitions, use **Set category**, **Add tag** or **Remove tag** in the torrent menu.

The [label commands](../src/desktop/labels.cpp) check the acknowledged snapshot. Editing or removing a definition requires a fresh filtered `torrents/info` result with no members. The [connection worker](../src/desktop/connection.cpp) checks `torrents/categories` or `torrents/tags` just before the write. Category edits preserve a known incomplete-download override. Consent, connection identity and capabilities are checked again at dispatch. The resulting definition must appear in sync, or disappear after removal.

These Web API calls cannot lock the server. Another client can still make a change between the last read and the write. If a reply is lost, check **History** and the current server state before trying again. qBitRelay never retries a write automatically. Returning to an earlier preview leaves completed server changes in place.

## General

The selected torrent's **General** tab presents 30 fields in up to three pairs of columns, depending on window width. They include server paths, transfer rates and limits, overall and session totals, progress, ETA, ratio, dates, piece counts, privacy and info hashes. Dates use the desktop's local time zone. Hover over a clipped value to read it. Missing fields show as unavailable. The [reader](../src/desktop/details.cpp) uses the existing properties request and only forwards the listed fields to the GUI.

The [launch overrides](RELEASE_QUALIFICATION.md) still apply. Disabling `management` blocks display name and definition changes. Disabling `details` hides torrent properties and prevents live file priority changes. Disabling `adds` prevents uploads. Disabling `controls` blocks all remote writes.

## Verification

Use the [isolated Linux wrapper](LOCAL_REGRESSION.md#additional-network-isolation) and [disposable server builds](REMOTE_SYNC.md#reproduction-on-linux). These tests write temporary settings, upload synthetic torrents and exercise removal. Use only dedicated test binaries.

```sh
out="$HOME/Code/qbitrelay-build"
stock="$HOME/Code/qbitrelay-research"
for name in desktop desktop-no-webui desktop-asserts nox; do
    cmake --build "$out/$name" --parallel 3
    run_qbitrelay_isolated env QBITRELAY_TEST_NOX="$out/nox/qbittorrent-nox" \
        ctest --test-dir "$out/$name/test" --output-on-failure --no-tests=error
done
b="$out/desktop"
run_qbitrelay_isolated "$b/test/testremoteconnection" labelPreflight labelValidation generalProperties
run_qbitrelay_isolated "$b/test/testlocalsession" testRemoteFileTree testResume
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

- [Protocol tests](../test/testremoteconnection.cpp) cover changed category settings, incomplete-download overrides, unsafe names, missing membership, a fresh assignment, malformed responses, loss of a write reply, property types and invalid file lists. Stock nox 5.0.5, 5.1.4, 5.2.4 and 5.3.2 and desktop 5.3.2 passed. All five retained the expected display name and content path, created and edited a category, refused used labels and confirmed removal after cleanup.
- [Qt tests](../test/testlocalsession.cpp) cover interleaved folders, mixed priorities, overlapping selections, filtering, 20,000 files, changed paths, persistent indexes, editor validation and canceled dialogs. Both legacy and SQLite resume storage are exercised.
- A single offscreen run of the sorted transfer list with 10,000 rows and 15 ordinary updates measured 1.94 ms p95 GUI work, 301 ms for first delivery and application and 201 ms for a 5,000-row burst. These are transfer list measurements. The folder tree test verifies selection and totals at its upload limit.
- An x86-64 AppImage under Xvfb and Openbox renamed a torrent via F2, created a category, edited its path and created a tag on stock 5.3.2. Server files retained those changes on exit. A file-manager open left the source intact, added no local torrent and saved priorities 0, 7, 0 for three remote files. Server resume data confirmed a stopped torrent with zero downloaded bytes. A second run selected the whole folder in **Files** and set it to High. All three saved priorities were 6. The packaged tracker, speed limit and queueing checks passed, as did [isolated keychain checks](DAILY_USE.md#verification). Headless Weston covered Wayland startup and exit.
- Ubuntu 26.04 with Qt 6.10.2 passed all 105 CTest entries. Each desktop configuration passed 27/27 (standard, assertions enabled, and WebUI and QtKeychain disabled). Headless passed 24/24. Windows and macOS remain subject to [native release qualification](RELEASE_QUALIFICATION.md#release-decision).
