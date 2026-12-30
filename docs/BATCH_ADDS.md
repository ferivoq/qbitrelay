# M16 · Add several torrents to a server

## Choose the destination

With a saved server, open multiple torrent files together from your file manager. **Add to** starts on **Local**. Choose **Review locally** for individual local dialogs or choose a saved server for a shared review. Selecting a destination never submits the files. **Cancel** sends nothing. Opening several files with the interactive dialog disabled retains the local automation behavior.

## Review the selection

1. Choose a server and enable controls. Use **Add file** to select several local `.torrent` files, drop a selection onto the transfer list, or focus the list and paste. For plain text, use one magnet link or info hash per line. The limit is 100 sources.
2. Check the server at the top. Each file is read locally before any upload. Uncheck anything you want to leave out. Hover over the torrent name for the source path or magnet ID. Unreadable files and repeated torrent IDs are disabled.
3. Review the [add settings](DESKTOP_UX.md#settings-on-the-left). Category, tags, folder, layout, download order and **Start torrent** apply to every selected torrent. Start is off by default. To specify a custom name or [choose files inside a torrent](FILE_SELECTION.md), open that torrent individually.
4. Choose **Add selected**. The status column shows the result for each torrent. **Stop remaining** or closing the window cancels unsent entries. A request already in progress may still finish. Check **History** and the server list before submitting anything again.

The desktop never moves the source files. A confirmed transfer sends the torrent metadata or original magnet to the selected server, including private tracker information. The review omits magnet tracker URLs. A mixed URL list can contain local torrent files and magnets. Repeated identical sources, network file URLs, HTTP links, plain file paths, unsupported entries and oversized selections cause input validation to fail for the whole list.

## Change several existing transfers

Select up to 100 torrents and right-click **Transfer options**. Choose force start, sequential downloading or first and last piece priority. **Enable for N** and **Disable for N** show how many torrents would change. For example, when two of three already have sequential downloading on, **Enable for 1** changes the remaining one. A missing setting disables that option for the group. A changed selection or stale review cancels the command. The server exposes toggles for download order, so another client can still interfere after the final check. Verify the list after an uncertain result.

## Dispatch and recovery

The [add dialog](../src/gui/remoteadd.cpp) uses the single-torrent form for one item and a [batch list](../src/gui/remotebatch.cpp) for several. The list reads one file at a time on the Qt thread pool and retains the identity and fingerprint. The [command encoder](../src/desktop/commands.cpp) reopens a file and rejects changes before sending. Each entry passes through the normal permission, duplicate and capability checks.

Only one request can be outstanding. Each command is bound to the reviewed feed, account, connection generation and attempt. The list advances after a matching command ID reports confirmation through sync, or when the worker detects an existing torrent before sending. A rejection, conflict, unavailable operation or uncertain result stops the batch. Queued work lives in the dialog and cannot resume after cancellation, reconnect or restart. Already submitted changes stay on the server.

## Verification

Run the [isolated desktop checks](DESKTOP_UX.md#verification), including `testlocalsession testResume` with both resume formats. The [widget fixture](../test/testlocalsession.cpp) exercises duplicate metadata from different paths, malformed and oversized inputs, selection changes, shared settings, ordered submission after confirmed sync, an ambiguous response and closing during an in-flight request. It uses synthetic data and a loopback server.
